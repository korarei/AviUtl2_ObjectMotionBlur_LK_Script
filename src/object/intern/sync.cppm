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

import :frame;

namespace blur::object::sync {
constexpr float kEpsilon = Eigen::NumTraits<float>::dummy_precision();

template <typename Fn>
concept EmptyHandler = requires(const Fn& fn, const EFFECT_HANDLE& fx) {
    { std::invoke(fn, fx) } noexcept -> std::same_as<std::error_code>;
};

enum class Error : uint8_t {
    kGetOutputImageParamFailed = 1u,
    kNonFiniteValue,
};

struct Query {
    struct Layer {
        int target;
        int min;
    } layer;
    struct Time {
        double offset;
        int frame;
    } time;
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;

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

template <EmptyHandler Fn>
[[nodiscard]] std::error_code WalkEmpties(const Query& query, const FILTER_PROC_VIDEO* const ctx,
                                          const Fn& fn) noexcept {
    const auto* const edit = ctx->edit;
    const auto& [layer, time] = query;

    if (auto* const target_obj = ctx->get_image_object(layer.target, time.offset);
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
    int child_layer = layer.target - 1;

    for (int cursor = layer.target - 1; cursor >= layer.min; --cursor) {
        if (!edit->get_layer_enable(cursor)) {
            continue;
        }

        auto* const obj = edit->find_object(cursor, time.frame);
        if (obj == nullptr || edit->get_object_layer_frame(obj).start > time.frame) {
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

                    if (*range >= layer.target - cursor) {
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

struct Sampler {
    [[nodiscard]] static frame::Snapshot Capture(const FILTER_PROC_VIDEO* ctx) noexcept;

    template <size_t N>
        requires frame::FixedExtent<N>
    [[nodiscard]] static std::expected<frame::Sample<N>, std::error_code> Pull(
        const std::span<const frame::Snapshot, N> snapshots, const FILTER_PROC_VIDEO* const ctx,
        const int layer_limit = 0) noexcept {
        using Sample = frame::Sample<N>;
        const int target_layer = ctx->object->layer;
        const int layer_count = layer_limit == 0 ? target_layer : std::min(layer_limit, target_layer);

        std::expected<Sample, std::error_code> result(std::in_place, typename Sample::Key{});
        const auto pull = [&]<bool CanWalk>(const double fps) noexcept -> std::error_code {
            for (size_t idx = 0uz; idx < N; ++idx) {
                const auto& snapshot = snapshots[idx];
                const double time_offset = snapshot.time() - ctx->object->time;

                {
                    OBJECT_IMAGE_PARAM base{};
                    if (!ctx->get_output_image_param(nullptr, time_offset, &base, sizeof(base))) {
                        return make_error_code(Error::kGetOutputImageParamFailed);
                    }

                    const auto& offset = snapshot.offset();

                    const Eigen::Vector2f pivot = Eigen::Vector2f(base.cx, base.cy) + offset.pivot;
                    const Eigen::Vector2f pos = Eigen::Vector2f(base.x, base.y) + offset.xform.pos;
                    const Eigen::Vector2f scale = Eigen::Vector2f(base.sx, base.sy).cwiseProduct(offset.xform.scale);
                    if (!pivot.allFinite() || !pos.allFinite() || !scale.allFinite()) {
                        return make_error_code(Error::kNonFiniteValue);
                    }

                    if ((scale.array() < 0.0f).any()) {
                        blur::aviutl::logger::Warn(L"negative scale is unsupported; clamping");
                    }

                    result->pivot_[idx] = pivot;
                    result->target_[idx] = {
                        .pos = -pos,
                        .scale = scale.cwiseMax(kEpsilon).cwiseInverse(),
                        .rot = -((base.rz / 360.0f) + offset.xform.rot),
                    };
                }

                if (snapshot.camera().view == frame::Camera::View::kCamera) {
                    const auto& src = snapshot.camera().xform;
                    if ((src.scale.array() < 0.0f).any()) {
                        blur::aviutl::logger::Warn(L"negative scale is unsupported; clamping");
                    }

                    auto& camera = result->camera_;
                    (camera.has_value() ? *camera : camera.emplace())[idx] = {
                        .pos = -src.pos,
                        .scale = src.scale.cwiseMax(kEpsilon).cwiseInverse(),
                        .rot = -src.rot,
                    };
                }

                if constexpr (CanWalk) {
                    const auto* const edit = ctx->edit;
                    const double frame_pos = static_cast<double>(ctx->object->frame_s) + (snapshot.time() * fps);
                    const Query query{
                        .layer =
                            {
                                .target = target_layer,
                                .min = target_layer - layer_count,
                            },
                        .time =
                            {
                                .offset = time_offset,
                                .frame = NumericCast<int>(frame_pos + 1e-8),
                            },
                    };

                    constexpr size_t hint = 5uz;
                    const auto write = [&query, ctx, edit, idx,
                                        frame_pos](Sample::Empties::Cursor& cursor) noexcept -> std::error_code {
                        return WalkEmpties(
                            query, ctx,
                            [&cursor, edit, idx, frame_pos](const EFFECT_HANDLE& empty) noexcept -> std::error_code {
                                const auto series = cursor.Next();
                                if (!series.has_value()) {
                                    return series.error();
                                }

                                frame::Transform& dst = series->get()[idx];
                                double v = 0.0;

                                if (edit->get_effect_track_value(empty, L"X", frame_pos, &v)) {
                                    dst.pos.x() = -NumericCast<float>(v);
                                } else {
                                    blur::aviutl::logger::Warn(L"failed to get 'X' from 'グループ制御'; assuming 0");
                                }

                                if (edit->get_effect_track_value(empty, L"Y", frame_pos, &v)) {
                                    dst.pos.y() = -NumericCast<float>(v);
                                } else {
                                    blur::aviutl::logger::Warn(L"failed to get 'Y' from 'グループ制御'; assuming 0");
                                }

                                if (edit->get_effect_track_value(empty, L"拡大率", frame_pos, &v)) {
                                    if (v < 0.0) {
                                        blur::aviutl::logger::Warn(L"negative scale is unsupported; clamping");
                                    }

                                    dst.scale = Eigen::Vector2f::Constant(
                                        1.0f / std::max(NumericCast<float>(v) * 0.01f, kEpsilon));
                                } else {
                                    blur::aviutl::logger::Warn(
                                        L"failed to get '拡大率' from 'グループ制御'; assuming 100");
                                }

                                if (edit->get_effect_track_value(empty, L"Z軸回転", frame_pos, &v)) {
                                    dst.rot = -NumericCast<float>(v) / 360.0f;
                                } else {
                                    blur::aviutl::logger::Warn(
                                        L"failed to get 'Z軸回転' from 'グループ制御'; assuming 0");
                                }

                                return {};
                            });
                    };

                    if (const auto ec = result->empties_.Write(write, hint); ec != std::error_code{}) {
                        return ec;
                    }
                }
            }

            return {};
        };

        const auto ec = layer_count > 0
                            ? pull.template operator()<true>(static_cast<double>(ctx->scene->rate) / ctx->scene->scale)
                            : pull.template operator()<false>(0.0);
        if (ec != std::error_code{}) {
            result = std::unexpected(ec);
        }

        return result;
    }
};
}  // namespace blur::object::sync

template <>
struct std::is_error_code_enum<blur::object::sync::Error> : std::true_type {};
