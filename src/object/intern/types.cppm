module blur.object:types;

import std.compat;

namespace blur::object {
using Float2x3 = std::array<float, 6>;

static_assert(sizeof(Float2x3) == sizeof(float) * 6);

template <typename T = int>
    requires std::same_as<T, int> || std::same_as<T, unsigned int> || std::same_as<T, float> || std::same_as<T, double>
inline constexpr T kMaxSamples = static_cast<T>(4096);
}  // namespace blur::object
