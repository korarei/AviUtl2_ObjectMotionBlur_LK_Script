module blur.object:sync;

import std.compat;

import blur.aviutl;
import blur.container;
import blur.eigen;
import blur.error;
import blur.string;

import :frame;

namespace blur::object::sync {
enum class Error : uint8_t {
    kNonFiniteValue = 1u,
    kGetTransformFailed,
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;

class Sampler {
  public:
    Sampler() = delete;

    [[nodiscard]] static frame::Snapshot Capture(const FILTER_PROC_VIDEO* ctx) noexcept;

    template <size_t Curr, size_t N>
        requires container::FixedExtent<N> && (Curr < N)
    [[nodiscard]] static std::expected<frame::Sample<N>, std::error_code> Pull(
        const std::span<const frame::Snapshot, N> snapshots, const FILTER_PROC_VIDEO* const ctx,
        const int layer_limit = 0) noexcept {
        using Sample = frame::Sample<N>;

        std::expected<Sample, std::error_code> result(std::in_place, typename Sample::Key{});
        {
            const int target_layer = ctx->object->layer;
            const int layer_count = layer_limit == 0 ? target_layer : std::min(layer_limit, target_layer);

            const auto pull = [&]<bool CanResolve>(const double fps) noexcept -> std::error_code {
                bool has_user_view = false;

                for (size_t idx = 0uz; idx < N; ++idx) {
                    const auto& snapshot = snapshots[idx];
                    const double time_offset = snapshot.time() - ctx->object->time;
                    if (!std::isfinite(time_offset)) {
                        return make_error_code(Error::kNonFiniteValue);
                    }

                    {
                        OBJECT_IMAGE_PARAM base{};
                        if (!ctx->get_output_image_param(nullptr, time_offset, &base, sizeof(base))) {
                            return make_error_code(Error::kGetTransformFailed);
                        }

                        const auto& offset = snapshot.offset();
                        const Eigen::Vector2f pivot = Eigen::Vector2f(base.cx, base.cy) + offset.pivot;
                        const Eigen::Vector2f pos = Eigen::Vector2f(base.x, base.y) + offset.xform.pos;
                        const Eigen::Vector2f scale =
                            Eigen::Vector2f(base.sx, base.sy).cwiseProduct(offset.xform.scale);
                        if (!pivot.allFinite() || !pos.allFinite() || !scale.allFinite()) {
                            return make_error_code(Error::kNonFiniteValue);
                        }

                        if ((scale.array() < 0.0f).any()) {
                            aviutl::logger::Warn(L"negative scale is unsupported; clamping");
                        }

                        result->pivot_[idx] = pivot;
                        result->target_[idx] = {
                            .pos = -pos,
                            .scale = scale.cwiseMax(kEpsilon).cwiseInverse(),
                            .rot = -((base.rz / 360.0f) + offset.xform.rot),
                        };
                    }

                    if (snapshots[Curr].camera().view != frame::Camera::View::kUser) {
                        switch (snapshot.camera().view) {
                            case frame::Camera::View::kCamera: {
                                const auto& src = snapshot.camera().xform;
                                if ((src.scale.array() < 0.0f).any()) {
                                    aviutl::logger::Warn(L"negative scale is unsupported; clamping");
                                }

                                auto& camera = result->camera_;
                                (camera.has_value() ? *camera : camera.emplace())[idx] = {
                                    .pos = -src.pos,
                                    .scale = src.scale.cwiseMax(kEpsilon).cwiseInverse(),
                                    .rot = -src.rot,
                                };
                                break;
                            }
                            case frame::Camera::View::kUser:
                                has_user_view = true;
                                break;
                            case frame::Camera::View::kNone:
                                break;
                        }
                    }

                    if constexpr (CanResolve) {
                        const Query query{
                            .layer =
                                {
                                    .target = target_layer,
                                    .min = target_layer - layer_count,
                                },
                            .time =
                                {
                                    .offset = time_offset,
                                    .frame = static_cast<double>(ctx->object->frame_s) + (snapshot.time() * fps),
                                },
                        };

                        // Match upstream transforms by depth because layers and object IDs can change between frames.
                        const auto collect = [&result, idx](const size_t depth, const frame::Transform& val) noexcept {
                            return result->StoreEmpty(depth, idx, val);
                        };

                        if (const auto ec = ResolveUpstream(query, ctx, collect); ec != std::error_code{}) {
                            return ec;
                        }
                    }
                }

                if (has_user_view) {
                    aviutl::logger::Warn(L"cached frames include edit view; camera data may be incomplete");
                }

                return {};
            };

            if (const auto ec = layer_count > 0 ? pull.template operator()<true>(static_cast<double>(ctx->scene->rate) /
                                                                                 ctx->scene->scale)
                                                : pull.template operator()<false>(0.0);
                ec != std::error_code{}) {
                result = std::unexpected(ec);
            }
        }

        return result;
    }

  private:
    struct Query {
        struct Layer {
            int target;
            int min;
        };

        struct Time {
            double offset;
            double frame;
        };

        Layer layer;
        Time time;
    };

    static constexpr float kEpsilon = Eigen::NumTraits<float>::dummy_precision();

    [[nodiscard]] static frame::Transform ReadEmpty(const EFFECT_HANDLE& fx, double frame,
                                                    const EDIT_SECTION& edit) noexcept;

    template <typename T>
        requires std::same_as<T, float> || std::same_as<T, int>
    [[nodiscard]] static T NumericCast(const double val) noexcept {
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

        aviutl::logger::Error(L"value out of range in 'NumericCast'; assuming 0");
        return T{};
#else
        return static_cast<T>(val);
#endif
    }

    template <typename Fn>
        requires requires(const Fn& fn, size_t depth, frame::Transform val) {
            { std::invoke(fn, depth, std::move(val)) } noexcept -> std::same_as<std::error_code>;
        }
    [[nodiscard]] static std::error_code ResolveUpstream(const Query& query, const FILTER_PROC_VIDEO* const ctx,
                                                         const Fn& fn) noexcept {
        const auto* const edit = ctx->edit;
        const auto& [layer, time] = query;

        if (auto* const target_object = ctx->get_image_object(layer.target, time.offset);
            target_object == nullptr || !edit->get_object_flag(target_object, OBJECT_FLAG_TYPE::ENABLE_GROUP)) {
            return {};
        }

        int warp_layer = -1;
        int child_layer = layer.target - 1;
        {
            const auto parse_range = [edit](const EFFECT_HANDLE& fx,
                                            const wchar_t* const name) noexcept -> std::expected<int, std::error_code> {
                const auto* const alias = edit->get_effect_item_value(fx, L"対象レイヤー数");
                if (alias == nullptr) {
                    try {
                        aviutl::logger::Warn(std::format(L"failed to get '対象レイヤー数' from '{}'; skipping", name));
                    } catch (const std::bad_alloc&) {
                        return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
                    } catch (...) {
                        return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
                    }

                    return -1;
                }

                const auto range = string::Parse<int>(alias);
                if (!range.has_value()) {
                    return std::unexpected(range.error());
                }

                return *range == 0 ? std::numeric_limits<int>::max() : *range;
            };

            // Compensate for rounding errors just below an integer frame before truncation.
            const double val = time.frame + 1e-8;
            if (val >= std::numeric_limits<int>::max() + 1.0) {
                return std::make_error_code(std::errc::result_out_of_range);
            }

            const int frame = static_cast<int>(val);

            size_t depth = 0uz;

            for (int cursor = layer.target - 1; cursor >= layer.min; --cursor) {
                if (!edit->get_layer_enable(cursor)) {
                    continue;
                }

                auto* const object = edit->find_object(cursor, frame);
                if (object == nullptr || edit->get_object_layer_frame(object).start > frame) {
                    continue;
                }

                auto* const candidate = edit->get_effect_handle(object, 0);
                if (candidate == nullptr || !edit->get_effect_enable(candidate)) {
                    continue;
                }

                {
                    int type = 0;
                    int flags = 0;
                    if (!edit->get_effect_type_flag(candidate, &type, &flags)) {
                        aviutl::logger::Warn(L"failed to get effect type and flags; skipping");
                        continue;
                    }

                    if (type != EDIT_HANDLE::EFFECT_TYPE_CONTROL || (flags & ~EDIT_HANDLE::EFFECT_FLAG_VIDEO) != 0) {
                        continue;
                    }
                }

                {
                    const auto* const name = edit->get_effect_name(candidate);
                    if (name == nullptr || *name == L'\0') {
                        aviutl::logger::Warn(L"failed to get effect name; skipping");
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
                }

                if (const auto ec = std::invoke(fn, depth, ReadEmpty(candidate, time.frame, *edit));
                    ec != std::error_code{}) {
                    return ec;
                }

                ++depth;
                child_layer = cursor;

                if (!edit->get_object_flag(object, OBJECT_FLAG_TYPE::ENABLE_GROUP)) {
                    break;
                }
            }
        }

        if (child_layer < warp_layer) {
            aviutl::logger::Warn(L"'時間制御(オブジェクト)' inside 'グループ制御' is not supported");
        }

        return {};
    }
};
}  // namespace blur::object::sync

template <>
struct std::is_error_code_enum<blur::object::sync::Error> : std::true_type {};
