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

import :frame;
import :sync;

namespace blur::object::sync {
namespace {
class ErrorCategory final : public std::error_category {
  public:
    [[nodiscard]] const char* name() const noexcept override { return "blur.object.sync"; }

    [[nodiscard]] std::string message(const int condition) const override {
        switch (static_cast<Error>(condition)) {
            case Error::kGetOutputImageParamFailed:
                return "failed to get object transform";
            case Error::kNonFiniteValue:
                return "non-finite value";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};

[[nodiscard]] frame::Camera ComputeCamera(const FILTER_PROC_VIDEO* const ctx) noexcept {
    switch (ctx->get_camera_mode()) {
        case CAMERA_MODE::OFF:
            return {.view = frame::Camera::View::kNone};
        case CAMERA_MODE::EDIT_VIEW:
            return {.view = frame::Camera::View::kUser};
        case CAMERA_MODE::ON:
            break;
    }

    CAMERA_PARAM param{};
    if (!ctx->get_camera_param(&param, sizeof(param)) || param.distance <= 0.0f) {
        return {.view = frame::Camera::View::kNone};
    }

    const auto normalize = [](Eigen::Vector3f& v) noexcept {
        const float len = v.norm();

        if (!std::isfinite(len) || len <= kEpsilon) {
            return false;
        }

        v *= 1.0f / len;

        return true;
    };

    const Eigen::Vector3f pos{param.pos.x, param.pos.y, param.pos.z};

    Eigen::Vector3f forward = Eigen::Vector3f{param.target.x, param.target.y, param.target.z} - pos;
    if (!normalize(forward)) {
        return {.view = frame::Camera::View::kNone};
    }

    const float depth = -forward.dot(pos);
    if (!std::isfinite(depth) || depth <= kEpsilon) {
        return {.view = frame::Camera::View::kNone};
    }

    Eigen::Vector3f right = forward.cross(Eigen::Vector3f{param.up.x, param.up.y, param.up.z});
    if (!normalize(right)) {
        return {.view = frame::Camera::View::kNone};
    }

    const Eigen::Vector3f down = forward.cross(right);
    Eigen::Vector2f proj_x_axis{right.x(), down.x()};
    Eigen::Vector2f proj_origin{-right.dot(pos), -down.dot(pos)};
    const float tilt = param.angle / 360.0f;
    if (tilt != 0.0f) {
        const Eigen::Matrix2f roll = blur::math::SinCos(tilt).ToMatrix();
        proj_x_axis = roll * proj_x_axis;
        proj_origin = roll * proj_origin;
    }

    const float scale = param.distance / depth;
    proj_origin *= scale;
    if (!std::isfinite(scale) || scale <= 0.0f || !proj_origin.allFinite()) {
        return {.view = frame::Camera::View::kNone};
    }

    return {
        .xform =
            {
                .pos = proj_origin,
                .scale = Eigen::Vector2f::Constant(scale),
                .rot = proj_x_axis.squaredNorm() > (kEpsilon * kEpsilon) ? blur::math::Atan2(proj_x_axis) : tilt,
            },
        .view = frame::Camera::View::kCamera,
    };
}
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }

frame::Snapshot Sampler::Capture(const FILTER_PROC_VIDEO* const ctx) noexcept {
    const auto& param = *ctx->param;
    return frame::Snapshot(std::clamp(ctx->object->time, 0.0, ctx->object->time_total),
                           {
                               .pivot = Eigen::Vector2f(param.cx, param.cy),
                               .xform =
                                   {
                                       .pos = Eigen::Vector2f(param.x, param.y),
                                       .scale = Eigen::Vector2f(param.sx, param.sy),
                                       .rot = param.rz / 360.0f,
                                   },
                           },
                           ComputeCamera(ctx));
}
}  // namespace blur::object::sync
