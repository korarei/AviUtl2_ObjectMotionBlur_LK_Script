module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <filter2.h>

module blur.object;

import std;

import :props;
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
            case Error::kRevisionUnavailable:
                return "revision unavailable";
            case Error::kRevisionMismatch:
                return "revision mismatch";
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
            case Error::kCapacityExceeded:
                return "storage capacity exceeded";
            case Error::kCountMismatch:
                return "stored item count mismatch";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }

std::expected<size_t, std::error_code> Store::ComputeSize() noexcept {
    const auto& slots = props::internal::slots;

    for (size_t i = 0uz; i < slots.size(); ++i) {
        const auto& slot = slots[i];

        if (slot.size < 0 || std::cmp_greater(slot.size, kSlotBytes) || (slot.size != 0 && slot.value == nullptr)) {
            return std::unexpected(make_error_code(Error::kInvalidData));
        }

        if (std::cmp_equal(slot.size, kSlotBytes)) {
            continue;
        }

        for (size_t j = i + 1uz; j < slots.size(); ++j) {
            if (slots[j].size != 0) {
                return std::unexpected(make_error_code(Error::kInvalidData));
            }
        }

        return (i * kSlotBytes) + static_cast<size_t>(slot.size);
    }

    return kCapacity;
}

std::error_code Store::Clear(const FILTER_PROC_VIDEO* const ctx) noexcept {
    state_ = State::kDisabled;
    std::error_code ec{};

    for (auto& slot : props::internal::slots) {
        if (slot.size == 0) {
            continue;
        }

        ctx->set_filter_item_data_size(&slot, 0);
        if (slot.size != 0) {
            ec = make_error_code(Error::kClearFailed);
        }
    }

    if (ec != std::error_code{}) {
        if (auto* const revision = props::internal::revision.value; revision != nullptr) {
            revision->value = props::internal::Revision::kInvalid;
        }
    }

    return ec;
}
}  // namespace blur::object::storage
