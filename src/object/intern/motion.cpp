module;

#include <cassert>

module blur.object;

import std.compat;

import blur.eigen;
import blur.math;

import :curve;
import :motion;
import :types;

namespace blur::object::motion {
namespace {
template <typename Derived>
    requires(Derived::RowsAtCompileTime == 2 && Derived::ColsAtCompileTime > 0 &&
             std::same_as<typename Derived::Scalar, float>)
[[nodiscard]] Eigen::Matrix<float, 2, Derived::ColsAtCompileTime> Transform(const Eigen::MatrixBase<Derived>& mat,
                                                                            const Eigen::Vector2f& scale,
                                                                            const float rot) noexcept {
    return (scale.asDiagonal() * math::SinCos(rot).ToMatrix()) * mat;
}

[[nodiscard]] Eigen::AffineCompact2f Transform(Eigen::AffineCompact2f node, const Eigen::Vector4f& vals,
                                               const float rot) noexcept {
    node.pretranslate(vals.head<2>());
    node.matrix() = Transform(node.matrix(), vals.tail<2>(), rot);
    return node;
}

[[nodiscard]] Sweep MakeSweep(const Eigen::AlignedBox2f& box, const float length) noexcept {
    return {
        .bounds = box,
        .max_path_len = std::isfinite(length) ? length : std::numeric_limits<float>::max(),
    };
}

[[nodiscard]] Sweep MeasureTranslation(const curve::Quadratic<2>& translation, const Eigen::Vector2f& dims,
                                       const Exposure& exposure) noexcept {
    const auto [st, d] = exposure;
    const float ed = st + d;
    const auto coeffs = translation.nonconstant();
    const auto c1 = coeffs.col(0).array();
    const auto c2 = coeffs.col(1).array();

    const auto box = [&] noexcept {
        const auto range = std::minmax(st, ed);
        const Eigen::Array2f t = ((-0.5f * c1) / (c2 == 0.0f).select(1.0f, c2)).max(range.first).min(range.second);
        const Eigen::Vector2f extremum = ((c1 + (c2 * t)) * t).matrix();
        const auto first = translation.Evaluate<false>(st);
        const auto last = translation.Evaluate<false>(ed);

        return Eigen::AlignedBox2f{
            -first.cwiseMax(last).cwiseMax(extremum).cwiseMax(0.0f),
            dims - first.cwiseMin(last).cwiseMin(extremum).cwiseMin(0.0f),
        };
    }();

    const Eigen::Vector2f v_st = (c1 + (c2 * (2.0f * st))).matrix();
    const Eigen::Vector2f v_ed = (c1 + (c2 * (2.0f * ed))).matrix();
    // Velocity is linear, so v_st + v_ed gives 2 * v_mid for the two-interval trapezoidal rule.
    const Eigen::Vector2f v_mid2 = v_st + v_ed;
    const Eigen::Array<float, 2, 4, Eigen::RowMajor> vels{
        {v_st.x(), v_mid2.x(), v_ed.x(), 0.0f},
        {v_st.y(), v_mid2.y(), v_ed.y(), 0.0f},
    };

    return MakeSweep(box, (0.25f * std::abs(d)) * (vels.row(0).square() + vels.row(1).square()).sqrt().sum());
}
}  // namespace

void Trajectory::Chain::Link::AddTranslation(const Translation::Coeffs& coeffs) noexcept {
    pos_scale_.coeffs().topRows<2>() += coeffs;
}

Trajectory::Chain::Translation::Coeffs Trajectory::Chain::Link::Collapse(const Translation::Coeffs& carry,
                                                                         const CollapseMode mode) const noexcept {
    Translation::Coeffs result;

    const auto mask = [bits = std::to_underlying(mode)](const float val) noexcept {
        return std::bit_cast<float>(std::bit_cast<uint32_t>(val) & bits);
    };

    result.col(0) = carry.col(0) + pos_scale_.constant().head<2>().unaryExpr(mask);
    result.rightCols<2>() = Transform(carry.rightCols<2>() + pos_scale_.nonconstant().topRows<2>(),
                                      pos_scale_.constant().tail<2>(), rot_.constant());

    return result;
}

Eigen::AffineCompact2f Trajectory::Chain::Link::ComposeCurr(const Eigen::AffineCompact2f& node) const noexcept {
    return Transform(node, pos_scale_.constant(), rot_.constant());
}

template <bool HasRotation, size_t Extent>
Eigen::AffineCompact2f Trajectory::Chain::FromCurr(const std::span<const Link, Extent> links,
                                                   const float t) const noexcept {
    auto node = to_base_;

    const auto apply = [&](const Link& link) noexcept {
        auto vals = link.pos_scale().Evaluate(t);
        vals.tail<2>() = vals.tail<2>().cwiseMax(kEpsilon);

        if constexpr (HasRotation) {
            node = Transform(node, vals, link.rot().Evaluate(t));
        } else {
            node.pretranslate(vals.head<2>()).prescale(vals.tail<2>());
        }
    };

    if constexpr (Extent == 1) {
        apply(*links.data());
    } else {
        for (const auto& link : links) {
            apply(link);
        }
    }

    node.pretranslate(translation_.Evaluate(t));

    return node;
}

template <bool HasRotation, size_t Extent>
Eigen::AffineCompact2f Trajectory::Chain::ToCurr(const std::span<const Link, Extent> links,
                                                 const float t) const noexcept {
    return FromCurr<HasRotation>(links, t).inverse();
}

Sweep Trajectory::Measure(const Exposure exposure, const int samples) const noexcept {
    assert(samples > 0);

    using Corners = Eigen::Array<float, 2, 4, Eigen::RowMajor>;

    if (chain_.IsTranslationOnly()) {
        return MeasureTranslation(chain_.translation(), dims_, exposure);
    }

    const auto count = static_cast<size_t>(samples);
    const float step = exposure.span / static_cast<float>(count);

    return chain_.Dispatch<Sweep>([&]<bool HasRotation>(const auto links) noexcept -> Sweep {
        Corners lower;
        Corners upper;
        Eigen::Array<float, 1, 4> lengths = Eigen::Array<float, 1, 4>::Zero();

        {
            const auto corners = [this, links](const float t) noexcept -> Corners {
                const auto node = chain_.ToCurr<HasRotation>(links, t);
                const Eigen::Vector2f p0 = node.translation();
                const Eigen::Vector2f p1 = p0 + (node.linear().col(0) * dims_.x());
                const Eigen::Vector2f v = node.linear().col(1) * dims_.y();
                const Eigen::Vector2f p2 = p0 + v;
                const Eigen::Vector2f p3 = p1 + v;

                return Corners{
                    {p0.x(), p1.x(), p2.x(), p3.x()},
                    {p0.y(), p1.y(), p2.y(), p3.y()},
                };
            };

            Corners points = corners(exposure.st);
            lower = points;
            upper = points;

            for (size_t i = 1; i <= count; ++i) {
                const Corners next = corners(exposure.st + (step * static_cast<float>(i)));
                lower = lower.min(next);
                upper = upper.max(next);

                const Corners diff = next - points;
                lengths += (diff.row(0).square() + diff.row(1).square()).sqrt();
                points = next;
            }
        }

        return MakeSweep(
            {lower.rowwise().minCoeff().min(0.0f).matrix(), upper.rowwise().maxCoeff().max(dims_.array()).matrix()},
            lengths.maxCoeff());
    });
}

void Trajectory::Sample(const Exposure exposure, const std::span<Float2x3> output) const noexcept {
    static_assert(Eigen::AffineCompact2f::MatrixType::IsRowMajor == 0);
    assert(!output.empty());

    const float step = exposure.span / static_cast<float>(output.size());
    const float st = exposure.st + (0.5f * step);

    if (chain_.IsTranslationOnly()) {
        const auto& translation = chain_.translation();

        for (size_t i = 0; i < output.size(); ++i) {
            const auto delta = translation.Evaluate<false>(st + (static_cast<float>(i) * step));
            output[i] = {1.0f, 0.0f, 0.0f, 1.0f, delta.x(), delta.y()};
        }

        return;
    }

    chain_.Dispatch<void>([&]<bool HasRotation>(const auto links) noexcept {
        for (size_t i = 0; i < output.size(); ++i) {
            const auto node = chain_.FromCurr<HasRotation>(links, st + (static_cast<float>(i) * step));
            std::ranges::copy_n(node.data(), node.matrix().size(), output[i].begin());
        }
    });
}
}  // namespace blur::object::motion
