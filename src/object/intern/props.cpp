module blur.object;

import std;

import blur.aviutl;

import :props;
import :storage;
import :types;

namespace blur::object::props {
namespace {
namespace controls {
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
}  // namespace edge

FILTER_ITEM_TRACK amount(L"Shutter::Falloff::Amount", 2.0, 0.0, 100.0, 0.01);
}  // namespace falloff
}  // namespace shutter

namespace sampling {
FILTER_ITEM_GROUP group(L"Sampling", false);

namespace viewport {
FILTER_ITEM_SEPARATOR separator(L"Sampling::Viewport");
FILTER_ITEM_TRACK sample_limit(L"Sampling::Viewport::SampleLimit", 128.0, 0.0, kMaxSamples<double>, 1.0, L"---");
}  // namespace viewport

namespace render {
FILTER_ITEM_SEPARATOR separator(L"Sampling::Render");
FILTER_ITEM_TRACK sample_limit(L"Sampling::Render::SampleLimit", 512.0, 1.0, kMaxSamples<double>, 1.0);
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
}  // namespace source

namespace image {
FILTER_ITEM_FILE file(
    L"Tint::Image::File", L"",
    L"Image Files (*.bmp;*.png;*.jpg;*.jpeg;*.tif;*.tiff;*.webp)\0*.bmp;*.png;*.jpg;*.jpeg;*.tif;*.tiff;*.webp\0\0");
}  // namespace image

namespace layer {
FILTER_ITEM_TRACK index(L"Tint::Layer::Index", 0.0, -200.0, 200.0, 1.0, L"---", 0.5);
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
}  // namespace alpha_mode
}  // namespace compositing

FILTER_ITEM_GROUP additional_options(L"AdditionalOptions", false);

namespace extrapolation {
FILTER_ITEM_SELECT::ITEM items[] = {{L"None", 0}, {L"Linear", 1}, {L"Quadratic", 2}, {nullptr, -1}};
FILTER_ITEM_SELECT control(L"Extrapolation", 2, items);
}  // namespace extrapolation

namespace layer_reference {
FILTER_ITEM_SELECT::ITEM items[] = {
    {L"Absolute", 0},
    {L"Relative", 1},
    {nullptr, -1},
};
FILTER_ITEM_SELECT control(L"LayerReference", 0, items);
}  // namespace layer_reference

FILTER_ITEM_CHECK resize(L"Resize", true);
FILTER_ITEM_CHECK diagnostics(L"Diagnostics", false);
}  // namespace controls
}  // namespace

namespace shutter {
constinit const double& angle = controls::shutter::angle.value;
constinit const double& phase = controls::shutter::phase.value;

namespace falloff {
constinit const int& edge = controls::shutter::falloff::edge::control.value;
constinit const double& amount = controls::shutter::falloff::amount.value;
}  // namespace falloff
}  // namespace shutter

namespace sampling {
namespace viewport {
constinit const double& sample_limit = controls::sampling::viewport::sample_limit.value;
}  // namespace viewport

namespace render {
constinit const double& sample_limit = controls::sampling::render::sample_limit.value;
}  // namespace render
}  // namespace sampling

namespace tint {
constinit const int& source = controls::tint::source::control.value;

namespace image {
constinit const wchar_t* const& file = controls::tint::image::file.value;
}  // namespace image

namespace layer {
constinit const double& index = controls::tint::layer::index.value;
}  // namespace layer
}  // namespace tint

namespace compositing {
constinit const double& mix = controls::compositing::mix.value;
constinit const int& alpha_mode = controls::compositing::alpha_mode::control.value;
}  // namespace compositing

constinit const int& layer_reference = controls::layer_reference::control.value;
constinit const bool& resize = controls::resize.value;
constinit const bool& diagnostics = controls::diagnostics.value;

void** Layout() noexcept {
    static constinit auto items = [] consteval {
        constexpr auto base = std::to_array<void*>({
            &controls::shutter::group,
            &controls::shutter::angle,
            &controls::shutter::phase,
            &controls::shutter::falloff::separator,
            &controls::shutter::falloff::edge::control,
            &controls::shutter::falloff::amount,

            &controls::sampling::group,
            &controls::sampling::viewport::separator,
            &controls::sampling::viewport::sample_limit,
            &controls::sampling::render::separator,
            &controls::sampling::render::sample_limit,

            &controls::tint::group,
            &controls::tint::source::control,
            &controls::tint::image::file,
            &controls::tint::layer::index,
            &controls::tint::texture::name,
            &controls::tint::visibility::image::file,
            &controls::tint::visibility::layer::index,
            &controls::tint::visibility::texture::name,

            &controls::compositing::group,
            &controls::compositing::mix,
            &controls::compositing::alpha_mode::control,

            &controls::additional_options,
            &controls::extrapolation::control,
            &controls::layer_reference::control,
            &controls::resize,
            &controls::diagnostics,
        });
        constexpr auto data = storage::Store::Props();

        std::array<void*, base.size() + data.size() + 1> result{};
        std::ranges::copy(data, std::ranges::copy(base, result.begin()).out);

        return result;
    }();

    return items.data();
}
}  // namespace blur::object::props
