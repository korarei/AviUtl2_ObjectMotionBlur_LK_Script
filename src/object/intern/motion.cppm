module;

#include <cstddef>  // IWYU pragma: keep

#include <Eigen/Geometry>

module blur.object:motion;

import std;

import :renderer;

namespace blur::object::motion {
constexpr float kEpsilon = Eigen::NumTraits<float>::dummy_precision();

struct Transform {
    Eigen::Vector2f position = Eigen::Vector2f::Zero();
    Eigen::Vector2f scale = Eigen::Vector2f::Ones();
    float rotation = 0.0f;
};

template <size_t N>
concept FixedExtent = N > 0uz && N != std::dynamic_extent;

template <size_t N, typename T = Transform>
    requires FixedExtent<N>
class Table {
  public:
    explicit Table() = default;
    explicit Table(const size_t size) : data_(size * N) {}

    void Reserve(const size_t size) { data_.reserve(size * N); }

    void Push(const std::span<const T, N> data) { data_.append_range(data); }

    [[nodiscard]] size_t size() const noexcept { return data_.size() / N; }

    [[nodiscard]] std::span<T, N> operator[](const size_t row) noexcept { return std::span<T, N>(&data_[row * N], N); }

    [[nodiscard]] std::span<const T, N> operator[](const size_t row) const noexcept {
        return std::span<const T, N>(&data_[row * N], N);
    }

    [[nodiscard]] T& operator[](const size_t row, const size_t col) noexcept { return data_[col + (row * N)]; }

    [[nodiscard]] const T& operator[](const size_t row, const size_t col) const noexcept {
        return data_[col + (row * N)];
    }

  private:
    std::vector<T> data_;
};

template <typename T>
struct Segment {
    T origin{};
    T extent{};
};

template <size_t N>
struct Trace {
    std::array<Eigen::Vector2f, N> pivots{};
    Table<N, Transform> transforms{};
};

struct Object {
    struct Rig {
        struct Link {
            Segment<Eigen::Vector2f> position;
            Segment<Eigen::Vector2f> compensation;
            Segment<float> rotation;
        };

        Segment<Eigen::Vector2f> pivot;
        std::vector<Link> links;
    };

    Eigen::Affine2f transform = Eigen::Affine2f::Identity();
    Eigen::Vector2f dimensions = Eigen::Vector2f::Zero();
    Rig rig{};
};

struct Metrics {
    Eigen::AlignedBox2f box;
    float length = 0.0f;
};

[[nodiscard]] inline Eigen::Vector2f Lerp(const Eigen::Vector2f& a, const Eigen::Vector2f& b, const float t) {
    return a + (b - a) * t;
}

template <typename C>
constexpr size_t kExtrapolationCount = [] {
    if constexpr (requires { std::integral_constant<size_t, C::extent>{}; }) {
        return C::extent;
    } else if constexpr (requires { typename std::tuple_size<C>::type; }) {
        return std::tuple_size_v<C>;
    } else {
        return 0uz;
    }
}();

template <typename C>
    requires FixedExtent<kExtrapolationCount<C>> && (kExtrapolationCount<C> >= 2uz) &&
             requires(const C& values) { values[0uz]; }
[[nodiscard]] auto ExtrapolateBack(const C& values) {
    constexpr size_t n = kExtrapolationCount<C>;
    using T = std::decay_t<decltype(values[0])>;

    return [&]<size_t... Is>(std::index_sequence<Is...>) -> T {
        constexpr auto weights = [] {
            std::array<float, n> w{1.0f};
            float c = -static_cast<float>(n - 1uz);
            for (size_t i = 1uz; i < n; ++i) {
                w[0] += 1.0f / static_cast<float>(i);
                w[i] = c / static_cast<float>(i);
                c = -c * static_cast<float>(n - 1uz - i) / static_cast<float>(i + 1uz);
            }
            return w;
        }();

        const auto clamp = [](const auto& v, const auto& lim) {
            if constexpr (requires { v.cwiseMax(lim); }) {
                return v.cwiseMax(lim.cwiseMin(0.0f)).cwiseMin(lim.cwiseMax(0.0f));
            } else {
                return std::clamp(v, std::min(lim, 0.0f), std::max(lim, 0.0f));
            }
        };

        if constexpr (std::is_same_v<T, Transform>) {
            return Transform{
                .position = values[0].position - clamp(values[0].position - ((values[Is].position * weights[Is]) + ...),
                                                       3.0f * (values[1].position - values[0].position)),
                .scale =
                    (values[0].scale.array().log().matrix() -
                     clamp(values[0].scale.array().log().matrix() -
                               (((values[Is].scale.array().log() * weights[Is]) + ...)).matrix(),
                           3.0f * (values[1].scale.array().log().matrix() - values[0].scale.array().log().matrix())))
                        .array()
                        .exp()
                        .matrix()
                        .cwiseMax(kEpsilon),
                .rotation = values[0].rotation - clamp(values[0].rotation - ((values[Is].rotation * weights[Is]) + ...),
                                                       3.0f * (values[1].rotation - values[0].rotation)),
            };
        } else {
            return T(values[0] - clamp(values[0] - ((values[Is] * weights[Is]) + ...), 3.0f * (values[1] - values[0])));
        }
    }(std::make_index_sequence<n>{});
}

[[nodiscard]] Object BuildObject(const Trace<2uz>& trace, const Eigen::Vector2f& dimensions, float angle,
                                 float phase_deg);

[[nodiscard]] Metrics ComputeMetrics(const Object& object, int samples);

void BakeTrajectory(const Object& object, int samples, std::vector<renderer::Float2x3>& trajectory);
}  // namespace blur::object::motion
