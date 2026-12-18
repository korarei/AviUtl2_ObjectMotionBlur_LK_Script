#pragma once

#include <d3d11.h>

#include <array>
#include <concepts>
#include <cstdint>
#include <memory>
#include <system_error>
#include <type_traits>

namespace blur::scene::renderer {
enum class Error : uint8_t {
    kOpticalFlowUnavailable = 1u,
    kInvalidOpticalFlowCall,
    kFlowAlreadyConsumed,
    kIncompatibleOpticalFlowVersion,
    kOpticalFlowNotInitialized,
    kOpticalFlowInternalError,
    kOpticalFlowDirect3DFailed,
    kUnknownOpticalFlowException,
    kNoSupportedOutputGridSize,
    kRegisterOpticalFlowInputTextureFailed,
};

struct Sequence {
    std::array<ID3D11Texture2D*, 2uz> inputs{};
    ID3D11Texture2D* depth = nullptr;
};

struct ID {
    uint16_t w = 0u, h = 0u;
    int32_t preset = 0;

    constexpr bool operator==(const ID&) const noexcept = default;
    constexpr bool operator!=(const ID& other) const noexcept { return !(*this == other); }
};

static_assert(sizeof(ID) == sizeof(uint64_t));

struct Parameter {
    ID id{};
    bool should_use_temporal_hints = false;
    float scale = 1.0f;
    int32_t falloff_edge = 0;
    float falloff_amount = 0.0f;
    int32_t sample_limit = 1;
    float mix = 1.0f;
    int32_t view_mode = 0;
};

class Context {
  public:
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
    Context(Context&&) = delete;
    Context& operator=(Context&&) = delete;

    ~Context() = default;

    [[nodiscard]] std::error_code Draw(const Sequence& sequence, const Parameter& param) const;

  private:
    explicit Context(ID3D11Texture2D* const dst) : dst_(dst) {}

    friend Context CreateContext(ID3D11Texture2D* dst);

    ID3D11Texture2D* dst_;
};

class FunctionRef {
  public:
    template <typename Fn>
        requires std::convertible_to<std::invoke_result_t<Fn&, const Context&>, std::error_code> &&
                     (!std::same_as<std::remove_cvref_t<Fn>, FunctionRef>)
    FunctionRef(Fn&& fn) noexcept  // NOLINT(*-explicit-constructor, cppcoreguidelines-missing-std-forward)
        : ptr_(std::addressof(fn)), invoke_([](void* ptr, const Context& ctx) -> std::error_code {
              return (*static_cast<std::remove_reference_t<Fn>*>(ptr))(ctx);
          }) {}

    [[nodiscard]] std::error_code operator()(const Context& ctx) const { return invoke_(ptr_, ctx); }

  private:
    void* ptr_;
    std::error_code (*invoke_)(void*, const Context&);
};

std::error_code make_error_code(Error error) noexcept;

void Add(const ID& id);
void Remove(const ID& id);

[[nodiscard]] std::error_code Render(ID3D11Texture2D* dst, FunctionRef callback);

void Reset();
void Deinit();
}  // namespace blur::scene::renderer

template <>
struct std::is_error_code_enum<blur::scene::renderer::Error> : true_type {};
