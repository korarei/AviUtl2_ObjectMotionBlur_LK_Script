module blur.object:props;

namespace blur::object::props {
namespace shutter {
extern const double& angle;
extern const double& phase;

namespace falloff {
extern const int& edge;
extern const double& amount;
}  // namespace falloff
}  // namespace shutter

namespace sampling {
namespace viewport {
extern const double& sample_limit;
}  // namespace viewport

namespace render {
extern const double& sample_limit;
}  // namespace render
}  // namespace sampling

namespace tint {
extern const int& source;

namespace image {
extern const wchar_t* const& file;
}  // namespace image

namespace layer {
extern const double& index;
}  // namespace layer
}  // namespace tint

namespace compositing {
extern const double& mix;
extern const int& alpha_mode;
}  // namespace compositing

extern const int& layer_reference;
extern const bool& resize;
extern const bool& diagnostics;

[[nodiscard]] void** Layout() noexcept;
}  // namespace blur::object::props
