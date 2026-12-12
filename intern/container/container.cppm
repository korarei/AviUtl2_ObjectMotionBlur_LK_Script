export module blur.container;

import std.compat;

import blur.error;

export namespace blur::container {
template <size_t N>
concept FixedExtent = N > 0uz && N != std::dynamic_extent;

enum class Order : uint8_t {
    kForward = 0u,
    kReverse,
};

namespace hybrid {
template <typename T>
concept Element = std::is_object_v<T> && std::same_as<T, std::remove_cv_t<T>> && !std::same_as<T, bool> &&
                  !std::same_as<T, std::in_place_t> && !std::same_as<T, std::nullopt_t> && requires { sizeof(T); } &&
                  std::default_initializable<T> && std::is_move_constructible_v<T> &&
                  (std::is_nothrow_move_constructible_v<T> || std::is_copy_constructible_v<T>);

template <typename Fn, typename Cursor>
concept Writer = requires(const Fn& fn, Cursor& cursor) {
    { std::invoke(fn, cursor) } noexcept -> std::same_as<std::error_code>;
};

template <typename Fn, typename T>
concept Consumer = requires(const Fn& fn, const T& val) {
    { std::invoke(fn, val) } noexcept -> std::same_as<void>;
};

template <Element T, size_t FixedCapacity>
    requires FixedExtent<FixedCapacity>
class Buffer {
  public:
    class Cursor {
      public:
        Cursor(const Cursor&) noexcept = delete;
        Cursor& operator=(const Cursor&) noexcept = delete;
        Cursor(Cursor&&) noexcept = delete;
        Cursor& operator=(Cursor&&) noexcept = delete;

        [[nodiscard]] std::expected<std::reference_wrapper<T>, std::error_code> Next() noexcept try {
            if (pos_ < owner_.fixed_size_) {
                return std::ref(*owner_.fixed_[pos_++]);
            }

            if (pos_ < FixedCapacity) {
                auto& val = owner_.fixed_[pos_].emplace();
                ++owner_.fixed_size_;
                ++pos_;
                return std::ref(val);
            }

            auto& vals = owner_.dynamic_;
            const size_t idx = pos_ - FixedCapacity;
            if (idx < vals.size()) {
                ++pos_;
                return std::ref(vals[idx]);
            }

            if (idx == 0uz) {
                vals.reserve(hint_);
            }

            auto& val = vals.emplace_back();
            ++pos_;

            return std::ref(val);
        } catch (const std::bad_alloc&) {
            return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
        } catch (const std::length_error&) {
            return std::unexpected(std::make_error_code(std::errc::value_too_large));
        } catch (...) {
            return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
        }

      private:
        friend class Buffer;

        explicit Cursor(Buffer& owner, const size_t hint) noexcept : owner_(owner), hint_(hint) {}
        ~Cursor() noexcept = default;

        Buffer& owner_;
        const size_t hint_;
        size_t pos_ = 0uz;
    };

    [[nodiscard]] size_t size() const noexcept { return fixed_size_ + dynamic_.size(); }

    [[nodiscard]] bool empty() const noexcept { return fixed_size_ == 0uz; }

    [[nodiscard]] size_t capacity() const noexcept { return FixedCapacity + dynamic_.capacity(); }

    template <Writer<Cursor> Fn>
    [[nodiscard]] std::error_code Write(const Fn& write, const size_t hint = 0uz) noexcept {
        Cursor cursor(*this, hint);
        return std::invoke(write, cursor);
    }

    template <Order Ord = Order::kForward, Consumer<T> Fn>
        requires(Ord == Order::kForward || Ord == Order::kReverse)
    void ForEach(const Fn& fn) const noexcept {
        if constexpr (Ord == Order::kReverse) {
            for (const auto& val : dynamic_ | std::views::reverse) {
                std::invoke(fn, val);
            }

            for (size_t pos = fixed_size_; pos > 0uz; --pos) {
                std::invoke(fn, *fixed_[pos - 1uz]);
            }
        } else {
            for (size_t pos = 0uz; pos < fixed_size_; ++pos) {
                std::invoke(fn, *fixed_[pos]);
            }

            for (const auto& val : dynamic_) {
                std::invoke(fn, val);
            }
        }
    }

  private:
    std::array<std::optional<T>, FixedCapacity> fixed_{};
    std::vector<T> dynamic_;
    size_t fixed_size_ = 0uz;
};
}  // namespace hybrid
}  // namespace blur::container
