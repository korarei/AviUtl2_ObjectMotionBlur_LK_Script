module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <Eigen/Geometry>

#include <filter2.h>
#include <plugin2.h>

module blur.object;

import std;

import blur.aviutl;

import :cache;
import :frame;
import :motion;
import :props;
import :renderer;
import :sync;

namespace blur::object {
namespace {
namespace aul = blur::aviutl;

[[nodiscard]] std::expected<motion::Trajectory, std::error_code> BuildMotion(
    const frame::Stencil& stencil, const FILTER_PROC_VIDEO* const ctx, const motion::Settings& settings) noexcept {
    const auto pull = [ctx, &settings]<size_t Curr, size_t N>(const std::span<const frame::Snapshot, N> input) noexcept
        -> std::expected<motion::Trajectory, std::error_code> {
        const auto sample = sync::Sampler::Pull(input, ctx);
        if (!sample.has_value()) {
            return std::unexpected(sample.error());
        }
        return motion::BuildTrajectory<Curr>(*sample, settings);
    };

    return stencil.Dispatch<motion::Trajectory>(pull);
}

bool Apply(FILTER_PROC_VIDEO* const ctx) {
    const bool has_image = ctx->object->width > 0 && ctx->object->height > 0;
    const bool should_blur = has_image && props::shutter::angle.value >= motion::kEpsilon;
    auto& instance = *static_cast<cache::Instance*>(ctx->userdata);
    const auto stencil = instance.Update(ctx);
    if (!stencil.has_value()) {
        const auto ec = stencil.error();
        if (ec == make_error_code(cache::Error::kObjectIdConflict)) {
            aul::logger::Error(ec);
        } else if (ec == make_error_code(cache::Error::kSnapshotUnavailable)) {
            if (should_blur) {
                aul::logger::Warn(L"snapshot unavailable for the current frame; skipping blur");
            }
        } else if (ec != make_error_code(cache::Error::kTooFewFrames)) {
            aul::logger::Warn(ec);
        }

        return has_image;
    }

    if (!should_blur) {
        return has_image;
    }

    const auto result = BuildMotion(*stencil, ctx,
                                    {
                                        .dims = Eigen::Vector2i(ctx->object->width, ctx->object->height).cast<float>(),
                                        .smoothness = 0.5f,
                                        .angle = static_cast<float>(props::shutter::angle.value),
                                        .phase = static_cast<float>(props::shutter::phase.value),
                                    });
    if (!result.has_value()) {
        aul::logger::Error(result.error());
        return false;
    }
    const auto& trajectory = *result;

    const auto limit = aul::context::GetState() == aul::context::State::kRendering
                           ? static_cast<int>(props::sampling::render::sample_limit.value)
                           : static_cast<int>(props::sampling::viewport::sample_limit.value);

    const auto sweep = motion::MeasureSweep(trajectory, std::max(limit / 8, 2));
    const int required_samples = static_cast<int>(std::clamp(std::ceil(sweep.max_path_length) + 1.0f, 2.0f, 65536.0f));

    const int32_t samples = std::clamp(limit, 2, required_samples);

    {
        Eigen::Vector2f origin;
        Eigen::Vector2f resolution;

        if (props::resize.value) {
            const auto size = sweep.bounds.sizes().array().ceil();
            if (!size.allFinite() || !sweep.bounds.min().allFinite()) {
                aul::logger::Error(L"non-finite image bounds");
                return false;
            }

            if ((size > 16384.0f).any()) {
                aul::logger::Warn(L"image size exceeds 16384x16384");

                resolution = size.cwiseMin(16384.0f);
                origin = sweep.bounds.min() + ((size.matrix() - resolution) * 0.5f);
            } else {
                resolution = size;
                origin = sweep.bounds.min();
            }

            Eigen::Map<Eigen::Vector2f>(&ctx->param->cx) -= origin + (resolution - trajectory.dims) * 0.5f;
        } else {
            origin = Eigen::Vector2f::Zero();
            resolution = trajectory.dims;
        }

        if (!ctx->copy_image_resource(L"resource:image", nullptr)) {
            aul::logger::Error(L"failed to copy image 'object' to 'resource:image'");
            return false;
        }

        ctx->set_image_data(nullptr, static_cast<int>(resolution.x()), static_cast<int>(resolution.y()));

        {
            static constexpr PIXEL_RGBA clear{0, 0, 0, 0};

            if (props::tint::source::value == 1) {
                const std::wstring_view path{props::tint::image::file.value};

                if (!path.empty()) {
                    if (!ctx->edit->is_support_media_file(props::tint::image::file.value, false)) {
                        aul::logger::Error(std::format(L"unsupported image file format: '{}'", path));
                        return false;
                    }

                    const auto src = std::format(L"image:{}", path);
                    if (!ctx->copy_image_resource(L"resource:map", src.c_str())) {
                        aul::logger::Error(std::format(L"failed to copy image '{}' to 'resource:map'", src));
                        return false;
                    }
                } else {
                    ctx->create_image_resource(L"resource:map", &clear, 1, 1);
                }
            } else if (props::tint::source::value == 2) {
                int map_layer = static_cast<int>(props::tint::layer::index.value);
                if (props::layer_reference::value == 1) {
                    map_layer += ctx->object->effect_layer + 1;
                }

                --map_layer;

                if (map_layer < 0 || map_layer == ctx->object->layer) {
                    ctx->create_image_resource(L"resource:map", &clear, 1, 1);
                } else if (ctx->get_image_object(map_layer, 0.0) == nullptr) {
                    aul::logger::Error(std::format(L"no object at layer {}, frame {}", map_layer + 1,
                                                   ctx->object->frame_s + ctx->object->frame));
                    return false;
                } else {
                    const auto src = std::format(L"layer:{}+", map_layer);
                    if (!ctx->copy_image_resource(L"resource:map", src.c_str())) {
                        aul::logger::Error(std::format(L"failed to copy image '{}' to 'resource:map'", src));
                        return false;
                    }
                }
            } else {
                ctx->create_image_resource(L"resource:map", &clear, 1, 1);
            }
        }

        auto* const dst = ctx->get_image_texture2d();
        auto* const img = ctx->get_image_resource_texture2d(L"resource:image");
        auto* const map = ctx->get_image_resource_texture2d(L"resource:map");

        if (img == nullptr || dst == nullptr || map == nullptr) {
            aul::logger::Error(L"failed to get 'ID3D11Texture2D' pointers");
            return false;
        }

        thread_local std::vector<renderer::Float2x3> matrices;
        matrices.resize(samples);
        motion::SampleTransforms(trajectory, matrices);

        int map_w = 0;
        {
            int map_h = 0;
            ctx->get_image_resource_size(L"resource:map", &map_w, &map_h);
        }

        const float mix = std::clamp(static_cast<float>(props::compositing::mix.value) * 0.01f, 0.0f, 1.0f) * 2.0f;
        const float falloff = std::clamp(static_cast<float>(props::shutter::falloff::amount.value) * 0.01f, 0.0f, 1.0f);
        const float edge = std::max(falloff, motion::kEpsilon);

        const renderer::Target target{
            .image = img,
            .map = map,
            .trajectory = matrices,
        };

        const renderer::Parameter param{
            .transform =
                {

                    {
                        trajectory.pose(0, 0),
                        trajectory.pose(0, 1),
                        trajectory.pose(0, 2),
                    },
                    {
                        trajectory.pose(1, 0),
                        trajectory.pose(1, 1),
                        trajectory.pose(1, 2),
                    },
                },
            .origin =
                {
                    origin.x(),
                    origin.y(),
                },
            .texel =
                {
                    1.0f / trajectory.dims.x(),
                    1.0f / trajectory.dims.y(),
                },
            .mix =
                {
                    std::min(2.0f - mix, 1.0f),
                    std::min(mix, 1.0f),
                },
            .falloff =
                {
                    props::shutter::falloff::edge::value == 0 ? motion::kEpsilon : edge,
                    props::shutter::falloff::edge::value == 1 ? motion::kEpsilon : edge,
                },
            .samples = samples,
            .map_inset = 0.5f / static_cast<float>(map_w),
            .alpha_mode = static_cast<float>(props::compositing::alpha_mode::value),
            .seed = static_cast<float>(resolution.x() * resolution.y()),
        };

        if (const auto ec = renderer::Render(
                dst,
                [&target, &param](const renderer::Context& ctx) -> std::error_code { return ctx.Draw(target, param); });
            ec != std::error_code{}) {
            aul::logger::Error(ec);
            return false;
        }
    }

    if (props::diagnostics.value) {
        const auto memory = instance.EstimateMemory(ctx->object->index);

        aul::logger::Info(
            std::format(L"\n"
                        L"Effect ID       : {}\n"
                        L"Index           : {}\n"
                        L"Required Samples: {}\n"
                        L"Samples         : {}\n"
                        L"Memory          : {} Bytes\n",
                        ctx->object->effect_id, ctx->object->index, required_samples, samples, memory));
    }

    return true;
}

void* Init([[maybe_unused]] const int64_t id) { return new cache::Instance{}; }

void Deinit([[maybe_unused]] const int64_t id, void* const userdata) { delete static_cast<cache::Instance*>(userdata); }

constinit FILTER_PLUGIN_TABLE desc{
    .flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_USERDATA,
    .name = L"ObjectMotionBlur_LK",
    .label = L"ぼかし",
    .information = L"ObjectMotionBlur_LK v" PROJECT_VERSION L" by Korarei",
    .items = props::layout.data(),
    .func_proc_video = Apply,
    .func_proc_audio = nullptr,
    .func_create = Init,
    .func_destroy = Deinit,
};
}  // namespace

void Register(HOST_APP_TABLE* const host) {
    host->register_filter_plugin(&desc);

    host->register_clear_cache_handler([]([[maybe_unused]] EDIT_SECTION* edit) { renderer::Reset(); });
}

void Unregister() { renderer::Reset(); }
}  // namespace blur::object
