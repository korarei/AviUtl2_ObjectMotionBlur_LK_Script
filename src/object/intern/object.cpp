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
import :motion;
import :props;
import :renderer;
import :sync;

namespace blur::object {
namespace {
namespace aul = blur::aviutl;

bool Apply(FILTER_PROC_VIDEO* const ctx) {
    if (ctx->object->width <= 0 || ctx->object->height <= 0) {
        return false;
    }

    if (props::shutter::angle.value < motion::kEpsilon) {
        return true;
    }

    auto& instance = *static_cast<cache::Instance*>(ctx->userdata);
    const auto stencil = instance.Update(ctx);
    if (!stencil.has_value()) {
        if (stencil.error() == make_error_code(cache::Error::kObjectIdConflict)) {
            aul::logger::Error(stencil.error());
        } else if (stencil.error() != make_error_code(cache::Error::kTooFewFrames)) {
            aul::logger::Warn(stencil.error());
        }

        return true;
    }

    const auto& [frames, curr] = *stencil;
    if (!(frames[curr].time >= 0.0)) {
        aul::logger::Warn(L"no motion data for this frame; skipping blur");
        return true;
    }

    std::array<sync::Snapshot, 2uz> hold{};
    std::span<const sync::Snapshot, 2uz> input(hold);
    if (curr >= 1uz && frames[curr - 1uz].time >= 0.0) {
        input = frames.subspan(curr - 1uz).first<2uz>();
    } else {
        hold.fill(frames[curr]);
    }

    const auto synced = sync::Pull<2uz>(input, ctx);
    if (!synced.has_value()) {
        aul::logger::Error(synced.error());
        return false;
    }

    motion::Trace<2uz> trace{
        .pivots = synced->pivot(),
    };
    const auto trace_error = synced->ForEach([&trace](const sync::Sample<2uz>::Series& series) {
        std::array<motion::Transform, 2uz> out{};
        for (size_t j = 0uz; j < 2uz; ++j) {
            out[j] = {
                .position = series[j].pos,
                .scale = series[j].scale,
                .rotation = series[j].rot,
            };
        }
        trace.transforms.Push(out);
    });
    if (trace_error != std::error_code{}) {
        aul::logger::Error(trace_error);
        return false;
    }

    const auto object = motion::BuildObject(
        trace, Eigen::Vector2i(ctx->object->width, ctx->object->height).cast<float>(),
        static_cast<float>(props::shutter::angle.value), static_cast<float>(props::shutter::phase.value));

    const auto limit = aul::context::GetState() == aul::context::State::kRendering
                           ? static_cast<int>(props::sampling::render::sample_limit.value)
                           : static_cast<int>(props::sampling::viewport::sample_limit.value);

    const auto metrics = motion::ComputeMetrics(object, std::max(limit / 8, 2));
    const int required_samples = static_cast<int>(std::clamp(std::ceil(metrics.length) + 1.0f, 2.0f, 65536.0f));

    const int32_t samples = std::clamp(limit, 2, required_samples);

    {
        Eigen::Vector2f origin;
        Eigen::Vector2f resolution;

        if (props::resize.value) {
            const auto size = metrics.box.sizes().array().ceil();
            if (!size.allFinite() || !metrics.box.min().allFinite()) {
                aul::logger::Error(L"Image bounds are not finite");
                return false;
            }

            if ((size > 16384.0f).any()) {
                aul::logger::Warn(L"Image size exceeds maximum limit of 16384x16384");

                resolution = size.cwiseMin(16384.0f);
                origin = metrics.box.min() + ((size.matrix() - resolution) * 0.5f);
            } else {
                resolution = size;
                origin = metrics.box.min();
            }

            Eigen::Map<Eigen::Vector2f>(&ctx->param->cx) -= origin + (resolution - object.dimensions) * 0.5f;
        } else {
            origin = Eigen::Vector2f::Zero();
            resolution = object.dimensions;
        }

        if (!ctx->copy_image_resource(L"resource:image", nullptr)) {
            aul::logger::Error(L"Failed to copy image 'object' to 'resource:image'");
            return false;
        }

        ctx->set_image_data(nullptr, static_cast<int>(resolution.x()), static_cast<int>(resolution.y()));

        {
            static constexpr PIXEL_RGBA clear{0, 0, 0, 0};

            if (props::tint::source::value == 1) {
                const std::wstring_view path{props::tint::image::file.value};

                if (!path.empty()) {
                    if (!ctx->edit->is_support_media_file(props::tint::image::file.value, false)) {
                        aul::logger::Error(std::format(L"Unsupported image file format: '{}'", path));
                        return false;
                    }

                    const auto src = std::format(L"image:{}", path);
                    if (!ctx->copy_image_resource(L"resource:map", src.c_str())) {
                        aul::logger::Error(std::format(L"Failed to copy image '{}' to 'resource:map'", src));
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
                    aul::logger::Error(std::format(L"No object exists at layer {}, frame {}", map_layer + 1,
                                                   ctx->object->frame_s + ctx->object->frame));
                    return false;
                } else {
                    const auto src = std::format(L"layer:{}+", map_layer);
                    if (!ctx->copy_image_resource(L"resource:map", src.c_str())) {
                        aul::logger::Error(std::format(L"Failed to copy image '{}' to image 'resource:map'", src));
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
            aul::logger::Error(L"Failed to get 'ID3D11Texture2D' pointers");
            return false;
        }

        thread_local std::vector<renderer::Float2x3> trajectory;
        motion::BakeTrajectory(object, samples, trajectory);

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
            .trajectory = trajectory,
        };

        const renderer::Parameter param{
            .transform =
                {

                    {
                        object.transform(0, 0),
                        object.transform(0, 1),
                        object.transform(0, 2),
                    },
                    {
                        object.transform(1, 0),
                        object.transform(1, 1),
                        object.transform(1, 2),
                    },
                },
            .origin =
                {
                    origin.x(),
                    origin.y(),
                },
            .texel =
                {
                    1.0f / object.dimensions.x(),
                    1.0f / object.dimensions.y(),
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
