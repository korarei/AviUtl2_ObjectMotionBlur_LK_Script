module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <Eigen/Core>

#include <filter2.h>
#include <plugin2.h>

module blur.object:sync;

import std;

import blur.aviutl;
import blur.error;
import blur.string;

namespace blur::object::sync {
constexpr float kEpsilon = Eigen::NumTraits<float>::dummy_precision();
constexpr size_t kFixedEmptyCapacity = 5uz;

template <size_t N>
concept FixedExtent = N > 0uz && N != std::dynamic_extent;

template <typename T>
concept HybridVectorElement =
    std::is_object_v<T> && std::same_as<T, std::remove_cv_t<T>> && !std::same_as<T, bool> &&
    !std::same_as<T, std::in_place_t> && !std::same_as<T, std::nullopt_t> && requires { sizeof(T); } &&
    std::default_initializable<T> && std::is_move_constructible_v<T>;

template <typename Fn, typename Arg>
concept FallibleCallback = requires(const Fn& fn, Arg&& arg) {
    { std::invoke(fn, std::forward<Arg>(arg)) } noexcept -> std::same_as<std::error_code>;
};

template <typename Fn, typename Arg>
concept ForEachCallback = requires(const Fn& fn, Arg&& arg) {
    { std::invoke(fn, std::forward<Arg>(arg)) } -> std::same_as<void>;
};

enum class Error : uint8_t {
    kGetOutputImageParamFailed = 1u,
    kNonFiniteValue,
};

struct Transform {
    Eigen::Vector2f pos = Eigen::Vector2f::Zero();
    Eigen::Vector2f scale = Eigen::Vector2f::Ones();
    float rot = 0.0f;

    bool operator==(const Transform&) const = default;
};

struct Offset {
    Eigen::Vector2f pivot = Eigen::Vector2f::Zero();
    Transform xform{};

    bool operator==(const Offset&) const = default;
};

struct Camera {
    enum class View : uint8_t {
        kNone = 0u,
        kCamera = 1u,
        kUser = 2u,
    };

    Transform xform{};
    View view = View::kNone;

    bool operator==(const Camera&) const = default;
};

struct Snapshot {
    double time = 0.0;
    Offset offset{};
    Camera camera{};

    bool operator==(const Snapshot&) const = default;
};

struct Scan {
    struct Layer {
        int target;
        int min;
    } layer;
    struct Time {
        double offset;
        int frame;
    } time;
};

template <typename T, size_t FixedCapacity>
    requires HybridVectorElement<T> && FixedExtent<FixedCapacity>
class HybridVector {
  public:
    enum class Order : uint8_t {
        kForward = 0u,
        kReverse = 1u,
    };

    class Cursor {
      public:
        Cursor(const Cursor&) noexcept = delete;
        Cursor& operator=(const Cursor&) noexcept = delete;
        Cursor(Cursor&&) noexcept = delete;
        Cursor& operator=(Cursor&&) noexcept = delete;

        [[nodiscard]] std::expected<std::reference_wrapper<T>, std::error_code> Next() noexcept try {
            if (pos_ < FixedCapacity) {
                if (pos_ == owner_.fixed_size_) {
                    owner_.fixed_[pos_].emplace();
                    ++owner_.fixed_size_;
                }

                return std::ref(*owner_.fixed_[pos_++]);
            }

            auto& vals = owner_.dynamic_;
            const size_t idx = pos_ - FixedCapacity;

            if (idx < vals.size()) {
                ++pos_;
                return std::ref(vals[idx]);
            }

            if (idx == 0uz) {
                vals.reserve(limit_ - FixedCapacity);
            }

            auto& val = vals.emplace_back();
            ++pos_;

            return std::ref(val);
        } catch (const std::bad_alloc&) {
            return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
        } catch (const std::length_error&) {
            return std::unexpected(std::make_error_code(std::errc::value_too_large));
        } catch (...) {
            return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
        }

      private:
        friend class HybridVector;

        explicit Cursor(HybridVector& owner, const size_t limit) noexcept : owner_(owner), limit_(limit) {}
        ~Cursor() noexcept = default;

        HybridVector& owner_;
        const size_t limit_;
        size_t pos_ = 0uz;
    };

    template <typename Fn>
        requires FallibleCallback<Fn, Cursor&>
    [[nodiscard]] std::error_code Write(const size_t limit, const Fn& fn) noexcept {
        Cursor cursor(*this, limit);
        return std::invoke(fn, cursor);
    }

    template <Order Ord = Order::kForward, typename Fn>
        requires ForEachCallback<Fn, const T&> && (Ord == Order::kForward || Ord == Order::kReverse)
    [[nodiscard]] std::error_code ForEach(const Fn& fn) const noexcept try {
        if constexpr (Ord == Order::kReverse) {
            for (const auto& val : dynamic_ | std::views::reverse) {
                std::invoke(fn, val);
            }

            for (size_t pos = fixed_size_; pos-- > 0uz;) {
                std::invoke(fn, *fixed_[pos]);
            }
        } else {
            for (size_t pos = 0uz; pos < fixed_size_; ++pos) {
                std::invoke(fn, *fixed_[pos]);
            }

            for (const auto& val : dynamic_) {
                std::invoke(fn, val);
            }
        }
        return {};
    } catch (const std::bad_alloc&) {
        return std::make_error_code(std::errc::not_enough_memory);
    } catch (const std::length_error&) {
        return std::make_error_code(std::errc::value_too_large);
    } catch (...) {
        return error::generic::Error::kUnexpectedException;
    }

  private:
    std::array<std::optional<T>, FixedCapacity> fixed_{};
    std::vector<T> dynamic_;
    size_t fixed_size_ = 0uz;
};

template <size_t N>
    requires FixedExtent<N>
class Sample {
  public:
    using Series = std::array<Transform, N>;
    using Empties = HybridVector<Series, kFixedEmptyCapacity>;

    class Key {
        template <size_t M>
            requires FixedExtent<M>
        friend std::expected<Sample<M>, std::error_code> Pull(std::span<const Snapshot, M> snapshots,
                                                              const FILTER_PROC_VIDEO* ctx, int layer_limit) noexcept;

        Key() noexcept = default;
    };

    explicit Sample([[maybe_unused]] const Key key) noexcept {}

    [[nodiscard]] const std::array<Eigen::Vector2f, N>& pivot() const noexcept { return pivot_; }

    template <typename Fn>
        requires ForEachCallback<Fn, const Series&>
    [[nodiscard]] std::error_code ForEach(const Fn& fn) const noexcept try {
        if (camera_.has_value()) {
            std::invoke(fn, *camera_);
        }

        if (const auto ec = empties_.template ForEach<Empties::Order::kReverse>(fn); ec != std::error_code{}) {
            return ec;
        }

        std::invoke(fn, target_);

        return {};
    } catch (const std::bad_alloc&) {
        return std::make_error_code(std::errc::not_enough_memory);
    } catch (const std::length_error&) {
        return std::make_error_code(std::errc::value_too_large);
    } catch (...) {
        return error::generic::Error::kUnexpectedException;
    }

    [[nodiscard]] std::array<Eigen::Vector2f, N>& pivot([[maybe_unused]] const Key key) noexcept { return pivot_; }
    [[nodiscard]] std::optional<Series>& camera([[maybe_unused]] const Key key) noexcept { return camera_; }
    [[nodiscard]] Empties& empties([[maybe_unused]] const Key key) noexcept { return empties_; }
    [[nodiscard]] Series& target([[maybe_unused]] const Key key) noexcept { return target_; }

  private:
    std::array<Eigen::Vector2f, N> pivot_{};
    std::optional<Series> camera_;
    Empties empties_;
    Series target_{};
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;

[[nodiscard]] Snapshot Capture(const FILTER_PROC_VIDEO* ctx) noexcept;

template <typename T>
    requires std::same_as<T, float> || std::same_as<T, int>
[[nodiscard]] T NumericCast(const double val) noexcept {
#ifndef NDEBUG
    if constexpr (std::same_as<T, int>) {
        if (val > std::numeric_limits<T>::lowest() - 1.0 && val < std::numeric_limits<T>::max() + 1.0) {
            return static_cast<T>(val);
        }
    } else {
        static_assert(std::same_as<T, float>);
        if (val >= std::numeric_limits<T>::lowest() && val <= std::numeric_limits<T>::max()) {
            return static_cast<T>(val);
        }
    }

    blur::aviutl::logger::Error(L"value out of range in 'NumericCast'; assuming 0");
    return T{};
#else
    return static_cast<T>(val);
#endif
}

template <typename Fn>
    requires FallibleCallback<Fn, const EFFECT_HANDLE&>
[[nodiscard]] std::error_code WalkEmpties(const Scan& scan, const FILTER_PROC_VIDEO* const ctx, const Fn& fn) noexcept {
    const auto* const edit = ctx->edit;
    const auto& [layer_scan, scan_time] = scan;

    if (auto* const target_obj = ctx->get_image_object(layer_scan.target, scan_time.offset);
        target_obj == nullptr || !edit->get_object_flag(target_obj, OBJECT_FLAG_TYPE::ENABLE_GROUP)) {
        return {};
    }

    const auto parse_range = [edit](const EFFECT_HANDLE& fx,
                                    const wchar_t* const name) noexcept -> std::expected<int, std::error_code> {
        const auto* const alias = edit->get_effect_item_value(fx, L"対象レイヤー数");
        if (alias == nullptr) {
            try {
                blur::aviutl::logger::Warn(std::format(L"failed to get '対象レイヤー数' from '{}'; skipping", name));
            } catch (const std::bad_alloc&) {
                return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
            } catch (...) {
                return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
            }

            return -1;
        }

        const auto range = blur::string::Parse<int>(alias);
        if (!range.has_value()) {
            return std::unexpected(range.error());
        }

        return *range == 0 ? std::numeric_limits<int>::max() : *range;
    };

    int warp_layer = -1;
    int child_layer = layer_scan.target - 1;

    for (int cursor = layer_scan.target - 1; cursor >= layer_scan.min; --cursor) {
        if (!edit->get_layer_enable(cursor)) {
            continue;
        }

        auto* const obj = edit->find_object(cursor, scan_time.frame);
        if (obj == nullptr || edit->get_object_layer_frame(obj).start > scan_time.frame) {
            continue;
        }

        auto* const candidate = edit->get_effect_handle(obj, 0);
        if (candidate == nullptr || !edit->get_effect_enable(candidate)) {
            continue;
        }

        {
            int type = 0;
            int flags = 0;
            if (!edit->get_effect_type_flag(candidate, &type, &flags)) {
                blur::aviutl::logger::Warn(L"failed to get effect type and flags; skipping");
                continue;
            }

            if (type != EDIT_HANDLE::EFFECT_TYPE_CONTROL || (flags & ~EDIT_HANDLE::EFFECT_FLAG_VIDEO) != 0) {
                continue;
            }
        }

        const auto* const name = edit->get_effect_name(candidate);
        if (name == nullptr || *name == L'\0') {
            blur::aviutl::logger::Warn(L"failed to get effect name; skipping");
            continue;
        }

        switch (*name) {
            case L'グ': {
                const auto range = parse_range(candidate, name);
                if (!range.has_value()) {
                    return range.error();
                }

                if (*range < child_layer - cursor) {
                    continue;
                }

                break;
            }
            case L'時': {
                if (warp_layer < 0) {
                    const auto range = parse_range(candidate, name);
                    if (!range.has_value()) {
                        return range.error();
                    }

                    if (*range >= layer_scan.target - cursor) {
                        warp_layer = cursor;
                    }
                }

                continue;
            }
            default:
                continue;
        }

        if (const auto ec = std::invoke(fn, candidate); ec != std::error_code{}) {
            return ec;
        }

        child_layer = cursor;

        if (!edit->get_object_flag(obj, OBJECT_FLAG_TYPE::ENABLE_GROUP)) {
            break;
        }
    }

    if (child_layer < warp_layer) {
        blur::aviutl::logger::Warn(L"'時間制御(オブジェクト)' inside 'グループ制御' is not supported");
    }

    return {};
}

template <size_t N>
    requires FixedExtent<N>
[[nodiscard]] std::expected<Sample<N>, std::error_code> Pull(const std::span<const Snapshot, N> snapshots,
                                                             const FILTER_PROC_VIDEO* const ctx,
                                                             const int layer_limit = 0) noexcept {
    const int target_layer = ctx->object->layer;
    const int layer_count = layer_limit == 0 ? target_layer : std::min(layer_limit, target_layer);

    const auto pull = [&]<bool CanScan>(const double fps) noexcept -> std::expected<Sample<N>, std::error_code> {
        const typename Sample<N>::Key key{};
        std::expected<Sample<N>, std::error_code> result(std::in_place, key);

        for (size_t idx = 0uz; idx < N; ++idx) {
            const auto& snapshot = snapshots[idx];
            const double time_offset = snapshot.time - ctx->object->time;

            {
                OBJECT_IMAGE_PARAM base{};
                if (!ctx->get_output_image_param(nullptr, time_offset, &base, sizeof(base))) {
                    return std::unexpected(make_error_code(Error::kGetOutputImageParamFailed));
                }

                const auto& offset = snapshot.offset;

                const Eigen::Vector2f pivot = Eigen::Vector2f(base.cx, base.cy) + offset.pivot;
                const Eigen::Vector2f pos = Eigen::Vector2f(base.x, base.y) + offset.xform.pos;
                const Eigen::Vector2f scale = Eigen::Vector2f(base.sx, base.sy).cwiseProduct(offset.xform.scale);
                if (!pivot.allFinite() || !pos.allFinite() || !scale.allFinite()) {
                    return std::unexpected(make_error_code(Error::kNonFiniteValue));
                }

                if ((scale.array() < 0.0f).any()) {
                    blur::aviutl::logger::Warn(L"negative scale is unsupported; clamping");
                }

                result->pivot(key)[idx] = pivot;
                result->target(key)[idx] = {
                    .pos = -pos,
                    .scale = scale.cwiseMax(kEpsilon).cwiseInverse(),
                    .rot = -((base.rz / 360.0f) + offset.xform.rot),
                };
            }

            if (snapshot.camera.view == Camera::View::kCamera) {
                const auto& src = snapshot.camera.xform;
                if ((src.scale.array() < 0.0f).any()) {
                    blur::aviutl::logger::Warn(L"negative scale is unsupported; clamping");
                }

                auto& camera = result->camera(key);
                (camera.has_value() ? *camera : camera.emplace())[idx] = {
                    .pos = -src.pos,
                    .scale = src.scale.cwiseMax(kEpsilon).cwiseInverse(),
                    .rot = -src.rot,
                };
            }

            if constexpr (CanScan) {
                const auto* const edit = ctx->edit;
                const double frame = static_cast<double>(ctx->object->frame_s) + (snapshot.time * fps);
                const Scan scan{
                    .layer =
                        {
                            .target = target_layer,
                            .min = target_layer - layer_count,
                        },
                    .time =
                        {
                            .offset = time_offset,
                            .frame = NumericCast<int>(frame + 1e-8),
                        },
                };

                const auto ec = result->empties(key).Write(
                    static_cast<size_t>(layer_count),
                    [&scan, ctx, edit, idx, frame](Sample<N>::Empties::Cursor& cursor) noexcept -> std::error_code {
                        return WalkEmpties(
                            scan, ctx,
                            [&cursor, edit, idx, frame](const EFFECT_HANDLE& empty) noexcept -> std::error_code {
                                const auto series = cursor.Next();
                                if (!series.has_value()) {
                                    return series.error();
                                }

                                Transform& dst = series->get()[idx];
                                double v = 0.0;

                                if (edit->get_effect_track_value(empty, L"X", frame, &v)) {
                                    dst.pos.x() = -NumericCast<float>(v);
                                } else {
                                    blur::aviutl::logger::Warn(L"failed to get 'X' from 'グループ制御'; assuming 0");
                                }

                                if (edit->get_effect_track_value(empty, L"Y", frame, &v)) {
                                    dst.pos.y() = -NumericCast<float>(v);
                                } else {
                                    blur::aviutl::logger::Warn(L"failed to get 'Y' from 'グループ制御'; assuming 0");
                                }

                                if (edit->get_effect_track_value(empty, L"拡大率", frame, &v)) {
                                    if (v < 0.0) {
                                        blur::aviutl::logger::Warn(L"negative scale is unsupported; clamping");
                                    }

                                    dst.scale = Eigen::Vector2f::Constant(
                                        1.0f / std::max(NumericCast<float>(v) * 0.01f, kEpsilon));
                                } else {
                                    blur::aviutl::logger::Warn(
                                        L"failed to get '拡大率' from 'グループ制御'; assuming 100");
                                }

                                if (edit->get_effect_track_value(empty, L"Z軸回転", frame, &v)) {
                                    dst.rot = -NumericCast<float>(v) / 360.0f;
                                } else {
                                    blur::aviutl::logger::Warn(
                                        L"failed to get 'Z軸回転' from 'グループ制御'; assuming 0");
                                }

                                return {};
                            });
                    });

                if (ec != std::error_code{}) {
                    return std::unexpected(ec);
                }
            }
        }

        return result;
    };

    if (layer_count > 0) {
        return pull.template operator()<true>(static_cast<double>(ctx->scene->rate) / ctx->scene->scale);
    }

    return pull.template operator()<false>(0.0);
}
}  // namespace blur::object::sync

template <>
struct std::is_error_code_enum<blur::object::sync::Error> : std::true_type {};
