module;

#include <cassert>

module blur.object;

import std;

import blur.aviutl;
import blur.eigen;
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
            case Error::kNonFiniteValue:
                return "non-finite value";
            case Error::kGetTransformFailed:
                return "failed to get object transform";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};

constexpr float kEpsilon = Eigen::NumTraits<float>::dummy_precision();

[[nodiscard]] frame::Camera ComputeCamera(const FILTER_PROC_VIDEO* const ctx) noexcept {
    switch (ctx->get_camera_mode()) {
        case CAMERA_MODE::OFF:
            return {.view = frame::Camera::View::kNone};
        case CAMERA_MODE::EDIT_VIEW:
            return {.view = frame::Camera::View::kUser};
        case CAMERA_MODE::ON:
            break;
    }

    Eigen::Vector2f proj_x_axis;
    Eigen::Vector2f proj_origin;
    float tilt = 0.0f;
    float scale = 0.0f;

    {
        CAMERA_PARAM param{};
        if (!ctx->get_camera_param(&param, sizeof(param)) || !(param.distance > 0.0f) ||
            !std::isfinite(param.distance) || !std::isfinite(param.angle)) {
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
        if (!(depth > kEpsilon)) {
            return {.view = frame::Camera::View::kNone};
        }

        Eigen::Vector3f right = forward.cross(Eigen::Vector3f{param.up.x, param.up.y, param.up.z});
        if (!normalize(right)) {
            return {.view = frame::Camera::View::kNone};
        }

        const Eigen::Vector3f down = forward.cross(right);

        proj_x_axis = {right.x(), down.x()};
        proj_origin = {-right.dot(pos), -down.dot(pos)};
        tilt = param.angle / 360.0f;
        scale = param.distance / depth;
    }

    if (tilt != 0.0f) {
        const Eigen::Matrix2f roll = math::SinCos(tilt).ToMatrix();
        proj_x_axis = roll * proj_x_axis;
        proj_origin = roll * proj_origin;
    }

    proj_origin *= scale;
    if (!(scale > 0.0f) || !std::isfinite(scale) || !proj_origin.allFinite() || !proj_x_axis.allFinite()) {
        return {.view = frame::Camera::View::kNone};
    }

    return {
        .xform =
            {
                .pos = proj_origin,
                .scale = Eigen::Vector2f::Constant(scale),
                .rot = proj_x_axis.squaredNorm() > (kEpsilon * kEpsilon) ? math::Atan2(proj_x_axis) : tilt,
            },
        .view = frame::Camera::View::kCamera,
    };
}
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }

frame::Snapshot Sampler::Capture(const FILTER_PROC_VIDEO* const ctx) noexcept {
    if (!std::isfinite(ctx->object->time)) {
        return {};
    }

    const auto& param = *ctx->param;
    const double last_time =
        std::max(0.0, ctx->object->time_total - (static_cast<double>(ctx->scene->scale) / ctx->scene->rate));

    return frame::Snapshot(std::clamp(ctx->object->time, 0.0, last_time),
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

frame::Transform Sampler::ReadEmpty(const EFFECT_HANDLE& fx, const double frame, const EDIT_SECTION& edit) noexcept {
    frame::Transform result{};

    if (double v = 0.0; edit.get_effect_track_value(fx, L"X", frame, &v)) {
        assert(std::abs(v) <= std::numeric_limits<float>::max());
        result.pos.x() = -static_cast<float>(v);
    } else {
        aviutl::logger::Warn(L"failed to get 'X' from 'グループ制御'; assuming 0");
    }

    if (double v = 0.0; edit.get_effect_track_value(fx, L"Y", frame, &v)) {
        assert(std::abs(v) <= std::numeric_limits<float>::max());
        result.pos.y() = -static_cast<float>(v);
    } else {
        aviutl::logger::Warn(L"failed to get 'Y' from 'グループ制御'; assuming 0");
    }

    if (double v = 0.0; edit.get_effect_track_value(fx, L"拡大率", frame, &v)) {
        assert(std::abs(v) <= std::numeric_limits<float>::max());

        if (v < 0.0) {
            aviutl::logger::Warn(L"negative scale is unsupported; clamping");
        }

        result.scale = Eigen::Vector2f::Constant(1.0f / std::max(static_cast<float>(v) * 0.01f, kEpsilon));
    } else {
        aviutl::logger::Warn(L"failed to get '拡大率' from 'グループ制御'; assuming 100");
    }

    if (double v = 0.0; edit.get_effect_track_value(fx, L"Z軸回転", frame, &v)) {
        assert(std::abs(v) <= std::numeric_limits<float>::max());
        result.rot = -static_cast<float>(v) / 360.0f;
    } else {
        aviutl::logger::Warn(L"failed to get 'Z軸回転' from 'グループ制御'; assuming 0");
    }

    return result;
}
}  // namespace blur::object::sync
