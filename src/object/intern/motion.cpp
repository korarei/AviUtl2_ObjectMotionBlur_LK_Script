module;

#include <Eigen/Geometry>

module blur.object;

import std.compat;

import blur.math;

import :motion;

namespace blur::object::motion {
namespace {
[[nodiscard]] Eigen::Vector4f Evaluate(const Chain::Link& link, const float t) {
    auto vals = link.pos_scale.Evaluate(t);
    vals.tail<2>() = vals.tail<2>().cwiseMax(link.pos_scale.c0.tail<2>().cwiseMin(kEpsilon));
    return vals;
}

[[nodiscard]] Eigen::Matrix2f SamplingLinear(const Eigen::Vector4f& vals, const float rot) {
    return vals.tail<2>().asDiagonal() * blur::math::SinCos(rot).ToMatrix();
}

[[nodiscard]] Eigen::AffineCompact2f SamplingTransform(const Eigen::Vector4f& vals, const float rot) {
    Eigen::AffineCompact2f node;
    node.linear() = SamplingLinear(vals, rot);
    node.translation() = node.linear() * vals.head<2>();
    return node;
}

Sweep MeasureTranslation(const Quadratic<Eigen::Vector2f>& offset, const Eigen::Vector2f& dims, const float st,
                         const float duration, const int samples) {
    const int count = offset.c2.isZero(0.0f) ? 1 : samples;
    const float step = duration / static_cast<float>(count);
    auto prev = offset.Delta(st);
    Eigen::AlignedBox2f offsets(-prev, -prev);
    float length = 0.0f;
    for (int i = 1; i <= count; ++i) {
        const auto curr = offset.Delta(st + (step * static_cast<float>(i)));
        offsets.extend(-curr);
        length += (curr - prev).norm();
        prev = curr;
    }

    Eigen::AlignedBox2f box(Eigen::Vector2f::Zero(), dims);
    box.extend(offsets.min());
    box.extend(dims + offsets.max());
    return {.bounds = box, .max_path_length = std::isfinite(length) ? length : std::numeric_limits<float>::max()};
}

void SampleTranslation(const Chain& chain, const float st, const float step, const std::span<Float2x3> output) {
    const auto linear = chain.base.linear();
    const auto origin = chain.base.translation();
    for (size_t i = 0uz; i < output.size(); ++i) {
        const Eigen::Vector2f pos = origin + chain.offset.Delta(st + (static_cast<float>(i) * step));
        output[i] = {
            {
                {linear(0, 0), linear(0, 1), pos.x()},
                {linear(1, 0), linear(1, 1), pos.y()},
            },
        };
    }
}

}  // namespace

void Chain::Collapse() noexcept {
    if (links.empty()) {
        return;
    }

    const auto& first = links.front();
    base = SamplingTransform(first.pos_scale.c0, first.rot.c0);
    Eigen::Vector2f c1 = base.linear() * first.pos_scale.c1.head<2>();
    Eigen::Vector2f c2 = base.linear() * first.pos_scale.c2.head<2>();
    for (const auto& link : std::span{links}.subspan<1uz>()) {
        const auto& vals = link.pos_scale;
        const auto linear = SamplingLinear(vals.c0, link.rot.c0);
        base.pretranslate(vals.c0.head<2>());
        base = linear * base;
        c1 = linear * (c1 + vals.c1.head<2>());
        c2 = linear * (c2 + vals.c2.head<2>());
    }
    base.pretranslate(offset.c0);
    offset.c1 += c1;
    offset.c2 += c2;
    links.clear();
}

Sweep MeasureSweep(const Trajectory& trajectory, const int samples) {
    const auto& chain = trajectory.chain;
    if (chain.links.empty()) {
        return MeasureTranslation(chain.offset, trajectory.dims, trajectory.st, trajectory.duration, samples);
    }

    Eigen::AlignedBox2f box(Eigen::Vector2f::Zero(), trajectory.dims);
    const float step = trajectory.duration / static_cast<float>(samples);
    const auto base = trajectory.pose.inverse();
    const auto corners = [&](const float t) {
        auto node = base;
        for (const auto& link : chain.links) {
            const auto vals = Evaluate(link, t);
            AppendTransform(node, vals.head<2>(), vals.tail<2>(), link.rot.Evaluate(t));
        }
        node.translate(-chain.offset.Evaluate(t));

        const Eigen::Vector2f x = node.linear().col(0) * trajectory.dims.x();
        const Eigen::Vector2f y = node.linear().col(1) * trajectory.dims.y();
        const Eigen::Vector2f origin = node.translation();
        return std::array<Eigen::Vector2f, 4uz>{origin, origin + x, origin + y, origin + x + y};
    };

    auto prev = corners(trajectory.st);
    for (const auto& point : prev) {
        box.extend(point);
    }

    std::array<float, 4uz> lengths{};
    for (int i = 1; i <= samples; ++i) {
        const auto curr = corners(trajectory.st + (step * static_cast<float>(i)));
        for (size_t j = 0uz; j < curr.size(); ++j) {
            box.extend(curr[j]);
            lengths[j] += (curr[j] - prev[j]).norm();
        }
        prev = curr;
    }

    const float len = std::ranges::max(lengths);
    return {
        .bounds = box,
        .max_path_length = std::isfinite(len) ? len : std::numeric_limits<float>::max(),
    };
}

void SampleTransforms(const Trajectory& trajectory, const std::span<Float2x3> output) {
    if (output.empty()) {
        return;
    }

    const float step = trajectory.duration / static_cast<float>(output.size());
    const float st = trajectory.st + (0.5f * step);
    const auto& chain = trajectory.chain;
    if (chain.links.empty()) {
        SampleTranslation(chain, st, step, output);
        return;
    }

    const auto& first = chain.links.front();
    const auto rest = std::span{chain.links}.subspan<1uz>();
    for (size_t i = 0uz; i < output.size(); ++i) {
        const float t = st + (static_cast<float>(i) * step);
        auto node = SamplingTransform(Evaluate(first, t), first.rot.Evaluate(t));
        for (const auto& link : rest) {
            const auto vals = Evaluate(link, t);
            node.pretranslate(vals.head<2>());
            node = SamplingLinear(vals, link.rot.Evaluate(t)) * node;
        }
        node.pretranslate(chain.offset.Evaluate(t));

        output[i] = {
            {
                {node(0, 0), node(0, 1), node(0, 2)},
                {node(1, 0), node(1, 1), node(1, 2)},
            },
        };
    }
}
}  // namespace blur::object::motion
