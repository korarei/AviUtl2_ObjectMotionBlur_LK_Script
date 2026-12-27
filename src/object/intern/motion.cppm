module blur.object:motion;

import std.compat;

import blur.container;
import blur.eigen;

import :curve;
import :frame;

namespace blur::object::motion {
// The six floats must match the column-major layout of float2x3 in blur.hlsl.
using Float2x3 = std::array<float, 6uz>;

constexpr float kEpsilon = Eigen::NumTraits<float>::dummy_precision();

struct Exposure {
    float st;
    float span;
};

struct Sweep {
    Eigen::AlignedBox2f bounds;
    float max_path_len = 0.0f;
};

class Trajectory {
  public:
    template <size_t Curr, size_t N>
        requires(N >= 2uz && N <= 3uz && Curr < N)
    [[nodiscard]] static std::expected<Trajectory, std::error_code> Build(const frame::Sample<N>& sample,
                                                                          const Eigen::Vector2f& dims,
                                                                          const float smoothness) noexcept {
        const curve::Fitter<Curr, N> fitter{smoothness};
        Trajectory trajectory{dims, fitter.Fit(sample.pivot())};

        if (const auto ec = trajectory.chain_.Fit(fitter, sample); ec != std::error_code{}) {
            return std::unexpected(ec);
        }

        return trajectory;
    }

    [[nodiscard]] Sweep Measure(Exposure exposure, int samples) const noexcept;
    void Sample(Exposure exposure, std::span<Float2x3> output) const noexcept;

  private:
    class Chain {
      private:
        using Translation = curve::Quadratic<2>;

        // Constant translations cancel out in relative coordinates until the first link is retained.
        enum class CollapseMode : uint32_t {
            kRelative = 0u,
            kAbsolute = ~0u,
        };

        class Link {
          public:
            template <size_t Curr, size_t N>
            Link(const curve::Fitter<Curr, N>& fitter, const frame::Sample<N>::Series& series) noexcept
                : pos_scale_(fitter.Fit(Extract<&frame::Transform::pos>(series)),
                             fitter.Fit(Extract<&frame::Transform::scale>(series))),
                  rot_(fitter.Fit(Extract<&frame::Transform::rot>(series))) {}

            [[nodiscard]] constexpr const auto& pos_scale() const noexcept { return pos_scale_; }
            [[nodiscard]] constexpr const auto& rot() const noexcept { return rot_; }

            void AddTranslation(const Translation::Coeffs& coeffs) noexcept;
            [[nodiscard]] Translation::Coeffs Collapse(const Translation::Coeffs& carry,
                                                       CollapseMode mode) const noexcept;
            [[nodiscard]] Eigen::AffineCompact2f ComposeCurr(const Eigen::AffineCompact2f& node) const noexcept;

            // NOLINTBEGIN(readability-redundant-inline-specifier)
            [[nodiscard]] inline bool CanCollapse(const CollapseMode mode) const noexcept {
                // Ignore the sign of zero but preserve even the smallest nonzero coefficients.
                const uint32_t bits = NonTranslationBits() | (std::to_underlying(mode) & NonIdentityConstantBits());
                return (bits & 0x7FFF'FFFFu) == 0u;
            }

            [[nodiscard]] inline uint32_t RotationBits() const noexcept {
                const auto& coeffs = rot_.coeffs();
                return std::bit_cast<uint32_t>(coeffs(0)) | std::bit_cast<uint32_t>(coeffs(1)) |
                       std::bit_cast<uint32_t>(coeffs(2));
            }

          private:
            [[nodiscard]] inline uint32_t NonTranslationBits() const noexcept {
                const auto scale = pos_scale_.nonconstant().bottomRows<2>();
                const auto rot = rot_.nonconstant();
                return std::bit_cast<uint32_t>(scale(0, 0)) | std::bit_cast<uint32_t>(scale(1, 0)) |
                       std::bit_cast<uint32_t>(scale(0, 1)) | std::bit_cast<uint32_t>(scale(1, 1)) |
                       std::bit_cast<uint32_t>(rot(0)) | std::bit_cast<uint32_t>(rot(1));
            }

            [[nodiscard]] inline uint32_t NonIdentityConstantBits() const noexcept {
                const auto scale = pos_scale_.constant().tail<2>();
                return std::bit_cast<uint32_t>(scale.x() - 1.0f) | std::bit_cast<uint32_t>(scale.y() - 1.0f) |
                       std::bit_cast<uint32_t>(rot_.constant());
            }
            // NOLINTEND(readability-redundant-inline-specifier)

            template <auto Field, size_t N>
            [[nodiscard]] static auto Extract(const std::array<frame::Transform, N>& series) noexcept {
                using Member = std::remove_cvref_t<decltype(series[0].*Field)>;

                return [&]<size_t... Is>(std::index_sequence<Is...>) noexcept {
                    return std::array<Member, N>{series[Is].*Field...};
                }(std::make_index_sequence<N>{});
            }

            curve::Quadratic<4> pos_scale_;
            curve::Quadratic<1> rot_;
        };

        template <typename Fn, typename T, bool HasRotation>
        static constexpr bool kIsDispatchCase = requires(const Fn& fn, const std::span<const Link> links) {
            { fn.template operator()<HasRotation>(links.first<1uz>()) } noexcept -> std::same_as<T>;
            { fn.template operator()<HasRotation>(links) } noexcept -> std::same_as<T>;
        };

      public:
        // NOLINTNEXTLINE(readability-redundant-inline-specifier)
        inline Chain(const Eigen::Vector2f& dims, const curve::Quadratic<2>& pivot) noexcept
            : translation_(pivot.constant() + (dims * 0.5f), pivot.nonconstant()) {}

        Chain(const Chain&) = delete;
        Chain& operator=(const Chain&) = delete;

        Chain(Chain&&) noexcept = default;
        Chain& operator=(Chain&&) noexcept = default;

        ~Chain() noexcept = default;

        [[nodiscard]] constexpr const Translation& translation() const noexcept { return translation_; }
        // NOLINTNEXTLINE(readability-redundant-inline-specifier)
        [[nodiscard]] inline bool IsTranslationOnly() const noexcept { return links_.empty(); }

        template <size_t Curr, size_t N>
        [[nodiscard]] std::error_code Fit(const curve::Fitter<Curr, N>& fitter,
                                          const frame::Sample<N>& sample) noexcept {
            auto& to_target = to_base_;
            {
                auto mode = CollapseMode::kRelative;
                uint32_t rot_bits = 0u;
                Translation::Coeffs carry = Translation::Coeffs::Zero();
                std::error_code ec{};

                sample.template ForEach<frame::Order::kReverse>([&](const auto& series) noexcept {
                    if (ec != std::error_code{}) {
                        return;
                    }

                    Link link{fitter, series};
                    if (link.CanCollapse(mode)) {
                        carry = link.Collapse(carry, mode);
                        return;
                    }

                    const auto result = links_.EmplaceBack(std::move(link));
                    if (!result.has_value()) {
                        ec = result.error();
                        return;
                    }

                    auto& stored = result->get();
                    stored.AddTranslation(carry);
                    to_target = stored.ComposeCurr(to_target);
                    rot_bits |= stored.RotationBits();

                    carry.setZero();
                    mode = CollapseMode::kAbsolute;
                });

                if (ec != std::error_code{}) {
                    return ec;
                }

                translation_.coeffs() += carry;
                has_rotation_ = (rot_bits & 0x7FFF'FFFFu) != 0u;
            }

            if (!IsTranslationOnly()) {
                to_target.pretranslate(translation_.constant());
                to_base_ = to_target.inverse();
            }

            return {};
        }

        template <typename T, typename Fn>
            requires kIsDispatchCase<Fn, T, true> && kIsDispatchCase<Fn, T, false>
        T Dispatch(const Fn& fn) const noexcept {
            const std::span<const Link> links{links_.data(), links_.size()};

            const auto invoke = [&]<bool HasRotation> noexcept -> T {
                if (links.size() == 1uz) {
                    return fn.template operator()<HasRotation>(links.first<1uz>());
                }

                return fn.template operator()<HasRotation>(links);
            };

            if (has_rotation_) {
                return invoke.template operator()<true>();
            }

            return invoke.template operator()<false>();
        }

        template <bool HasRotation, size_t Extent>
        [[nodiscard]] Eigen::AffineCompact2f FromCurr(std::span<const Link, Extent> links, float t) const noexcept;

        template <bool HasRotation, size_t Extent>
        [[nodiscard]] Eigen::AffineCompact2f ToCurr(std::span<const Link, Extent> links, float t) const noexcept;

      private:
        container::small::Vector<Link, 7uz> links_;
        Eigen::AffineCompact2f to_base_ = Eigen::AffineCompact2f::Identity();
        Translation translation_;
        bool has_rotation_ = false;
    };

    // NOLINTNEXTLINE(readability-redundant-inline-specifier)
    inline Trajectory(const Eigen::Vector2f& dims, const curve::Quadratic<2>& pivot) noexcept
        : dims_(dims), chain_(dims, pivot) {}

    Eigen::Vector2f dims_;
    Chain chain_;
};
}  // namespace blur::object::motion
