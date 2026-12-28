#pragma once

#include <windows.h>

#include <cstdint>
#include <optional>
#include <vector>

#include <filter2.h>

#include "src/scene/intern/render.hpp"

namespace blur::scene {
static_assert(sizeof(PIXEL_RGBA) == sizeof(uint32_t));

struct Instance {
    struct Frame {
        Frame() noexcept = default;
        Frame(const Frame&) = delete;
        Frame& operator=(const Frame&) = delete;
        Frame(Frame&&) noexcept = default;
        Frame& operator=(Frame&&) noexcept = default;
        ~Frame() noexcept = default;

        std::optional<int> frame = std::nullopt;
        int section = -1;
        std::vector<PIXEL_RGBA> image;
    };

    renderer::ID id{};
    Frame prev;
    Frame curr;
};
}  // namespace blur::scene
