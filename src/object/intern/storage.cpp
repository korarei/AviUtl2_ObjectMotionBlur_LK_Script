module blur.object;

import std.compat;

import blur.aviutl;

import :storage;

namespace blur::object::storage {
namespace {
class ErrorCategory final : public std::error_category {
  public:
    [[nodiscard]] const char* name() const noexcept override { return "blur.object.storage"; }

    [[nodiscard]] std::string message(const int condition) const override {
        switch (static_cast<Error>(condition)) {
            case Error::kUnavailable:
                return "storage unavailable";
            case Error::kNoData:
                return "no data";
            case Error::kCapacityExceeded:
                return "storage capacity exceeded";
            case Error::kRevisionUnavailable:
                return "revision unavailable";
            case Error::kRevisionMismatch:
                return "revision mismatch";
            case Error::kSizeMismatch:
                return "stored size mismatch";
            case Error::kInvalidData:
                return "invalid data";
            case Error::kInvalidBuffer:
                return "invalid buffer";
            case Error::kResizeFailed:
                return "failed to resize storage";
            case Error::kReadFailed:
                return "failed to read data";
            case Error::kWriteFailed:
                return "failed to write data";
            case Error::kClearFailed:
                return "failed to clear data";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }

std::error_code Store::Clear(const FILTER_PROC_VIDEO* const ctx) noexcept {
    state_ = State::kDisabled;

    std::error_code ec{};
    {
        size_t i = 0uz;
        while (i < slots_.size() && slots_[i].size == 0) {
            ++i;
        }

        if (i == slots_.size()) {
            return {};
        }

        // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while)
        do {
            auto& slot = slots_[i];
            if (slot.size != 0) {
                ctx->set_filter_item_data_size(&slot, 0);
                if (slot.size != 0) {
                    ec = make_error_code(Error::kClearFailed);
                }
            }
        } while (++i < slots_.size());
    }

    if (ec != std::error_code{}) {
        if (auto* const revision = revision_.value; revision != nullptr) {
            revision->val = Revision::kInvalid;
        }
    }

    ctx->edit->set_edited_state();

    return ec;
}

std::expected<size_t, std::error_code> Store::ComputeSize() noexcept {
    for (size_t i = 0uz; i < slots_.size(); ++i) {
        const auto& slot = slots_[i];
        if (slot.size < 0 || std::cmp_greater(slot.size, kSlotBytes) || (slot.size != 0 && slot.value == nullptr)) {
            return std::unexpected(make_error_code(Error::kInvalidData));
        }

        if (std::cmp_equal(slot.size, kSlotBytes)) {
            continue;
        }

        for (size_t j = i + 1uz; j < slots_.size(); ++j) {
            if (slots_[j].size != 0) {
                return std::unexpected(make_error_code(Error::kInvalidData));
            }
        }

        return (i * kSlotBytes) + static_cast<size_t>(slot.size);
    }

    return kCapacity;
}

FILTER_ITEM_DATA<Store::Revision> Store::revision_(L"Internal::Revision");

std::array<FILTER_ITEM_DATA<void>, Store::kSlotCount> Store::slots_ = []<size_t... Is>(std::index_sequence<Is...>) {
    static constexpr auto names = [] consteval {
        constexpr std::wstring_view prefix = L"Internal::PersistentData[";
        constexpr size_t max_digits = std::numeric_limits<size_t>::digits10 + 1uz;

        std::array<std::array<wchar_t, prefix.size() + max_digits + 2uz>, sizeof...(Is)> result{};
        for (size_t i = 0uz; i < sizeof...(Is); ++i) {
            std::array<char, max_digits> num{};
            const auto* const ptr = std::to_chars(num.data(), std::to_address(num.end()), i).ptr;

            const auto dst = std::ranges::copy(prefix, result[i].begin()).out;
            *std::ranges::copy(num.data(), ptr, dst).out = L']';
        }

        return result;
    }();

    return std::array<FILTER_ITEM_DATA<void>, sizeof...(Is)>{
        FILTER_ITEM_DATA<void>(names[Is].data())...,
    };
}(std::make_index_sequence<Store::kSlotCount>{});
}  // namespace blur::object::storage
