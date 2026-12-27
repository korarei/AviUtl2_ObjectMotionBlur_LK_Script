module blur.object:curve;

import std.compat;

import blur.eigen;

namespace blur::object::curve {
template <int N>
    requires(N > 0)
class Quadratic {
  public:
    using Value = std::conditional_t<N == 1, float, Eigen::Matrix<float, N, 1>>;
    using Coeffs = Eigen::Matrix<float, N, 3>;

    explicit Quadratic(const Coeffs& coeffs) noexcept : coeffs_(coeffs) {}

    Quadratic(const Value& constant, const Eigen::Matrix<float, N, 2>& nonconstant) noexcept {
        coeffs_ << constant, nonconstant;
    }

    template <int Top, int Bottom>
        requires(Top + Bottom == N)
    Quadratic(const Quadratic<Top>& top, const Quadratic<Bottom>& bottom) noexcept {
        coeffs_ << top.coeffs_, bottom.coeffs_;
    }

    // NOLINTBEGIN(readability-redundant-inline-specifier)
    [[nodiscard]] inline Coeffs& coeffs() noexcept { return coeffs_; }
    [[nodiscard]] inline const Coeffs& coeffs() const noexcept { return coeffs_; }
    [[nodiscard]] inline auto constant() const noexcept { return Coeff<0>(); }
    [[nodiscard]] inline auto nonconstant() const noexcept { return coeffs_.template rightCols<2>(); }

    template <bool ShouldIncludeConstant = true>
    [[nodiscard]] inline Value Evaluate(const float t) const noexcept {
        const auto delta = (Coeff<1>() + (Coeff<2>() * t)) * t;

        if constexpr (ShouldIncludeConstant) {
            return constant() + delta;
        } else {
            return delta;
        }
    }
    // NOLINTEND(readability-redundant-inline-specifier)

  private:
    template <int Dim>
        requires(Dim > 0)
    friend class Quadratic;

    template <int Idx>
        requires(Idx >= 0 && Idx < 3)
    // NOLINTNEXTLINE(readability-redundant-inline-specifier)
    [[nodiscard]] inline auto Coeff() const noexcept {
        if constexpr (N == 1) {
            return coeffs_(0, Idx);
        } else {
            return coeffs_.col(Idx);
        }
    }

    Coeffs coeffs_;
};

template <size_t Curr, size_t N>
    requires(N >= 2uz && N <= 3uz && Curr < N)
class Fitter {
  private:
    template <typename T>
    static constexpr bool kIsValue = [] {
        if constexpr (std::same_as<T, float>) {
            return true;
        } else if constexpr (requires { T::RowsAtCompileTime; }) {
            return T::RowsAtCompileTime > 1 && std::same_as<T, Eigen::Matrix<float, T::RowsAtCompileTime, 1>>;
        } else {
            return false;
        }
    }();

    template <typename T>
    static constexpr int kDim = [] {
        if constexpr (std::same_as<T, float>) {
            return 1;
        } else {
            return T::RowsAtCompileTime;
        }
    }();

  public:
    explicit constexpr Fitter(const float smoothness) noexcept {
        if constexpr (N == 3uz) {
            bias_ = std::max(1.0f + (3.0f * smoothness), 5.0f * smoothness);
        }
    }

    template <typename T>
        requires kIsValue<T>
    [[nodiscard]] Quadratic<kDim<T>> Fit(const std::array<T, N>& vals) const noexcept {
        constexpr int dim = kDim<T>;
        using Arr = Eigen::Array<float, dim, 1>;

        const auto to_arr = [](const T& val) noexcept -> Arr {
            if constexpr (std::same_as<T, float>) {
                return Arr::Constant(val);
            } else {
                return val.array();
            }
        };

        typename Quadratic<dim>::Coeffs coeffs;
        coeffs.col(0) = to_arr(vals[Curr]).matrix();

        if constexpr (N == 2uz) {
            coeffs.col(1) = (to_arr(vals[0]) - to_arr(vals[1])).matrix();
            coeffs.col(2).setZero();
        } else {
            const std::array<Arr, 2uz> d{to_arr(vals[1]) - to_arr(vals[0]), to_arr(vals[2]) - to_arr(vals[1])};
            const Arr a = d[1] - d[0];

            const std::array<Arr, 2uz> abs_d{d[0].abs(), d[1].abs()};
            const float jump = a.abs().sum() / std::max(abs_d[0].sum() + abs_d[1].sum(), 1e-6f);
            const float w = std::clamp(bias_ - (4.0f * jump), 0.0f, 1.0f);

            constexpr size_t seg = Curr == 2uz ? 1uz : 0uz;
            const Arr& slope = std::get<seg>(d);
            const Arr& bound = std::get<seg>(abs_d);
            const Arr quad = (a * 0.5f).max(-bound).min(bound) * w;

            if constexpr (Curr == 0uz) {
                coeffs.col(1) = ((-slope * w) + quad).matrix();
            } else {
                coeffs.col(1) = ((-slope * w) - quad).matrix();
            }

            coeffs.col(2) = quad.matrix();
        }

        return Quadratic<dim>{coeffs};
    }

  private:
    float bias_ = 0.0f;
};
}  // namespace blur::object::curve
