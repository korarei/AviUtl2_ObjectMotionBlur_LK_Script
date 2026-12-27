module;

#include <sfl/small_vector.hpp>

#ifdef SFL_NO_EXCEPTIONS
#error "blur.container requires sfl exception support"
#endif

export module blur.container;

import std.compat;

import blur.error;

export namespace blur::container {
template <size_t N>
concept FixedExtent = N > 0uz && N != std::dynamic_extent;

namespace small {
template <typename T, size_t InlineCapacity>
    requires FixedExtent<InlineCapacity> && std::is_object_v<T> && std::same_as<T, std::remove_cv_t<T>> &&
             std::destructible<T> && std::is_nothrow_move_constructible_v<T>
class Vector {
  private:
    using Ref = std::expected<std::reference_wrapper<T>, std::error_code>;

  public:
    Vector() noexcept = default;

    Vector(const Vector&) = delete;
    Vector& operator=(const Vector&) = delete;

    Vector(Vector&&) noexcept = default;
    Vector& operator=(Vector&&) noexcept
        requires std::is_nothrow_move_assignable_v<T>
    = default;

    ~Vector() noexcept = default;

    [[nodiscard]] size_t size() const noexcept { return vals_.size(); }
    [[nodiscard]] bool empty() const noexcept { return vals_.empty(); }
    [[nodiscard]] size_t capacity() const noexcept { return vals_.capacity(); }

    [[nodiscard]] T* data() noexcept { return vals_.data(); }
    [[nodiscard]] const T* data() const noexcept { return vals_.data(); }

    [[nodiscard]] auto begin() noexcept { return vals_.begin(); }
    [[nodiscard]] auto begin() const noexcept { return vals_.begin(); }
    [[nodiscard]] auto end() noexcept { return vals_.end(); }
    [[nodiscard]] auto end() const noexcept { return vals_.end(); }

    [[nodiscard]] T& operator[](const size_t idx) noexcept { return vals_[idx]; }
    [[nodiscard]] const T& operator[](const size_t idx) const noexcept { return vals_[idx]; }

    [[nodiscard]] std::error_code Reserve(const size_t capacity) noexcept try {
        vals_.reserve(capacity);
        return {};
    } catch (const std::bad_alloc&) {
        return std::make_error_code(std::errc::not_enough_memory);
    } catch (const std::length_error&) {
        return std::make_error_code(std::errc::value_too_large);
    } catch (...) {
        return make_error_code(error::generic::Error::kUnexpectedException);
    }

    template <typename... Args>
        requires std::constructible_from<T, Args...>
    // NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward)
    [[nodiscard]] Ref EmplaceBack(Args&&... args) noexcept try {
        return std::ref(vals_.emplace_back(std::forward<Args>(args)...));
    } catch (const std::bad_alloc&) {
        return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
    } catch (const std::length_error&) {
        return std::unexpected(std::make_error_code(std::errc::value_too_large));
    } catch (...) {
        return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
    }

  private:
    sfl::small_vector<T, InlineCapacity> vals_;
};
}  // namespace small
}  // namespace blur::container
