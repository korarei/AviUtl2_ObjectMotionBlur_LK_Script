module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <Eigen/Geometry>

#include <filter2.h>
#include <plugin2.h>

module blur.object;

import std;

import blur.math;

import :sync;

namespace blur::object::sync {
namespace {
class ErrorCategory final : public std::error_category {
  public:
    [[nodiscard]] const char* name() const noexcept override { return "blur.object.sync"; }

    [[nodiscard]] std::string message(const int condition) const override {
        // NOLINTNEXTLINE(readability-trivial-switch)
        switch (static_cast<Error>(condition)) {
            case Error::kGetOutputImageParamFailed:
                return "failed to get object transform";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};

[[nodiscard]] Camera ComputeCamera(const FILTER_PROC_VIDEO* const ctx, const double time) noexcept {
    switch (ctx->get_camera_mode()) {
        case CAMERA_MODE::OFF:
            return {.view = Camera::View::kNone};
        case CAMERA_MODE::EDIT_VIEW:
            return {.view = Camera::View::kUser};
        case CAMERA_MODE::ON:
            break;
    }

    auto* const obj = ctx->get_camera_control_object();
    auto* const fx = obj != nullptr ? ctx->edit->get_effect_handle(obj, 0) : nullptr;
    if (fx == nullptr || ctx->scene->height <= 0) {
        return {.view = Camera::View::kNone};
    }

    const double frame = static_cast<double>(ctx->object->frame_s) +
                         (time * (static_cast<double>(ctx->scene->rate) / ctx->scene->scale));

    const auto read = [&](const wchar_t* const name, const float fallback = 0.0f) noexcept -> float {
        double val = 0.0;
        if (ctx->edit->get_effect_track_value(fx, name, frame, &val)) {
            return NumericCast<float>(val);
        }

        try {
            blur::aviutl::logger::Warn(
                std::format(L"failed to get '{}' from 'カメラ制御'; assuming {}", name, fallback));
        } catch (...) {
            blur::aviutl::logger::Warn(L"failed to get camera track; using fallback");
        }

        return fallback;
    };

    const Eigen::Vector3f pos{read(L"X"), read(L"Y"), read(L"Z", -1024.0f)};
    const float tilt = read(L"傾き") / 360.0f;
    const float fov = read(L"視野角");
    if (fov < -kEpsilon || fov >= 180.0f - kEpsilon) {
        return {.view = Camera::View::kNone};
    }

    Eigen::Vector3f forward = Eigen::Vector3f{read(L"目標X"), read(L"目標Y"), read(L"目標Z")} - pos;
    if (const float len = forward.norm(); std::isfinite(len) && len > kEpsilon) {
        forward /= len;
    } else {
        return {.view = Camera::View::kNone};
    }

    const float depth = forward.dot(-pos);
    if (depth <= kEpsilon) {
        return {.view = Camera::View::kNone};
    }

    Eigen::Vector3f right = Eigen::Vector3f::UnitY().cross(forward);
    if (const float len = right.norm(); len > kEpsilon) {
        right /= len;
    } else {
        right = Eigen::Vector3f::UnitX();
    }

    const Eigen::Vector3f down = forward.cross(right);
    const Eigen::Matrix2f roll = blur::math::SinCos(tilt).ToMatrix();
    const Eigen::Vector2f proj_x = roll * Eigen::Vector2f(right.x(), down.x());
    const float scale = (fov > kEpsilon ? (static_cast<float>(ctx->scene->height) * 0.5f) /
                                              std::tan(fov * (std::numbers::pi_v<float> / 360.0f))
                                        : 1024.0f) /
                        depth;

    return {
        .xform =
            {
                .pos = (roll * Eigen::Vector2f(right.dot(-pos), down.dot(-pos))) * scale,
                .scale = Eigen::Vector2f::Constant(scale),
                .rot = proj_x.squaredNorm() > (kEpsilon * kEpsilon) ? blur::math::Atan2(proj_x) : tilt,
            },
        .view = Camera::View::kCamera,
    };
}
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }

Snapshot Capture(const FILTER_PROC_VIDEO* const ctx) noexcept {
    const double time = std::clamp(ctx->object->time, 0.0, ctx->object->time_total);

    return {
        .time = time,
        .offset =
            {
                .pivot = Eigen::Vector2f(ctx->param->cx, ctx->param->cy),
                .xform =
                    {
                        .pos = Eigen::Vector2f(ctx->param->x, ctx->param->y),
                        .scale = Eigen::Vector2f(ctx->param->sx, ctx->param->sy),
                        .rot = ctx->param->rz / 360.0f,
                    },
            },
        .camera = ComputeCamera(ctx, time),
    };
}
}  // namespace blur::object::sync
