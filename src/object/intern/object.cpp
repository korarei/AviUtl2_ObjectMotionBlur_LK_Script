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
import :types;

namespace blur::object {
namespace {
constexpr float kSmoothness = 0.5f;

struct Sampling {
    int required;
    int actual;
};

struct Rect {
    Eigen::Vector2f origin;
    Eigen::Vector2f extent;
};

[[nodiscard]] std::optional<Rect> ComputeRect(const Eigen::AlignedBox2f& bounds, const Eigen::Vector2f& dims,
                                              const bool should_resize) noexcept {
    if (!should_resize) {
        return Rect{
            .origin = Eigen::Vector2f::Zero(),
            .extent = dims,
        };
    }

    const Eigen::Vector2f extent = bounds.sizes().array().ceil().matrix();
    if (!extent.allFinite() || !bounds.min().allFinite()) {
        aviutl::logger::Error(L"non-finite output bounds");
        return std::nullopt;
    }

    if ((extent.array() > renderer::kMaxExtent<float>).any()) {
        aviutl::logger::Warn(L"output extent exceeds maximum; clamping");

        const Eigen::Vector2f clamped = extent.cwiseMin(renderer::kMaxExtent<float>);
        return Rect{
            .origin = bounds.min() + ((extent - clamped) * 0.5f),
            .extent = clamped,
        };
    }

    return Rect{
        .origin = bounds.min(),
        .extent = extent,
    };
}

bool Apply(FILTER_PROC_VIDEO* const ctx) noexcept {
    const bool has_image = ctx->object->width > 0 && ctx->object->height > 0;
    if (ctx->userdata == nullptr) {
        return has_image;
    }

    auto& instance = *static_cast<cache::Instance*>(ctx->userdata);
    const int sample_limit = [] noexcept {
        if (aviutl::context::GetState() == aviutl::context::State::kRendering) {
            return static_cast<int>(props::sampling::render::sample_limit);
        }

        const int vp = static_cast<int>(props::sampling::viewport::sample_limit);
        return vp > 0 ? vp : static_cast<int>(props::sampling::render::sample_limit);
    }();
    const bool should_blur = has_image && sample_limit >= 2 && props::shutter::angle >= motion::kEpsilon;

    const auto stencil = instance.Update(ctx);
    if (!stencil.has_value()) {
        const auto ec = stencil.error();
        if (ec == make_error_code(cache::Error::kObjectIdConflict)) {
            aviutl::logger::Error(ec);
        } else if (ec == make_error_code(cache::Error::kSnapshotUnavailable)) {
            if (should_blur) {
                aviutl::logger::Warn(L"snapshot unavailable for the current frame; skipping blur");
            }
        } else if (ec != make_error_code(cache::Error::kTooFewFrames) &&
                   ec != make_error_code(cache::Error::kUnknownObjectCount)) {
            aviutl::logger::Warn(ec);
        }

        return has_image;
    }

    if (!should_blur || stencil->size() < 2) {
        return has_image;
    }

    const Eigen::Vector2f dims = Eigen::Vector2i(ctx->object->width, ctx->object->height).cast<float>();
    const auto traj = stencil->Dispatch<motion::Trajectory>(
        [ctx, &dims]<size_t Curr>(auto frames) noexcept -> std::expected<motion::Trajectory, std::error_code> {
            const auto sample = sync::Sampler::Pull(frames, Curr, ctx);
            if (!sample.has_value()) {
                return std::unexpected(sample.error());
            }

            return motion::Trajectory::Build<Curr>(*sample, dims, kSmoothness);
        });
    if (!traj.has_value()) {
        aviutl::logger::Error(traj.error());
        return false;
    }

    const motion::Exposure exposure{
        .st = static_cast<float>(props::shutter::phase) / 360.0f,
        .span = static_cast<float>(props::shutter::angle) / 360.0f,
    };

    const auto sweep = traj->Measure(exposure, std::max(sample_limit / 8, 2));
    const Sampling sampling = [&] noexcept {
        const int required =
            static_cast<int>(std::clamp(std::ceil(sweep.max_path_len) + 1.0f, 2.0f, kMaxSamples<float>));
        return Sampling{
            .required = required,
            .actual = std::clamp(sample_limit, 2, required),
        };
    }();
    const auto rect = ComputeRect(sweep.bounds, dims, props::resize);
    if (!rect.has_value()) {
        return false;
    }

    try {
        static constexpr PIXEL_RGBA clear{0, 0, 0, 0};

        if (props::tint::source == 1) {
            const std::wstring_view path{props::tint::image::file};
            if (!path.empty()) {
                if (!ctx->edit->is_support_media_file(props::tint::image::file, false)) {
                    aviutl::logger::Error(std::format(L"unsupported image file format: '{}'", path));
                    return false;
                }

                const auto src = std::format(L"image:{}", path);
                if (!ctx->copy_image_resource(L"resource:map", src.c_str())) {
                    aviutl::logger::Error(std::format(L"failed to copy image '{}' to 'resource:map'", src));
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
                aviutl::logger::Warn(L"no object on the tint layer; skipping tint");
                ctx->create_image_resource(L"resource:map", &clear, 1, 1);
            } else {
                const auto src = std::format(L"layer:{}+", map_layer);
                if (!ctx->copy_image_resource(L"resource:map", src.c_str())) {
                    aviutl::logger::Error(std::format(L"failed to copy image '{}' to 'resource:map'", src));
                    return false;
                }
            }
        } else {
            ctx->create_image_resource(L"resource:map", &clear, 1, 1);
        }
    } catch (const std::bad_alloc&) {
        aviutl::logger::Error(std::make_error_code(std::errc::not_enough_memory));
        return false;
    } catch (const std::length_error&) {
        aviutl::logger::Error(std::make_error_code(std::errc::value_too_large));
        return false;
    } catch (...) {
        aviutl::logger::Error(make_error_code(error::generic::Error::kUnexpectedException));
        return false;
    }

    int map_w = 0;
    int map_h = 0;
    if (!ctx->get_image_resource_size(L"resource:map", &map_w, &map_h) || map_w <= 0 || map_h <= 0) {
        aviutl::logger::Error(L"invalid tint map dimensions");
        return false;
    }

    if (!ctx->copy_image_resource(L"resource:image", nullptr)) {
        aviutl::logger::Error(L"failed to copy image 'object' to 'resource:image'");
        return false;
    }

    const renderer::Input input{
        .img = ctx->get_image_resource_texture2d(L"resource:image"),
        .map = ctx->get_image_resource_texture2d(L"resource:map"),
    };
    if (input.img == nullptr || input.map == nullptr) {
        aviutl::logger::Error(L"failed to get 'ID3D11Texture2D' pointers");
        return true;
    }

    const auto param = [&] {
        const float mix = std::clamp(static_cast<float>(props::compositing::mix) * 0.01f, 0.0f, 1.0f) * 2.0f;
        const float falloff = std::clamp(static_cast<float>(props::shutter::falloff::amount) * 0.01f, 0.0f, 1.0f);
        const float edge = std::max(falloff, motion::kEpsilon);

        return renderer::Param{
            .origin =
                {
                    rect->origin.x(),
                    rect->origin.y(),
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
            .samples = sampling.actual,
            .map_inset = 0.5f / static_cast<float>(map_w),
            .alpha_mode = static_cast<float>(props::compositing::alpha_mode),
            .seed = static_cast<float>(rect->extent.x() * rect->extent.y()),
        };
    }();

    const auto restore = [&] noexcept {
        ctx->set_image_data(nullptr, static_cast<int>(dims.x()), static_cast<int>(dims.y()));
        if (!ctx->copy_image_resource(nullptr, L"resource:image")) {
            aviutl::logger::Error(L"failed to restore the original image");
            return false;
        }

        return true;
    };

    try {
        ctx->set_image_data(nullptr, static_cast<int>(rect->extent.x()), static_cast<int>(rect->extent.y()));
        const renderer::Target target{
            .tex = ctx->get_image_texture2d(),
            .w = rect->extent.x(),
            .h = rect->extent.y(),
        };
        if (target.tex == nullptr) {
            aviutl::logger::Error(L"failed to get the output texture");
            return restore();
        }

        static std::error_code prev_loss;
        const auto ec = renderer::Render(
            target, input, param,
            [&traj, exposure](std::span<Float2x3> output) noexcept { traj->Sample(exposure, output); });
        if (ec != std::error_code{}) {
            using error::direct3d::Error;

            const bool is_lost = ec == Error::kDeviceRemoved || ec == Error::kDeviceReset ||
                                 ec == Error::kDeviceHung || ec == Error::kDriverError;
            if (ec != prev_loss) {
                aviutl::logger::Error(ec);
            }

            prev_loss = is_lost ? ec : std::error_code{};
            return restore();
        }

        prev_loss.clear();
    } catch (...) {
        aviutl::logger::Error(make_error_code(error::generic::Error::kUnexpectedException));
        return restore();
    }

    if (props::resize) {
        Eigen::Map<Eigen::Vector2f>(&ctx->param->cx) -= rect->origin + (rect->extent - dims) * 0.5f;
    }

    if (props::diagnostics) {
        try {
            const auto usage = instance.usage();
            aviutl::logger::Info(std::format(
                L"\n"
                L"Effect ID       : {}\n"
                L"Index           : {}\n"
                L"Required Samples: {}\n"
                L"Samples         : {}\n"
                L"Cache metadata  : {} Bytes\n"
                L"Mapped file     : {} Bytes\n",
                ctx->object->effect_id, ctx->object->index, sampling.required, sampling.actual, usage.metadata,
                usage.mapped));
        } catch (...) {
            aviutl::logger::Warn(L"failed to format blur diagnostics");
        }
    }

    return true;
}

void* Init(int64_t /*id*/) noexcept try { return new cache::Instance{}; } catch (const std::bad_alloc&) {
    aviutl::logger::Error(std::make_error_code(std::errc::not_enough_memory));
    return nullptr;
} catch (...) {
    aviutl::logger::Error(make_error_code(error::generic::Error::kUnexpectedException));
    return nullptr;
}

void Deinit(int64_t /*id*/, void* const userdata) { delete static_cast<cache::Instance*>(userdata); }

FILTER_PLUGIN_TABLE desc{
    .flag = FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_USERDATA,
    .name = L"ObjectMotionBlur_LK",
    .label = L"ぼかし",
    .information = L"ObjectMotionBlur_LK v" PROJECT_VERSION L" by Korarei",
    .items = props::Layout(),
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
