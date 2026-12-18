module blur.object:renderer;

import std.compat;

extern "C++" {
struct ID3D11Texture2D;
}

namespace blur::object::renderer {
using Float2x3 = std::array<std::array<float, 3uz>, 2uz>;

static_assert(sizeof(Float2x3) == sizeof(float) * 6uz);

struct Target {
    ID3D11Texture2D* image = nullptr;
    ID3D11Texture2D* map = nullptr;
    std::span<const Float2x3> trajectory;
};

struct alignas(16) Parameter {
    float transform[2uz][4uz] = {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}};
    float origin[2uz] = {0.0f, 0.0f};
    float texel[2uz] = {1.0f, 1.0f};
    float mix[2uz] = {0.0f, 1.0f};
    float falloff[2uz] = {0.0f, 0.0f};
    int32_t samples = 1;
    float map_inset = 0.0f;
    float alpha_mode = 0.0f;
    float seed = 0.0f;
};

class Context {
  public:
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
    Context(Context&&) = delete;
    Context& operator=(Context&&) = delete;

    ~Context() = default;

    [[nodiscard]] std::error_code Draw(const Target& target, const Parameter& param) const;

  private:
    explicit Context(ID3D11Texture2D* const dst) : dst_(dst) {}

    friend Context CreateContext(ID3D11Texture2D* dst);

    ID3D11Texture2D* dst_;
};

class FunctionRef {
  public:
    template <typename Fn>
        requires std::is_object_v<std::remove_reference_t<Fn>> &&
                     (!std::same_as<std::remove_cvref_t<Fn>, FunctionRef>) &&
                     std::same_as<std::remove_reference_t<Fn>, std::remove_cvref_t<Fn>> &&
                     std::convertible_to<std::invoke_result_t<Fn&, const Context&>, std::error_code>
    FunctionRef(Fn&& fn) noexcept  // NOLINT(*-explicit-constructor, cppcoreguidelines-missing-std-forward)
        : ptr_(std::addressof(fn)), invoke_([](void* ptr, const Context& ctx) -> std::error_code {
              return std::invoke(*static_cast<std::remove_reference_t<Fn>*>(ptr), ctx);
          }) {}

    [[nodiscard]] std::error_code operator()(const Context& ctx) const { return invoke_(ptr_, ctx); }

  private:
    void* ptr_;
    std::error_code (*invoke_)(void*, const Context&);
};

[[nodiscard]] std::error_code Render(ID3D11Texture2D* dst, FunctionRef callback);

void Reset();
}  // namespace blur::object::renderer
