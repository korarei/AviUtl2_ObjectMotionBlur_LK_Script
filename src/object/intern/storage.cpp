module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <filter2.h>

module blur.object;

import :props;
import :storage;

namespace blur::object {
void Storage::Clear(const FILTER_PROC_VIDEO* const ctx) noexcept {
    for (auto& slot : props::internal::slots) {
        if (slot.size != 0) {
            ctx->set_filter_item_data_size(&slot, 0);
        }
    }
}

void Storage::Reset(const FILTER_PROC_VIDEO* const ctx) noexcept {
    Clear(ctx);

    if (auto* const revision = props::internal::revision.value; revision != nullptr) {
        *revision = props::internal::Revision{};
    }
}

}  // namespace blur::object
