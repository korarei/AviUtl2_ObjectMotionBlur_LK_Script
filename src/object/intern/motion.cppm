module;

#include <Eigen/Geometry>

module blur.object:motion;

import std.compat;

import blur.math;

import :frame;

namespace blur::object::motion {
using Float2x3 = std::array<std::array<float, 3uz>, 2uz>;
constexpr float kEpsilon = Eigen::NumTraits<float>::dummy_precision();

template <typename T>
concept CoefficientVector =
    std::same_as<T, Eigen::Matrix<float, 1, 1>> || std::same_as<T, Eigen::Vector2f> || std::same_as<T, Eigen::Vector4f>;

template <typename T>
concept Coefficient = std::same_as<T, float> || CoefficientVector<T>;

template <size_t Curr, size_t N>
concept ValidStencil = N >= 1uz && N <= 3uz && Curr < N;

template <typename Fn, typename T>
concept Projection = requires(const Fn& fn, const T& val) {
    { fn(val) } noexcept;
    requires CoefficientVector<std::remove_cvref_t<decltype(fn(val))>>;
};

template <Coefficient T>
struct Quadratic {
    T c0;
    T c1;
    T c2;

    [[nodiscard]] T Delta(const float t) const noexcept { return (c1 + (c2 * t)) * t; }
    [[nodiscard]] T Evaluate(const float t) const noexcept { return c0 + Delta(t); }
};

struct Settings {
    Eigen::Vector2f dims;
    float smoothness;
    float angle;
    float phase;
};

struct Sweep {
    Eigen::AlignedBox2f bounds;
    float max_path_length = 0.0f;
};

struct Chain {
    struct Link {
        Quadratic<Eigen::Vector4f> pos_scale;
        Quadratic<float> rot{};
    };

    Chain() noexcept = default;
    Chain(const Chain&) = delete;
    Chain& operator=(const Chain&) = delete;
    Chain(Chain&&) noexcept = default;
    Chain& operator=(Chain&&) noexcept = default;
    ~Chain() noexcept = default;

    void Collapse() noexcept;

    Eigen::AffineCompact2f base = Eigen::AffineCompact2f::Identity();
    Quadratic<Eigen::Vector2f> offset;
    std::vector<Link> links;
};

struct Trajectory {
    Eigen::AffineCompact2f pose = Eigen::AffineCompact2f::Identity();
    Eigen::Vector2f dims;
    Chain chain;
    float st = 0.0f;
    float duration = 0.0f;
};

[[nodiscard]] Sweep MeasureSweep(const Trajectory& trajectory, int samples);

void SampleTransforms(const Trajectory& trajectory, std::span<Float2x3> output);

void AppendTransform(Eigen::AffineCompact2f& xform, const Eigen::Vector2f& pos, const Eigen::Vector2f& scale,
                     const float rot) noexcept {
    xform.translate(-pos);
    xform.linear() *= blur::math::SinCos(-rot).ToMatrix() * scale.cwiseInverse().asDiagonal();
}

template <CoefficientVector T>
[[nodiscard]] T ClampDelta(const T& delta, const T& limit) noexcept {
    return delta.cwiseMax(limit.cwiseMin(0.0f)).cwiseMin(limit.cwiseMax(0.0f));
}

template <size_t Curr, typename Value, size_t N, Projection<Value> Fn>
    requires ValidStencil<Curr, N>
[[nodiscard]] auto Interpolate(const std::array<Value, N>& series, const Fn& get, const float bias) noexcept {
    using T = std::remove_cvref_t<decltype(get(series[Curr]))>;
    const T curr = get(series[Curr]);
    if constexpr (N == 1uz) {
        return Quadratic<T>{curr, T::Zero(), T::Zero()};
    } else if constexpr (N == 2uz) {
        return Quadratic<T>{curr, get(series[0]) - get(series[1]), T::Zero()};
    } else {
        T prev = get(series[1]) - get(series[0]);
        T delta = get(series[2]) - get(series[1]);
        const auto predict = [](const T& a, const T& b) noexcept -> T {
            return ClampDelta<T>(a + ((a - b) * 0.5f), a * 3.0f);
        };
        if constexpr (Curr == 0uz) {
            delta = predict(prev, delta);
            prev = predict(delta, prev);
        } else if constexpr (Curr == 1uz) {
            const T predicted = predict(prev, delta);
            delta = prev;
            prev = predicted;
        }

        const T acceleration = delta - prev;
        const float jump = acceleration.cwiseAbs().sum() / (prev.cwiseAbs().sum() + delta.cwiseAbs().sum() + 1e-6f);
        const float weight = std::clamp(bias - (jump * 4.0f), 0.0f, 1.0f);
        const T quad = ClampDelta<T>(acceleration * 0.5f, delta) * weight;

        return Quadratic<T>{curr, -delta - quad, quad};
    }
}

template <size_t Curr, size_t N>
    requires ValidStencil<Curr, N>
[[nodiscard]] std::expected<Trajectory, std::error_code> BuildTrajectory(const frame::Sample<N>& sample,
                                                                         const Settings& settings) noexcept {
    const float smoothness = settings.smoothness;
    const float bias = smoothness <= 0.0f ? 0.0f : smoothness >= 1.0f ? 5.0f : (smoothness * 4.0f) + 0.5f;

    Trajectory trajectory;
    trajectory.dims = settings.dims;
    trajectory.st = settings.phase / 360.0f;
    trajectory.duration = settings.angle / 360.0f;
    auto& chain = trajectory.chain;
    try {
        chain.links.resize(sample.size());
    } catch (const std::bad_alloc&) {
        return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
    } catch (const std::length_error&) {
        return std::unexpected(std::make_error_code(std::errc::value_too_large));
    }

    chain.offset = Interpolate<Curr>(sample.pivot(), std::identity{}, bias);
    chain.offset.c0 += trajectory.dims * 0.5f;

    float change = 0.0f;
    using Sample = frame::Sample<N>;
    size_t idx = 0uz;
    const auto fill = [&](const Sample::Series& series) noexcept {
        const auto pos = Interpolate<Curr>(series, [](const frame::Transform& x) noexcept { return x.pos; }, bias);
        const auto scale = Interpolate<Curr>(series, [](const frame::Transform& x) noexcept { return x.scale; }, bias);
        const auto rot = Interpolate<Curr>(
            series, [](const frame::Transform& x) noexcept { return Eigen::Matrix<float, 1, 1>{x.rot}; }, bias);

        auto& link = chain.links[idx++];
        link.pos_scale.c0 << pos.c0, scale.c0;
        link.pos_scale.c1 << pos.c1, scale.c1;
        link.pos_scale.c2 << pos.c2, scale.c2;
        link.rot = {rot.c0[0], rot.c1[0], rot.c2[0]};

        AppendTransform(trajectory.pose, pos.c0, scale.c0, link.rot.c0);
        change += scale.c1.cwiseAbs().sum() + scale.c2.cwiseAbs().sum() + std::abs(rot.c1[0]) + std::abs(rot.c2[0]);
    };
    sample.template ForEach<frame::Order::kReverse>(fill);

    trajectory.pose.translate(-chain.offset.c0);
    if (change == 0.0f) {
        chain.Collapse();
    }
    return trajectory;
}
}  // namespace blur::object::motion
