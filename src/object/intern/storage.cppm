module blur.object:storage;

import std.compat;

import blur.aviutl;

namespace blur::object::storage {
enum class Error : uint8_t {
    kUnavailable = 1u,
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
    kSizeMismatch,
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;

class Store {
  private:
    template <typename Byte>
        requires std::same_as<std::remove_const_t<Byte>, std::byte>
    class Cursor;

    template <typename Fn, typename C>
    static constexpr bool kIsProcessor = requires(const Fn& fn, C& cursor) {
        { std::invoke(fn, cursor) } noexcept -> std::same_as<std::error_code>;
    };

    static constexpr size_t kSlotCount = 10uz;
    static constexpr size_t kSlotBytes = 16000uz;
    static constexpr size_t kCapacity = kSlotBytes * kSlotCount;

  public:
    using Reader = Cursor<const std::byte>;
    using Writer = Cursor<std::byte>;

    [[nodiscard]] static constexpr std::array<void*, kSlotCount + 1uz> Props() noexcept {
        std::array<void*, kSlotCount + 1uz> props{};
        props[0] = &revision_;

        for (size_t i = 0uz; i < kSlotCount; ++i) {
            props[i + 1uz] = &slots_[i];
        }

        return props;
    }

    [[nodiscard]] std::error_code Clear(const FILTER_PROC_VIDEO* ctx) noexcept;

    template <typename Fn>
    [[nodiscard]] std::error_code Rebuild(size_t size, const FILTER_PROC_VIDEO* ctx, const Fn& fill) noexcept
        requires kIsProcessor<Fn, Writer>;

    template <size_t Bytes, typename Fn>
    [[nodiscard]] std::error_code Write(size_t offset, const FILTER_PROC_VIDEO* ctx, const Fn& encode) noexcept
        requires(Bytes > 0uz && Bytes <= kCapacity) && kIsProcessor<Fn, Writer>;

    template <typename Fn>
    [[nodiscard]] std::error_code Restore(size_t expected, const Fn& decode) noexcept
        requires kIsProcessor<Fn, Reader>;

  private:
    struct Revision {
        static constexpr uint64_t kInvalid = 0u;

        uint64_t val = 3u;
    };

    enum class State : uint8_t {
        kDisabled = 0u,
        kEnabled,
    };

    [[nodiscard]] static std::expected<size_t, std::error_code> ComputeSize() noexcept;

    static FILTER_ITEM_DATA<Revision> revision_;
    static std::array<FILTER_ITEM_DATA<void>, kSlotCount> slots_;

    State state_ = State::kDisabled;
};

template <typename Byte>
    requires std::same_as<std::remove_const_t<Byte>, std::byte>
class Store::Cursor {
  private:
    using Buffer = std::conditional_t<std::is_const_v<Byte>, std::byte, const std::byte>;

  public:
    Cursor(const Cursor&) noexcept = delete;
    Cursor& operator=(const Cursor&) noexcept = delete;

    Cursor(Cursor&&) noexcept = delete;
    Cursor& operator=(Cursor&&) noexcept = delete;

    template <size_t Bytes, typename Fn>
        requires(Bytes > 0uz && Bytes <= kCapacity) && std::same_as<Byte, std::byte> && kIsProcessor<Fn, Cursor>
    [[nodiscard]] static std::expected<std::array<std::byte, Bytes>, std::error_code> Encode(
        const Fn& encode) noexcept {
        std::array<std::byte, Bytes> buf{};
        Cursor dst{std::span<std::byte>{buf}};
        if (const auto ec = dst.Process(Bytes, encode); ec != std::error_code{}) {
            return std::unexpected(ec);
        }

        return buf;
    }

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

        if (!std::cmp_equal(slots_[idx_].size, kSlotBytes)) {
            return false;
        }

        auto rest = buf.subspan(bytes_.size());

        if (!bytes_.empty()) {
            Copy(buf.first(bytes_.size()));
        }

        while (!rest.empty()) {
            if (idx_ + 1uz >= slots_.size()) {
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

        if (bytes_.empty() || !std::cmp_equal(slots_[idx_].size, kSlotBytes)) {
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

    template <typename Fn>
        requires kIsProcessor<Fn, Cursor>
    [[nodiscard]] std::error_code Process(const size_t size, const Fn& fn) noexcept {
        remaining_ = size;

        if (const auto ec = std::invoke(fn, *this); ec != std::error_code{}) {
            return ec;
        }

        return remaining_ == 0uz ? std::error_code{} : make_error_code(Error::kInvalidData);
    }

    [[nodiscard]] static std::span<Byte> Load(const size_t idx) noexcept {
        const auto& slot = slots_[idx];
        if (slot.value == nullptr || slot.size <= 0 || std::cmp_greater(slot.size, kSlotBytes)) {
            return {};
        }

        return {static_cast<Byte*>(slot.value), static_cast<size_t>(slot.size)};
    }

    size_t idx_;
    std::span<Byte> bytes_;
    size_t remaining_ = 0uz;
};

template <typename Fn>
std::error_code Store::Rebuild(const size_t size, const FILTER_PROC_VIDEO* const ctx, const Fn& fill) noexcept
    requires kIsProcessor<Fn, Writer>
{
    if (size == 0uz) {
        return Clear(ctx);
    }

    state_ = State::kDisabled;

    if (size > kCapacity) {
        if (const auto ec = Clear(ctx); ec != std::error_code{}) {
            return ec;
        }

        return make_error_code(Error::kCapacityExceeded);
    }

    auto* const revision = revision_.value;
    if (revision == nullptr) {
        return make_error_code(Error::kRevisionUnavailable);
    }

    if (revision->val != Revision::kInvalid) {
        revision->val = Revision::kInvalid;
        ctx->edit->set_edited_state();
    }

    for (size_t remaining = size; auto& slot : slots_) {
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

    {
        Writer dst(0uz);
        if (const auto ec = dst.Process(size, fill); ec != std::error_code{}) {
            const auto clear = Clear(ctx);
            return clear != std::error_code{} ? clear : ec;
        }
    }

    *revision = Revision{};
    state_ = State::kEnabled;
    ctx->edit->set_edited_state();

    return {};
}

template <size_t Bytes, typename Fn>
std::error_code Store::Write(const size_t offset, const FILTER_PROC_VIDEO* const ctx, const Fn& encode) noexcept
    requires(Bytes > 0uz && Bytes <= kCapacity) && kIsProcessor<Fn, Writer>
{
    if (state_ == State::kDisabled) {
        return make_error_code(Error::kUnavailable);
    }

    if (offset > kCapacity - Bytes) {
        return std::make_error_code(std::errc::result_out_of_range);
    }

    {
        Writer dst(offset);
        if (!dst.CanTransfer(Bytes)) {
            state_ = State::kDisabled;
            return make_error_code(Error::kInvalidBuffer);
        }

        if (const auto ec = dst.Process(Bytes, encode); ec != std::error_code{}) {
            const auto clear = Clear(ctx);
            return clear != std::error_code{} ? clear : ec;
        }
    }

    ctx->edit->set_edited_state();

    return {};
}

template <typename Fn>
std::error_code Store::Restore(const size_t expected, const Fn& decode) noexcept
    requires kIsProcessor<Fn, Reader>
{
    state_ = State::kDisabled;

    {
        const auto* const revision = revision_.value;
        if (revision == nullptr) {
            return make_error_code(Error::kRevisionUnavailable);
        }

        if (revision->val != Revision{}.val) {
            return make_error_code(Error::kRevisionMismatch);
        }
    }

    {
        const auto size = ComputeSize();
        if (!size.has_value()) {
            return size.error();
        }

        if (*size == 0uz) {
            return make_error_code(Error::kNoData);
        }

        if (*size != expected) {
            return make_error_code(Error::kSizeMismatch);
        }
    }

    {
        Reader src(0uz);
        if (const auto ec = src.Process(expected, decode); ec != std::error_code{}) {
            return ec;
        }
    }

    state_ = State::kEnabled;

    return {};
}

using Reader = Store::Reader;
using Writer = Store::Writer;
}  // namespace blur::object::storage

template <>
struct std::is_error_code_enum<blur::object::storage::Error> : std::true_type {};
