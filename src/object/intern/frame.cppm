module blur.object:frame;

import std.compat;

import blur.container;
import blur.eigen;

namespace blur::object::cache {
class Instance;
}

namespace blur::object::sync {
class Sampler;
}

namespace blur::object::frame {
enum class Order : uint8_t {
    kForward = 0u,
    kReverse,
};

struct Transform {
    Eigen::Vector2f pos = Eigen::Vector2f::Zero();
    Eigen::Vector2f scale = Eigen::Vector2f::Ones();
    float rot = 0.0f;

    bool operator==(const Transform&) const noexcept = default;
};

struct Offset {
    Eigen::Vector2f pivot = Eigen::Vector2f::Zero();
    Transform xform{};

    bool operator==(const Offset&) const noexcept = default;
};

struct Camera {
    enum class View : uint8_t {
        kNone = 0u,
        kCamera,
        kUser,
    };

    Transform xform{};
    View view = View::kNone;

    bool operator==(const Camera&) const noexcept = default;
};

class Snapshot {
  public:
    Snapshot() noexcept = default;

    // NOLINTBEGIN(readability-redundant-inline-specifier)
    [[nodiscard]] inline double time() const noexcept { return time_; }
    [[nodiscard]] inline const Offset& offset() const noexcept { return offset_; }
    [[nodiscard]] inline const Camera& camera() const noexcept { return camera_; }

    [[nodiscard]] inline bool IsAvailable() const noexcept { return time_ >= 0.0; }

    [[nodiscard]] inline bool IsFinite() const noexcept {
        const auto finite = [](const Transform& xform) noexcept {
            return xform.pos.allFinite() && xform.scale.allFinite() && std::isfinite(xform.rot);
        };

        return std::isfinite(time_) && offset_.pivot.allFinite() && finite(offset_.xform) && finite(camera_.xform);
    }
    // NOLINTEND(readability-redundant-inline-specifier)

    bool operator==(const Snapshot&) const noexcept = default;

  private:
    friend class cache::Instance;
    friend class sync::Sampler;

    // NOLINTNEXTLINE(readability-redundant-inline-specifier)
    inline Snapshot(const double time, Offset offset, Camera camera) noexcept
        : time_(time), offset_(std::move(offset)), camera_(std::move(camera)) {}

    double time_ = -1.0;
    Offset offset_{};
    Camera camera_{};
};

class Stencil {
  private:
    struct Key {
        explicit Key() noexcept = default;
    };

    template <typename Fn, typename T, size_t Curr, size_t N>
    static constexpr bool kIsCase = requires(const Fn& fn, const std::span<const Snapshot, N> frames) {
        { fn.template operator()<Curr>(frames) } noexcept -> std::same_as<std::expected<T, std::error_code>>;
    };

    template <typename Fn, typename T>
    static constexpr bool kIsHandler = kIsCase<Fn, T, 0uz, 2uz> && kIsCase<Fn, T, 1uz, 2uz> &&
                                       kIsCase<Fn, T, 0uz, 3uz> && kIsCase<Fn, T, 1uz, 3uz> && kIsCase<Fn, T, 2uz, 3uz>;

  public:
    // NOLINTBEGIN(readability-redundant-inline-specifier)
    explicit inline Stencil(Key /*key*/, const size_t curr) noexcept : curr_(curr) {}

    [[nodiscard]] inline size_t size() const noexcept { return size_; }
    // NOLINTEND(readability-redundant-inline-specifier)

    template <typename T, typename Fn>
        requires kIsHandler<Fn, T>
    [[nodiscard]] std::expected<T, std::error_code> Dispatch(const Fn& fn) const noexcept {
        switch (size()) {
            case 2uz: {
                const std::span<const Snapshot, 2uz> frames{std::span{frames_}.subspan(st_, size())};

                if (curr_ == 0uz) {
                    return fn.template operator()<0uz>(frames);
                }

                return fn.template operator()<1uz>(frames);
            }
            case 3uz: {
                const std::span<const Snapshot, 3uz> frames{frames_};

                switch (curr_) {
                    case 0uz:
                        return fn.template operator()<0uz>(frames);
                    case 1uz:
                        return fn.template operator()<1uz>(frames);
                    case 2uz:
                        return fn.template operator()<2uz>(frames);
                    default:
                        break;
                }
                break;
            }
            default:
                break;
        }

        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    }

  private:
    friend class cache::Instance;

    // NOLINTNEXTLINE(readability-redundant-inline-specifier)
    inline void Select() noexcept {
        if (curr_ == 2uz) {
            if (!frames_[1].IsAvailable()) {
                curr_ = 0uz;
                size_ = 1uz;
            } else if (!frames_[0].IsAvailable()) {
                st_ = 1uz;
                curr_ = 1uz;
                size_ = 2uz;
            }

            return;
        }

        if (!frames_[1uz - curr_].IsAvailable()) {
            curr_ = 0uz;
            size_ = 1uz;
        } else if (!frames_[2].IsAvailable()) {
            size_ = 2uz;
        }
    }

    size_t curr_;
    size_t size_ = 3uz;
    size_t st_ = 0uz;
    std::array<Snapshot, 3> frames_;
};

template <size_t N>
    requires container::FixedExtent<N>
class Sample {
  private:
    struct Key {
        explicit Key() noexcept = default;
    };

  public:
    using Series = std::array<Transform, N>;

    explicit Sample(Key /*key*/) noexcept {}

    Sample(const Sample&) = delete;
    Sample& operator=(const Sample&) = delete;

    Sample(Sample&&) noexcept = default;
    Sample& operator=(Sample&&) noexcept = default;

    ~Sample() noexcept = default;

    [[nodiscard]] const std::array<Eigen::Vector2f, N>& pivot() const noexcept { return pivot_; }

    [[nodiscard]] size_t size() const noexcept {
        return 1uz + empties_.size() + static_cast<size_t>(camera_.has_value());
    }

    template <Order Ord = Order::kForward, typename Fn>
        requires(Ord == Order::kForward || Ord == Order::kReverse) && requires(const Fn& fn, const Series& series) {
            { std::invoke(fn, series) } noexcept -> std::same_as<void>;
        }
    void ForEach(const Fn& fn) const noexcept {
        const auto camera = [this, &fn] noexcept {
            if (camera_.has_value()) {
                std::invoke(fn, *camera_);
            }
        };

        if constexpr (Ord == Order::kForward) {
            std::invoke(fn, target_);

            for (const auto& series : empties_) {
                std::invoke(fn, series);
            }

            camera();
        } else {
            camera();

            for (const auto& series : empties_ | std::views::reverse) {
                std::invoke(fn, series);
            }

            std::invoke(fn, target_);
        }
    }

  private:
    friend class sync::Sampler;

    [[nodiscard]] std::error_code StoreEmpty(const size_t depth, const size_t idx, const Transform& val) noexcept {
        if (depth == empties_.size()) {
            if (const auto result = empties_.EmplaceBack(); !result.has_value()) {
                return result.error();
            }
        }

        empties_[depth][idx] = val;

        return {};
    }

    container::small::Vector<Series, 5uz> empties_;
    std::optional<Series> camera_;
    Series target_{};
    std::array<Eigen::Vector2f, N> pivot_{};
};
}  // namespace blur::object::frame
