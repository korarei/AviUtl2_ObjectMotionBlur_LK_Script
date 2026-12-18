module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <filter2.h>

module blur.object:props;

import std;

namespace blur::object::props {
namespace shutter {
FILTER_ITEM_GROUP group(L"Shutter", true);
FILTER_ITEM_TRACK angle(L"Shutter::Angle", 180.0, 0.0, 720.0, 0.01);
FILTER_ITEM_TRACK phase(L"Shutter::Phase", -90.0, -360.0, 360.0, 0.01);
namespace falloff {
FILTER_ITEM_SEPARATOR separator(L"Shutter::Falloff");
namespace edge {
FILTER_ITEM_SELECT::ITEM items[] = {
    {L"Trailing", 0},
    {L"Leading", 1},
    {L"Symmetric", 2},
    {nullptr, -1},
};
FILTER_ITEM_SELECT control(L"Shutter::Falloff::Edge", 2, items);
const auto& value = control.value;
}  // namespace edge
FILTER_ITEM_TRACK amount(L"Shutter::Falloff::Amount", 2.0, 0.0, 100.0, 0.01);
}  // namespace falloff
}  // namespace shutter
namespace sampling {
FILTER_ITEM_GROUP group(L"Sampling", false);
namespace viewport {
FILTER_ITEM_SEPARATOR separator(L"Sampling::Viewport");
FILTER_ITEM_TRACK sample_limit(L"Sampling::Viewport::SampleLimit", 128.0, 2.0, 4096.0, 1.0);
}  // namespace viewport
namespace render {
FILTER_ITEM_SEPARATOR separator(L"Sampling::Render");
FILTER_ITEM_TRACK sample_limit(L"Sampling::Render::SampleLimit", 512.0, 2.0, 4096.0, 1.0);
}  // namespace render
}  // namespace sampling
namespace tint {
FILTER_ITEM_GROUP group(L"Tint", false);
namespace source {
FILTER_ITEM_SELECT::ITEM items[] = {
    {L"Image", 1},
    {L"Layer", 2},
    {L"Texture", 3},
    {nullptr, -1},
};
FILTER_ITEM_SELECT control(L"Tint::Source", 1, items);
const auto& value = control.value;
}  // namespace source
namespace image {
FILTER_ITEM_FILE file(
    L"Tint::Image::File", L"",
    L"Image Files (*.bmp;*.png;*.jpg;*.jpeg;*.tif;*.tiff;*.webp)\0*.bmp;*.png;*.jpg;*.jpeg;*.tif;*.tiff;*.webp\0\0");
}  // namespace image
namespace layer {
FILTER_ITEM_TRACK index(L"Tint::Layer::Index", 0, -200, 200, 1, L"---", 0.5);
}  // namespace layer
namespace texture {
FILTER_ITEM_STRING name(L"Tint::Texture::Name", L"");
}  // namespace texture
namespace visibility {
namespace image {
FILTER_ITEM_HIDE_RULE file(tint::image::file.name, source::control.name, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 1);
}  // namespace image
namespace layer {
FILTER_ITEM_HIDE_RULE index(tint::layer::index.name, source::control.name, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL,
                            2);
}  // namespace layer
namespace texture {
FILTER_ITEM_HIDE_RULE name(tint::texture::name.name, source::control.name, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL,
                           3);
}  // namespace texture
}  // namespace visibility
}  // namespace tint
namespace compositing {
FILTER_ITEM_GROUP group(L"Compositing", false);
FILTER_ITEM_TRACK mix(L"Compositing::Mix", 100.0, 0.0, 100.0, 0.01);
namespace alpha_mode {
FILTER_ITEM_SELECT::ITEM items[] = {
    {L"AlphaBlending", 0},
    {L"AlphaHashed", 1},
    {nullptr, -1},
};
FILTER_ITEM_SELECT control(L"Compositing::AlphaMode", 0, items);
const auto& value = control.value;
}  // namespace alpha_mode
}  // namespace compositing
FILTER_ITEM_GROUP additional_options(L"AdditionalOptions", false);
namespace extrapolation {
FILTER_ITEM_SELECT::ITEM items[] = {{L"None", 0}, {L"Linear", 1}, {L"Quadratic", 2}, {nullptr, -1}};
FILTER_ITEM_SELECT control(L"Extrapolation", 2, items);
const auto& value = control.value;
}  // namespace extrapolation
namespace layer_reference {
FILTER_ITEM_SELECT::ITEM items[] = {
    {L"Absolute", 0},
    {L"Relative", 1},
    {nullptr, -1},
};
FILTER_ITEM_SELECT control(L"LayerReference", 0, items);
const auto& value = control.value;
}  // namespace layer_reference
FILTER_ITEM_CHECK resize(L"Resize", true);
FILTER_ITEM_CHECK diagnostics(L"Diagnostics", false);
namespace internal {
struct Revision {
    static constexpr uint64_t kInvalid = 0u;

    uint64_t value = 3u;
};

FILTER_ITEM_DATA<Revision> revision(L"Internal::Revision");

auto slots = std::to_array<FILTER_ITEM_DATA<void>>({
    {L"Internal::PersistentData[0]"},
    {L"Internal::PersistentData[1]"},
    {L"Internal::PersistentData[2]"},
    {L"Internal::PersistentData[3]"},
    {L"Internal::PersistentData[4]"},
    {L"Internal::PersistentData[5]"},
    {L"Internal::PersistentData[6]"},
    {L"Internal::PersistentData[7]"},
    {L"Internal::PersistentData[8]"},
    {L"Internal::PersistentData[9]"},
});
}  // namespace internal

constinit auto layout = []<size_t... Is>(std::index_sequence<Is...>) noexcept {
    return std::to_array<void*>({
        &shutter::group,
        &shutter::angle,
        &shutter::phase,
        &shutter::falloff::separator,
        &shutter::falloff::edge::control,
        &shutter::falloff::amount,
        &sampling::group,
        &sampling::viewport::separator,
        &sampling::viewport::sample_limit,
        &sampling::render::separator,
        &sampling::render::sample_limit,
        &tint::group,
        &tint::source::control,
        &tint::image::file,
        &tint::layer::index,
        &tint::texture::name,
        &tint::visibility::image::file,
        &tint::visibility::layer::index,
        &tint::visibility::texture::name,
        &compositing::group,
        &compositing::mix,
        &compositing::alpha_mode::control,
        &additional_options,
        &extrapolation::control,
        &layer_reference::control,
        &resize,
        &diagnostics,
        &internal::revision,
        (&internal::slots[Is])...,
        nullptr,
    });
}(std::make_index_sequence<std::size(internal::slots)>{});
}  // namespace blur::object::props
