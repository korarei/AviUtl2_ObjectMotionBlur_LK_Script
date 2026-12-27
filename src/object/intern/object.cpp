module blur.object;

import std.compat;

import blur.aviutl;
import blur.eigen;
import blur.error;

import :cache;
import :motion;
import :props;
import :renderer;
import :sync;

namespace blur::object {
namespace {
namespace aul = aviutl;

bool Apply(FILTER_PROC_VIDEO* const ctx) noexcept try {
    const bool has_area = ctx->object->width > 0 && ctx->object->height > 0;
    if (ctx->userdata == nullptr) {
        return has_area;
    }

    auto& instance = *static_cast<cache::Instance*>(ctx->userdata);
    int required_samples = 0;
    int32_t samples = 0;

    {
        Eigen::Vector2f dims;
        Eigen::Vector2f origin;
        Eigen::Vector2f resolution;
        thread_local std::vector<renderer::Float2x3> matrices;

        {
            const bool should_blur = has_area && props::shutter::angle >= motion::kEpsilon;

            const auto stencil = instance.Update(ctx);
            if (!stencil.has_value()) {
                const auto ec = stencil.error();
                if (ec == make_error_code(cache::Error::kObjectIdConflict)) {
                    aul::logger::Error(ec);
                } else if (ec == make_error_code(cache::Error::kSnapshotUnavailable)) {
                    if (should_blur) {
                        aul::logger::Warn(L"snapshot unavailable for the current frame; skipping blur");
                    }
                } else if (ec != make_error_code(cache::Error::kTooFewFrames) &&
                           ec != make_error_code(cache::Error::kUnknownObjectCount)) {
                    aul::logger::Warn(ec);
                }

                return has_area;
            }

            if (!should_blur || stencil->size() < 2uz) {
                return has_area;
            }

            dims = Eigen::Vector2i(ctx->object->width, ctx->object->height).cast<float>();
            const auto trajectory = stencil->Dispatch<motion::Trajectory>(
                [ctx, &dims]<size_t Curr>(auto frames) noexcept -> std::expected<motion::Trajectory, std::error_code> {
                    const auto sample = sync::Sampler::Pull<Curr>(frames, ctx);
                    if (!sample.has_value()) {
                        return std::unexpected(sample.error());
                    }

                    return motion::Trajectory::Build<Curr>(*sample, dims, 0.5f);
                });
            if (!trajectory.has_value()) {
                aul::logger::Error(trajectory.error());
                return false;
            }

            const motion::Exposure exposure{
                .st = static_cast<float>(props::shutter::phase) / 360.0f,
                .span = static_cast<float>(props::shutter::angle) / 360.0f,
            };

            {
                const auto limit = aul::context::GetState() == aul::context::State::kRendering
                                       ? static_cast<int>(props::sampling::render::sample_limit)
                                       : static_cast<int>(props::sampling::viewport::sample_limit);

                const auto sweep = trajectory->Measure(exposure, std::max(limit / 8, 2));
                required_samples = static_cast<int>(std::clamp(std::ceil(sweep.max_path_len) + 1.0f, 2.0f, 65536.0f));
                samples = std::clamp(limit, 2, required_samples);

                matrices.resize(samples);

                if (props::resize) {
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
                } else {
                    origin = Eigen::Vector2f::Zero();
                    resolution = dims;
                }
            }

            trajectory->Sample(exposure, matrices);
        }

        {
            static constexpr PIXEL_RGBA clear{0, 0, 0, 0};

            if (props::tint::source == 1) {
                const std::wstring_view path{props::tint::image::file};
                if (!path.empty()) {
                    if (!ctx->edit->is_support_media_file(props::tint::image::file, false)) {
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
            } else if (props::tint::source == 2) {
                int map_layer = static_cast<int>(props::tint::layer::index);
                if (props::layer_reference == 1) {
                    map_layer += ctx->object->effect_layer + 1;
                }
                --map_layer;

                if (map_layer < 0 || map_layer == ctx->object->layer) {
                    ctx->create_image_resource(L"resource:map", &clear, 1, 1);
                } else if (ctx->get_image_object(map_layer, 0.0) == nullptr) {
                    aul::logger::Warn(L"no object on the tint layer; skipping tint");
                    ctx->create_image_resource(L"resource:map", &clear, 1, 1);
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

        int map_w = 0;
        int map_h = 0;
        if (!ctx->get_image_resource_size(L"resource:map", &map_w, &map_h) || map_w <= 0 || map_h <= 0) {
            aul::logger::Error(L"invalid tint map dimensions");
            return false;
        }

        if (!ctx->copy_image_resource(L"resource:image", nullptr)) {
            aul::logger::Error(L"failed to copy image 'object' to 'resource:image'");
            return false;
        }

        const renderer::Target target{
            .image = ctx->get_image_resource_texture2d(L"resource:image"),
            .map = ctx->get_image_resource_texture2d(L"resource:map"),
            .trajectory = matrices,
        };
        if (target.image == nullptr || target.map == nullptr) {
            aul::logger::Error(L"failed to get 'ID3D11Texture2D' pointers");
            return true;
        }

        const auto param = [&] {
            const float mix = std::clamp(static_cast<float>(props::compositing::mix) * 0.01f, 0.0f, 1.0f) * 2.0f;
            const float falloff = std::clamp(static_cast<float>(props::shutter::falloff::amount) * 0.01f, 0.0f, 1.0f);
            const float edge = std::max(falloff, motion::kEpsilon);

            return renderer::Parameter{
                .origin =
                    {
                        origin.x(),
                        origin.y(),
                    },
                .texel =
                    {
                        1.0f / dims.x(),
                        1.0f / dims.y(),
                    },
                .mix =
                    {
                        std::min(2.0f - mix, 1.0f),
                        std::min(mix, 1.0f),
                    },
                .falloff =
                    {
                        props::shutter::falloff::edge == 0 ? motion::kEpsilon : edge,
                        props::shutter::falloff::edge == 1 ? motion::kEpsilon : edge,
                    },
                .samples = samples,
                .map_inset = 0.5f / static_cast<float>(map_w),
                .alpha_mode = static_cast<float>(props::compositing::alpha_mode),
                .seed = static_cast<float>(resolution.x() * resolution.y()),
            };
        }();

        const auto restore = [&] noexcept {
            ctx->set_image_data(nullptr, static_cast<int>(dims.x()), static_cast<int>(dims.y()));
            if (!ctx->copy_image_resource(nullptr, L"resource:image")) {
                aul::logger::Error(L"failed to restore the original image");
                return false;
            }

            return true;
        };

        ctx->set_image_data(nullptr, static_cast<int>(resolution.x()), static_cast<int>(resolution.y()));
        auto* const dst = ctx->get_image_texture2d();
        if (dst == nullptr) {
            aul::logger::Error(L"failed to get the output texture");
            return restore();
        }

        try {
            thread_local bool is_device_lost = false;
            const auto ec = renderer::Render(
                dst, [&target, &param](const renderer::Context& context) { return context.Draw(target, param); });
            if (ec != std::error_code{}) {
                using error::direct3d::Error;

                const bool lost = ec == Error::kDeviceRemoved || ec == Error::kDeviceReset || ec == Error::kDeviceHung;
                if (!lost || !is_device_lost) {
                    aul::logger::Error(ec);
                }

                is_device_lost = lost;
                return restore();
            }

            is_device_lost = false;
        } catch (...) {
            aul::logger::Error(make_error_code(error::generic::Error::kUnexpectedException));
            return restore();
        }

        if (props::resize) {
            Eigen::Map<Eigen::Vector2f>(&ctx->param->cx) -= origin + (resolution - dims) * 0.5f;
        }
    }

    if (props::diagnostics) {
        try {
            const auto usage = instance.usage();
            aul::logger::Info(std::format(
                L"\n"
                L"Effect ID       : {}\n"
                L"Index           : {}\n"
                L"Required Samples: {}\n"
                L"Samples         : {}\n"
                L"Cache metadata  : {} Bytes\n"
                L"Mapped file     : {} Bytes\n",
                ctx->object->effect_id, ctx->object->index, required_samples, samples, usage.metadata, usage.mapped));
        } catch (...) {
            aul::logger::Warn(L"failed to format blur diagnostics");
        }
    }

    return true;
} catch (const std::bad_alloc&) {
    aul::logger::Error(std::make_error_code(std::errc::not_enough_memory));
    return false;
} catch (const std::length_error&) {
    aul::logger::Error(std::make_error_code(std::errc::value_too_large));
    return false;
} catch (...) {
    aul::logger::Error(make_error_code(error::generic::Error::kUnexpectedException));
    return false;
}

void* Init(int64_t /*id*/) noexcept try { return new cache::Instance{}; } catch (const std::bad_alloc&) {
    aul::logger::Error(std::make_error_code(std::errc::not_enough_memory));
    return nullptr;
} catch (...) {
    aul::logger::Error(make_error_code(error::generic::Error::kUnexpectedException));
    return nullptr;
}

void Deinit(int64_t /*id*/, void* const userdata) { delete static_cast<cache::Instance*>(userdata); }

constinit FILTER_PLUGIN_TABLE desc{
    .flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_USERDATA,
    .name = L"ObjectMotionBlur_LK",
    .label = L"ぼかし",
    .information = L"ObjectMotionBlur_LK v" PROJECT_VERSION L" by Korarei",
    .items = props::layout,
    .func_proc_video = Apply,
    .func_proc_audio = nullptr,
    .func_create = Init,
    .func_destroy = Deinit,
};
}  // namespace

void Register(HOST_APP_TABLE* const host) {
    host->register_filter_plugin(&desc);
    host->register_clear_cache_handler([](EDIT_SECTION* /*edit*/) { renderer::Reset(); });
}

void Unregister() { renderer::Reset(); }
}  // namespace blur::object
