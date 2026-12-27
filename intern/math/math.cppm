export module blur.math;

import std;

import blur.eigen;

export namespace blur::math {
class So2 {
  public:
    constexpr So2() noexcept = default;
    constexpr So2(const float cos, const float sin) noexcept : cos_(cos), sin_(sin) {}

    [[nodiscard]] constexpr float cos() const noexcept { return cos_; }
    [[nodiscard]] constexpr float sin() const noexcept { return sin_; }

    [[nodiscard]] constexpr So2 Conjugate() const noexcept { return {cos_, -sin_}; }

    [[nodiscard]] constexpr So2 operator*(const So2 rhs) const noexcept {
        return {(cos_ * rhs.cos_) - (sin_ * rhs.sin_), (sin_ * rhs.cos_) + (cos_ * rhs.sin_)};
    }

    // NOLINTNEXTLINE(readability-redundant-inline-specifier)
    [[nodiscard]] inline Eigen::Matrix2f ToMatrix() const noexcept {
        Eigen::Matrix2f m;
        m << cos_, -sin_, sin_, cos_;
        return m;
    }

  private:
    float cos_ = 1.0f;
    float sin_ = 0.0f;
};

[[nodiscard]] inline So2 SinCos(const float turns) noexcept {
    const Eigen::Array2f t{turns, turns + 0.75f};
    const Eigen::Array2f p = ((t - t.floor()) * 4.0f - 2.0f).abs() - 1.0f;
    const Eigen::Array2f p2 = p.square();
    const Eigen::Array2f r = p * (p2 * (p2 * (p2 * -0.004322588f + 0.079418352f) - 0.645886091f) + 1.570790326f);

    return {r.x(), r.y()};
}

// Returns the angle in turns. The sum of the absolute components must be a normal float.
// The zero vector and inputs large enough to overflow that sum are outside the domain.
[[nodiscard]] inline float Atan2(const Eigen::Vector2f& v) noexcept {
    const Eigen::Vector2f a = v.cwiseAbs();
    const float r = (a.y() - a.x()) / a.sum();
    const float r2 = r * r;

    // Reflect the odd polynomial across the y-axis when x is negative.
    const float o = 0.25f - std::copysign(0.125f, v.x());
    const float h = ((std::copysign(1.0f, v.x()) * r) *
                     ((r2 * ((r2 * ((r2 * -0.005994124f) + 0.022964671f)) - 0.050987969f)) + 0.159017422f)) +
                    o;

    return std::copysign(h, v.y());
}
}  // namespace blur::math
