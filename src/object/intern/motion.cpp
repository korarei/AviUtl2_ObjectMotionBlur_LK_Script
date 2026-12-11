module;

#include <cstddef>  // IWYU pragma: keep

#include <Eigen/Geometry>

module blur.object;

import std;

import blur.math;

import :motion;
import :renderer;

namespace blur::object::motion {
namespace {
[[nodiscard]] std::vector<Segment<blur::math::So2>> BuildRotations(const Object& object, const float step) {
    const auto& rig = object.rig;

    std::vector<Segment<blur::math::So2>> rotations(rig.links.size());

    for (size_t i = 0uz; i < rig.links.size(); ++i) {
        const auto& rotation = rig.links[i].rotation;

        const float extent = rotation.extent * step;
        rotations[i] = {
            .origin = blur::math::SinCos(rotation.origin + (extent * 0.5f)),
            .extent = blur::math::SinCos(extent),
        };
    }

    return rotations;
}
}  // namespace

Object BuildObject(const Trace<2uz>& trace, const Eigen::Vector2f& dimensions, const float angle,
                   const float phase_deg) {
    const float amount = std::max(angle / 360.0f, 0.0f);
    const float phase = phase_deg / angle;

    Object object;
    object.dimensions = dimensions;

    const Eigen::Vector2f center = object.dimensions * 0.5f;
    const Eigen::Vector2f pivot_st = trace.pivots[1] + center;
    Eigen::Vector2f pivot_ed = trace.pivots[0] + center;

    const size_t depth = trace.transforms.size();
    auto& rig = object.rig;
    rig.links.resize(depth);

    pivot_ed = Lerp(pivot_st, pivot_ed, amount);
    rig.pivot = {
        .origin = pivot_st + (pivot_ed - pivot_st) * phase,
        .extent = pivot_ed - pivot_st,
    };

    for (size_t i = 0uz; i < depth; ++i) {
        const auto& st = trace.transforms[i, 1];
        auto ed = trace.transforms[i, 0];

        Eigen::Affine2f local = Eigen::Affine2f::Identity();
        local.translation() = st.position;
        local.linear() = blur::math::SinCos(st.rotation).ToMatrix() * st.scale.asDiagonal();
        object.transform = object.transform * local;

        const Eigen::Vector2f cmp_st = st.scale.cwiseInverse();
        const Eigen::Vector2f cmp_ed = Lerp(cmp_st, ed.scale.cwiseInverse(), amount);
        const Eigen::Vector2f cmp_shift = (cmp_ed - cmp_st) * phase;
        const Eigen::Vector2f cmp_origin = (cmp_st + cmp_shift).cwiseMax(kEpsilon);

        ed.position = Lerp(st.position, ed.position, amount);
        ed.rotation = std::lerp(st.rotation, ed.rotation, amount);

        rig.links[i] = {
            .position =
                {
                    .origin = st.position + (ed.position - st.position) * phase,
                    .extent = ed.position - st.position,
                },
            .compensation =
                {
                    .origin = cmp_origin,
                    .extent = (cmp_ed + cmp_shift).cwiseMax(kEpsilon) - cmp_origin,
                },
            .rotation =
                {
                    .origin = st.rotation + ((ed.rotation - st.rotation) * phase),
                    .extent = ed.rotation - st.rotation,
                },
        };
    }

    object.transform = object.transform * Eigen::Translation2f(-pivot_st);

    return object;
}

Metrics ComputeMetrics(const Object& object, const int samples) {
    const auto& rig = object.rig;

    const float step = 1.0f / static_cast<float>(samples);
    const auto base_to_world = object.transform.inverse();
    auto rotations = BuildRotations(object, step);

    const std::array<Eigen::Vector2f, 4uz> corners = {
        {
            Eigen::Vector2f::Zero(),
            {object.dimensions.x(), 0.0f},
            {0.0f, object.dimensions.y()},
            object.dimensions,
        },
    };

    Eigen::AlignedBox2f box(Eigen::Vector2f::Zero(), object.dimensions);
    std::array<Eigen::Vector2f, 4uz> prev{};
    std::array<float, 4uz> paths{};
    float len = 0.0f;

    for (int i = 0; i <= samples; ++i) {
        const auto t = step * static_cast<float>(i);

        Eigen::Affine2f smp_to_base = base_to_world;

        for (size_t j = 0uz; j < rig.links.size(); ++j) {
            const auto& link = rig.links[j];
            auto& rot = rotations[j];

            const Eigen::Vector2f pos = link.position.origin + link.position.extent * t;
            const Eigen::Vector2f scale = (link.compensation.origin + link.compensation.extent * t).cwiseInverse();

            smp_to_base.translation() += smp_to_base.linear() * pos;
            smp_to_base.linear() *= rot.origin.ToMatrix() * scale.asDiagonal();

            rot.origin = rot.origin * rot.extent;
        }

        const Eigen::Vector2f pivot = rig.pivot.origin + rig.pivot.extent * t;

        const Eigen::Vector2f origin = smp_to_base * -pivot;
        const auto linear = smp_to_base.linear();

        std::array<Eigen::Vector2f, 4uz> curr{};
        for (size_t j = 0uz; j < corners.size(); ++j) {
            curr[j] = origin + linear * corners[j];
            box.extend(curr[j]);

            if (i > 0) {
                paths[j] += (curr[j] - prev[j]).norm();
                len = std::max(len, paths[j]);
            }
        }

        prev = curr;
    }

    return {
        .box = box,
        .length = std::isfinite(len) ? len : std::numeric_limits<float>::max(),
    };
}

void BakeTrajectory(const Object& object, const int samples, std::vector<renderer::Float2x3>& trajectory) {
    const auto& rig = object.rig;

    const float step = 1.0f / static_cast<float>(samples);
    auto rotations = BuildRotations(object, step);
    trajectory.resize(samples);

    for (int i = 0; i < samples; ++i) {
        const float t = (static_cast<float>(i) + 0.5f) * step;
        Eigen::Affine2f node = Eigen::Affine2f::Identity();

        for (size_t j = 0uz; j < rig.links.size(); ++j) {
            const auto& link = rig.links[j];
            auto& rot = rotations[j];

            const Eigen::Vector2f pos = link.position.origin + link.position.extent * t;
            const Eigen::Vector2f cmp = link.compensation.origin + link.compensation.extent * t;

            const Eigen::Matrix2f linear = cmp.asDiagonal() * rot.origin.ToMatrix().transpose();

            node.translation() = linear * (node.translation() - pos);
            node.linear() = linear * node.linear();

            rot.origin = rot.origin * rot.extent;
        }

        node.translation() += rig.pivot.origin + rig.pivot.extent * t;

        trajectory[i] = {
            {
                {node(0, 0), node(0, 1), node(0, 2)},
                {node(1, 0), node(1, 1), node(1, 2)},
            },
        };
    }
}
}  // namespace blur::object::motion
