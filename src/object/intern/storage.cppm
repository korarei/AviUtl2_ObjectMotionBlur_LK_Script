module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <filter2.h>

module blur.object:storage;

import std;

import blur.error;

import :props;

namespace blur::object::storage {
inline constexpr size_t kSlotBytes = 16000uz;
inline constexpr size_t kCapacity = kSlotBytes * props::internal::slots.size();

template <size_t Bytes>
concept TransferSize = Bytes > 0uz && Bytes <= kCapacity;

enum class Error : uint8_t {
    kUnavailable = 1,
    kNoData,
    kRevisionUnavailable,
    kRevisionMismatch,
    kInvalidData,
    kInvalidBuffer,
    kResizeFailed,
    kReadFailed,
    kWriteFailed,
    kClearFailed,
    kCapacityExceeded,
    kCountMismatch,
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;

template <typename Byte>
    requires std::same_as<std::remove_const_t<Byte>, std::byte>
class Cursor;

using Reader = Cursor<const std::byte>;
using Writer = Cursor<std::byte>;

template <typename Fn>
concept Encoder = requires(const Fn& fn, Writer& dst) {
    { std::invoke(fn, dst) } noexcept -> std::same_as<bool>;
};

template <typename Fn>
concept Decoder = requires(const Fn& fn, Reader& src) {
    { std::invoke(fn, src) } -> std::same_as<bool>;
};

template <typename Fn, typename C>
concept Processor = (std::same_as<C, Writer> && Encoder<Fn>) || (std::same_as<C, Reader> && Decoder<Fn>);

template <typename Byte>
    requires std::same_as<std::remove_const_t<Byte>, std::byte>
class Cursor {
    using Buffer = std::conditional_t<std::is_const_v<Byte>, std::byte, const std::byte>;

  public:
    Cursor(const Cursor&) noexcept = delete;
    Cursor& operator=(const Cursor&) noexcept = delete;
    Cursor(Cursor&&) noexcept = delete;
    Cursor& operator=(Cursor&&) noexcept = delete;

    template <size_t Extent>
    [[nodiscard]] bool Transfer(const std::span<Buffer, Extent> buf) noexcept {
        if (buf.size() > remaining_) {
            return false;
        }

        if (buf.size() <= bytes_.size()) {
            if (!buf.empty()) {
                Copy(buf);
            }
            return true;
        }

        if (!std::cmp_equal(props::internal::slots[idx_].size, kSlotBytes)) {
            return false;
        }

        auto rest = buf.subspan(bytes_.size());

        if (!bytes_.empty()) {
            Copy(buf.first(bytes_.size()));
        }

        while (!rest.empty()) {
            if (idx_ + 1uz >= props::internal::slots.size()) {
                return false;
            }

            bytes_ = Load(++idx_);

            const size_t chunk = std::min(rest.size(), kSlotBytes);
            if (bytes_.size() < chunk) {
                return false;
            }

            Copy(rest.first(chunk));
            rest = rest.subspan(chunk);
        }

        return true;
    }

  private:
    friend class Store;

    explicit Cursor(const std::span<Byte> bytes) noexcept : idx_(0uz), bytes_(bytes) {}

    explicit Cursor(const size_t offset) noexcept : idx_(offset / kSlotBytes), bytes_(Load(idx_)) {
        const size_t pos = offset % kSlotBytes;
        bytes_ = pos < bytes_.size() ? bytes_.subspan(pos) : std::span<Byte>{};
    }
    ~Cursor() noexcept = default;

    void Copy(const std::span<Buffer> buf) noexcept {
        if constexpr (std::is_const_v<Byte>) {
            std::memcpy(buf.data(), bytes_.data(), buf.size());
        } else {
            std::memcpy(bytes_.data(), buf.data(), buf.size());
        }

        bytes_ = bytes_.subspan(buf.size());
        remaining_ -= buf.size();
    }

    [[nodiscard]] bool CanTransfer(const size_t size) const noexcept {
        if (size <= bytes_.size()) {
            return true;
        }

        if (bytes_.empty() || !std::cmp_equal(props::internal::slots[idx_].size, kSlotBytes)) {
            return false;
        }

        for (size_t slot = idx_ + 1uz, remaining = size - bytes_.size(); remaining != 0uz; ++slot) {
            const size_t chunk = std::min(remaining, kSlotBytes);
            if (Load(slot).size() < chunk) {
                return false;
            }

            remaining -= chunk;
        }

        return true;
    }

    template <Processor<Cursor> Fn>
    [[nodiscard]] bool Process(const size_t size,
                               const Fn& fn) noexcept(std::is_nothrow_invocable_v<const Fn&, Cursor&>) {
        remaining_ = size;
        return std::invoke(fn, *this) && remaining_ == 0uz;
    }

    [[nodiscard]] static std::span<Byte> Load(const size_t idx) noexcept {
        const auto& slot = props::internal::slots[idx];

        if (slot.value == nullptr || slot.size <= 0 || std::cmp_greater(slot.size, kSlotBytes)) {
            return {};
        }

        return {static_cast<Byte*>(slot.value), static_cast<size_t>(slot.size)};
    }

    size_t idx_;
    std::span<Byte> bytes_;
    size_t remaining_ = 0uz;
};

class Store {
  private:
    enum class State : uint8_t {
        kDisabled,
        kEnabled,
    };

    [[nodiscard]] static std::expected<size_t, std::error_code> ComputeSize() noexcept;
    [[nodiscard]] std::error_code Clear(const FILTER_PROC_VIDEO* ctx) noexcept;

  public:
    template <size_t Bytes, Encoder Fn>
        requires TransferSize<Bytes>
    [[nodiscard]] static std::expected<std::array<std::byte, Bytes>, std::error_code> Encode(
        const Fn& encode) noexcept {
        std::array<std::byte, Bytes> buf{};
        if (Writer dst{std::span<std::byte>{buf}}; !dst.Process(Bytes, encode)) {
            return std::unexpected(make_error_code(Error::kWriteFailed));
        }

        return buf;
    }

    template <size_t Bytes, Encoder Fn>
        requires TransferSize<Bytes>
    [[nodiscard]] std::error_code Rebuild(const FILTER_PROC_VIDEO* const ctx, const Fn& fill,
                                          const size_t count = 1uz) noexcept {
        state_ = State::kDisabled;

        if (count > kCapacity / Bytes) {
            if (const auto ec = Clear(ctx); ec != std::error_code{}) {
                return ec;
            }

            return make_error_code(Error::kCapacityExceeded);
        }

        auto* const revision = props::internal::revision.value;
        if (revision == nullptr) {
            return make_error_code(Error::kRevisionUnavailable);
        }

        for (size_t remaining = count * Bytes; auto& slot : props::internal::slots) {
            const size_t chunk = std::min(remaining, kSlotBytes);

            remaining -= chunk;

            const auto is_sized = [&slot, chunk] noexcept {
                return std::cmp_equal(slot.size, chunk) && (chunk == 0uz || slot.value != nullptr);
            };

            if (is_sized()) {
                continue;
            }

            ctx->set_filter_item_data_size(&slot, static_cast<int>(chunk));
            if (!is_sized()) {
                if (const auto ec = Clear(ctx); ec != std::error_code{}) {
                    return ec;
                }

                return make_error_code(Error::kResizeFailed);
            }
        }

        Writer dst(0uz);
        for (size_t i = 0uz; i < count; ++i) {
            if (!dst.Process(Bytes, fill)) {
                if (const auto ec = Clear(ctx); ec != std::error_code{}) {
                    return ec;
                }
                return make_error_code(Error::kWriteFailed);
            }
        }

        *revision = props::internal::Revision{};
        if (count != 0uz) {
            state_ = State::kEnabled;
        }

        return {};
    }

    template <size_t Bytes, Encoder Fn>
        requires TransferSize<Bytes>
    [[nodiscard]] std::error_code Write(const size_t idx, const FILTER_PROC_VIDEO* const ctx, const Fn& encode,
                                        const size_t count = 1uz) noexcept {
        if (state_ == State::kDisabled) {
            return make_error_code(Error::kUnavailable);
        }

        if (constexpr size_t capacity = kCapacity / Bytes; idx > capacity || count > capacity - idx) {
            return std::make_error_code(std::errc::result_out_of_range);
        }

        if (count == 0uz) {
            return {};
        }

        Writer dst(idx * Bytes);
        if (!dst.CanTransfer(count * Bytes)) {
            state_ = State::kDisabled;
            return make_error_code(Error::kInvalidBuffer);
        }

        for (size_t i = 0uz; i < count; ++i) {
            if (!dst.Process(Bytes, encode)) {
                if (const auto ec = Clear(ctx); ec != std::error_code{}) {
                    return ec;
                }

                return make_error_code(Error::kWriteFailed);
            }
        }

        return {};
    }

    template <size_t Bytes, Decoder Fn>
        requires TransferSize<Bytes>
    [[nodiscard]] std::error_code Restore(const size_t count, const Fn& decode) noexcept try {
        state_ = State::kDisabled;

        {
            const auto* const revision = props::internal::revision.value;
            if (revision == nullptr) {
                return make_error_code(Error::kRevisionUnavailable);
            }

            if (revision->value != props::internal::Revision{}.value) {
                return make_error_code(Error::kRevisionMismatch);
            }
        }

        const auto size = ComputeSize();
        if (!size.has_value()) {
            return size.error();
        }
        if (*size % Bytes != 0uz) {
            return make_error_code(Error::kInvalidData);
        }

        const size_t stored_count = *size / Bytes;
        if (stored_count == 0uz) {
            return make_error_code(Error::kNoData);
        }
        if (stored_count != count) {
            return make_error_code(Error::kCountMismatch);
        }

        Reader src(0uz);
        for (size_t i = 0uz; i < count; ++i) {
            if (!src.Process(Bytes, decode)) {
                return make_error_code(Error::kReadFailed);
            }
        }

        state_ = State::kEnabled;

        return {};
    } catch (const std::bad_alloc&) {
        return std::make_error_code(std::errc::not_enough_memory);
    } catch (const std::length_error&) {
        return std::make_error_code(std::errc::value_too_large);
    } catch (...) {
        return make_error_code(error::generic::Error::kUnexpectedException);
    }

  private:
    State state_ = State::kDisabled;
};
}  // namespace blur::object::storage

template <>
struct std::is_error_code_enum<blur::object::storage::Error> : std::true_type {};
