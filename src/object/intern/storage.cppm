module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <filter2.h>

module blur.object:storage;

import std;

import blur.aviutl;

import :props;

namespace blur::object {
template <typename Fn, typename Writer>
concept StorageEncoder = requires(const Fn& fn, Writer& dst) {
    { std::invoke(fn, dst) } noexcept -> std::same_as<bool>;
};

template <typename Fn, typename Reader>
concept StorageDecoder = requires(const Fn& fn, Reader& src, const size_t& count) {
    { std::invoke(fn, src, count) } -> std::same_as<bool>;
};

class Storage {
  private:
    static constexpr size_t kSlotBytes = 16000uz;
    static constexpr size_t kCapacity = kSlotBytes * props::internal::slots.size();

    enum class State : uint8_t {
        kReady,
        kUnavailable,
    };

    static void Clear(const FILTER_PROC_VIDEO* ctx) noexcept;
    static void Reset(const FILTER_PROC_VIDEO* ctx) noexcept;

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

            for (std::span<Buffer> rest = buf; !rest.empty();) {
                if (bytes_.empty()) {
                    if (idx_ + 1uz >= props::internal::slots.size() ||
                        !std::cmp_equal(props::internal::slots[idx_].size, kSlotBytes)) {
                        return false;
                    }

                    bytes_ = Load(++idx_);
                    if (bytes_.empty()) {
                        return false;
                    }
                }

                const size_t chunk = std::min(rest.size(), bytes_.size());
                if constexpr (std::is_const_v<Byte>) {
                    std::memcpy(rest.data(), bytes_.data(), chunk);
                } else {
                    std::memcpy(bytes_.data(), rest.data(), chunk);
                }

                bytes_ = bytes_.subspan(chunk);
                remaining_ -= chunk;
                rest = rest.subspan(chunk);
            }

            return true;
        }

      private:
        friend class Storage;

        explicit Cursor(const size_t offset) noexcept : idx_(offset / kSlotBytes), bytes_(Load(idx_)) {
            const size_t pos = offset % kSlotBytes;
            bytes_ = pos < bytes_.size() ? bytes_.subspan(pos) : std::span<Byte>{};
        }
        ~Cursor() noexcept = default;

        void Begin(const size_t size) noexcept { remaining_ = size; }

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

  public:
    using Reader = Cursor<const std::byte>;
    using Writer = Cursor<std::byte>;

    enum class Result : uint8_t {
        kOk,
        kNoCache,
        kReset,
        kFailed,
    };

    template <size_t Bytes, typename Fn>
        requires StorageEncoder<Fn, Writer> && (Bytes > 0uz && Bytes <= kCapacity)
    [[nodiscard]] bool Rebuild(const FILTER_PROC_VIDEO* const ctx, const Fn& fill, const size_t count = 1uz) noexcept {
        state_ = State::kUnavailable;

        if (count > kCapacity / Bytes) {
            blur::aviutl::logger::Warn(L"requested cache size exceeds capacity; clearing persistent cache");
            Clear(ctx);
            return false;
        }

        auto* const revision = props::internal::revision.value;
        if (revision == nullptr) {
            blur::aviutl::logger::Warn(L"persistent cache revision is unavailable; skipping rebuild");
            return false;
        }

        const auto is_sized = [](const auto& slot, const size_t chunk) noexcept {
            return std::cmp_equal(slot.size, chunk) && (chunk == 0uz || slot.value != nullptr);
        };

        for (size_t remaining = count * Bytes; auto& slot : props::internal::slots) {
            const size_t chunk = std::min(remaining, kSlotBytes);
            if (!is_sized(slot, chunk)) {
                ctx->set_filter_item_data_size(&slot, static_cast<int>(chunk));

                if (!is_sized(slot, chunk)) {
                    blur::aviutl::logger::Error(L"could not set persistent cache size; clearing cache");
                    Clear(ctx);
                    return false;
                }
            }

            remaining -= chunk;
        }

        Writer dst(0uz);
        for (size_t i = 0uz; i < count; ++i) {
            dst.Begin(Bytes);
            if (!std::invoke(fill, dst) || dst.remaining_ != 0uz) {
                blur::aviutl::logger::Error(L"incomplete persistent cache rebuild; clearing cache");
                Clear(ctx);
                return false;
            }
        }

        *revision = props::internal::Revision{};
        if (count != 0uz) {
            state_ = State::kReady;
        }

        return true;
    }

    template <size_t Bytes, typename Fn>
        requires StorageEncoder<Fn, Writer> && (Bytes > 0uz && Bytes <= kCapacity)
    [[nodiscard]] Result Write(const size_t idx, const FILTER_PROC_VIDEO* const ctx, const Fn& encode,
                               const size_t count = 1uz) noexcept {
        if (state_ == State::kUnavailable) {
            return Result::kFailed;
        }

        constexpr size_t capacity = kCapacity / Bytes;
        if (idx > capacity || count > capacity - idx) {
            blur::aviutl::logger::Warn(L"write range exceeds persistent cache bounds; skipping write");
            return Result::kFailed;
        }

        if (count == 0uz) {
            return Result::kOk;
        }

        const size_t offset = idx * Bytes;
        Writer dst(offset);
        if (const size_t size = count * Bytes; size > dst.bytes_.size()) {
            const size_t last = offset + size - 1uz;
            if (dst.bytes_.empty() || last % kSlotBytes >= Writer::Load(last / kSlotBytes).size()) {
                state_ = State::kUnavailable;
                blur::aviutl::logger::Warn(L"persistent cache write range is unavailable; skipping write");
                return Result::kNoCache;
            }
        }

        for (size_t i = 0uz; i < count; ++i) {
            dst.Begin(Bytes);
            if (!std::invoke(encode, dst) || dst.remaining_ != 0uz) {
                blur::aviutl::logger::Error(L"incomplete persistent cache write; clearing cache");
                Reset(ctx);
                state_ = State::kUnavailable;
                return Result::kReset;
            }
        }

        return Result::kOk;
    }

    template <size_t Bytes, typename Fn>
        requires StorageDecoder<Fn, Reader> && (Bytes > 0uz && Bytes <= kCapacity)
    [[nodiscard]] Result Restore(const Fn& decode) noexcept try {
        state_ = State::kUnavailable;

        {
            const auto* const revision = props::internal::revision.value;
            if (revision == nullptr) {
                blur::aviutl::logger::Warn(L"persistent cache revision is unavailable; disabling persistence");
                return Result::kFailed;
            }

            if (revision->value != props::internal::Revision{}.value) {
                blur::aviutl::logger::Debug(L"incompatible persistent cache; skipping restore");
                return Result::kNoCache;
            }
        }

        size_t count = 0uz;
        {
            size_t size = kCapacity;
            const auto& slots = props::internal::slots;

            if (const auto it = std::ranges::find_if_not(slots,
                                                         [](const auto& slot) noexcept {
                                                             return std::cmp_equal(slot.size, kSlotBytes) &&
                                                                    slot.value != nullptr;
                                                         });
                it != slots.end()) {
                if (it->size < 0 || std::cmp_greater_equal(it->size, kSlotBytes) ||
                    (it->size != 0 && it->value == nullptr) ||
                    !std::ranges::all_of(
                        std::next(it), slots.end(), [](const auto& slot) noexcept { return slot.size == 0; })) {
                    blur::aviutl::logger::Warn(L"invalid persistent cache layout; skipping restore");
                    return Result::kNoCache;
                }

                size = (static_cast<size_t>(std::distance(slots.begin(), it)) * kSlotBytes) +
                       static_cast<size_t>(it->size);
            }

            if (size % Bytes != 0uz) {
                blur::aviutl::logger::Warn(L"unexpected trailing data in persistent cache; skipping restore");
                return Result::kNoCache;
            }

            count = size / Bytes;
        }

        if (count == 0uz) {
            state_ = State::kReady;
            return Result::kNoCache;
        }

        Reader src(0uz);
        for (size_t i = 0uz; i < count; ++i) {
            src.Begin(Bytes);
            if (!std::invoke(decode, src, std::as_const(count)) || src.remaining_ != 0uz) {
                blur::aviutl::logger::Error(L"incomplete persistent cache read; aborting restore");
                return Result::kFailed;
            }
        }

        state_ = State::kReady;

        return Result::kOk;
    } catch (const std::exception& exception) {
        blur::aviutl::logger::Error(exception.what());
        return Result::kFailed;
    } catch (...) {
        blur::aviutl::logger::Error(L"unexpected exception while restoring persistent cache");
        return Result::kFailed;
    }

  private:
    State state_ = State::kUnavailable;
};
}  // namespace blur::object
