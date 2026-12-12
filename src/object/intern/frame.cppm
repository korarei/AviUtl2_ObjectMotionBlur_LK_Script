module;

#include <Eigen/Core>

module blur.object:frame;

import std.compat;

import blur.container;

namespace blur::object::cache {
class Instance;
}

namespace blur::object::sync {
struct Sampler;
}

namespace blur::object::frame {
constexpr size_t kFixedEmptyCapacity = 5uz;

template <size_t N>
concept FixedExtent = N > 0uz && N != std::dynamic_extent;

template <typename Fn, typename Series>
concept Consumer = requires(const Fn& fn, const Series& series) {
    { std::invoke(fn, series) } noexcept -> std::same_as<void>;
};

enum class Order : uint8_t {
    kForward = 0u,
    kReverse,
};

struct Transform {
    Eigen::Vector2f pos = Eigen::Vector2f::Zero();
    Eigen::Vector2f scale = Eigen::Vector2f::Ones();
    float rot = 0.0f;

    bool operator==(const Transform&) const noexcept = default;
};

struct Offset {
    Eigen::Vector2f pivot = Eigen::Vector2f::Zero();
    Transform xform{};

    bool operator==(const Offset&) const noexcept = default;
};

struct Camera {
    enum class View : uint8_t {
        kNone = 0u,
        kCamera,
        kUser,
    };

    Transform xform{};
    View view = View::kNone;

    bool operator==(const Camera&) const noexcept = default;
};

class Snapshot {
  public:
    Snapshot() noexcept = default;

    [[nodiscard]] double time() const noexcept { return time_; }
    [[nodiscard]] const Offset& offset() const noexcept { return offset_; }
    [[nodiscard]] const Camera& camera() const noexcept { return camera_; }

    [[nodiscard]] bool IsAvailable() const noexcept { return time_ >= 0.0; }

    bool operator==(const Snapshot&) const noexcept = default;

  private:
    friend class cache::Instance;
    friend struct sync::Sampler;

    Snapshot(const double time, Offset offset, Camera camera) noexcept
        : time_(time), offset_(std::move(offset)), camera_(std::move(camera)) {}

    double time_ = -1.0;
    Offset offset_{};
    Camera camera_{};
};

template <typename Fn, typename T, size_t Curr, size_t N>
concept StencilCase = requires(const Fn& fn) {
    {
        fn.template operator()<Curr>(std::declval<std::span<const Snapshot, N>>())
    } noexcept -> std::same_as<std::expected<T, std::error_code>>;
};

template <typename Fn, typename T>
concept StencilHandler = StencilCase<Fn, T, 0uz, 1uz> && StencilCase<Fn, T, 0uz, 2uz> && StencilCase<Fn, T, 1uz, 2uz> &&
                         StencilCase<Fn, T, 0uz, 3uz> && StencilCase<Fn, T, 1uz, 3uz> && StencilCase<Fn, T, 2uz, 3uz>;

class Stencil {
  public:
    template <typename T, StencilHandler<T> Fn>
    [[nodiscard]] std::expected<T, std::error_code> Dispatch(const Fn& fn) const noexcept {
        if (curr_ == 2uz) {
            if (!frames_[1].IsAvailable()) {
                return fn.template operator()<0uz>(frames_.last<1uz>());
            }
            if (!frames_[0].IsAvailable()) {
                return fn.template operator()<1uz>(frames_.last<2uz>());
            }
            return fn.template operator()<2uz>(frames_.first<3uz>());
        }

        const auto head = [this, &fn]<size_t Curr> noexcept {
            if (!frames_[1uz - Curr].IsAvailable()) {
                return fn.template operator()<0uz>(frames_.subspan<Curr, 1uz>());
            }
            if (frames_.size() == 3uz && frames_[2].IsAvailable()) {
                return fn.template operator()<Curr>(frames_.first<3uz>());
            }
            return fn.template operator()<Curr>(frames_.first<2uz>());
        };

        return curr_ == 0uz ? head.template operator()<0uz>() : head.template operator()<1uz>();
    }

  private:
    friend class cache::Instance;

    Stencil(const std::span<const Snapshot> frames, const size_t idx) noexcept
        : curr_(std::min(idx, 2uz)), frames_(frames.subspan(idx - curr_, std::min(frames.size(), 3uz))) {}

    size_t curr_;
    std::span<const Snapshot> frames_;
};

template <size_t N>
    requires FixedExtent<N>
class Sample {
    struct Key {
        explicit Key() noexcept = default;
    };

  public:
    using Series = std::array<Transform, N>;

    explicit Sample([[maybe_unused]] const Key key) noexcept {}
    Sample(const Sample&) = delete;
    Sample& operator=(const Sample&) = delete;
    Sample(Sample&&) noexcept = default;
    Sample& operator=(Sample&&) noexcept = default;
    ~Sample() noexcept = default;

    [[nodiscard]] const std::array<Eigen::Vector2f, N>& pivot() const noexcept { return pivot_; }

    [[nodiscard]] size_t size() const noexcept {
        return 1uz + empties_.size() + static_cast<size_t>(camera_.has_value());
    }

    template <Order Ord = Order::kForward, Consumer<Series> Fn>
        requires(Ord == Order::kForward || Ord == Order::kReverse)
    void ForEach(const Fn& fn) const noexcept {
        const auto camera = [this, &fn] noexcept {
            if (camera_.has_value()) {
                std::invoke(fn, *camera_);
            }
        };

        if constexpr (Ord == Order::kForward) {
            std::invoke(fn, target_);
            empties_.template ForEach<container::Order::kForward>(fn);
            camera();
        } else {
            camera();
            empties_.template ForEach<container::Order::kReverse>(fn);
            std::invoke(fn, target_);
        }
    }

  private:
    friend struct sync::Sampler;

    using Empties = container::hybrid::Buffer<Series, kFixedEmptyCapacity>;

    std::array<Eigen::Vector2f, N> pivot_{};
    std::optional<Series> camera_;
    Empties empties_;
    Series target_{};
};
}  // namespace blur::object::frame
