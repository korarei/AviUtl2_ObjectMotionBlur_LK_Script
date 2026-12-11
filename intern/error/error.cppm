module;

#include <windows.h>

#include <cstdint>  // IWYU pragma: keep

export module blur.error;

import std;

export namespace blur::error::generic {
enum class Error : uint8_t {
    kUnexpectedException = 1u,
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;
}  // namespace blur::error::generic

export template <>
struct std::is_error_code_enum<blur::error::generic::Error> : std::true_type {};

export namespace blur::error::direct3d {
enum class Error : uint8_t {
    kDeviceHung = 1u,
    kDeviceRemoved,
    kDeviceReset,
    kDriverError,
    kAccessDenied,
    kFileNotFound,
    kInvalidCall,
    kInvalidDeferredMap,
    kNotFound,
    kStillDrawing,
    kTooManyStateObjects,
    kTooManyViewObjects,
    kUnsupported,
    kWaitTimeout,
    kCreateBufferFailed,
    kCreateTexture2DFailed,
    kCreateRenderTargetViewFailed,
    kCreateShaderResourceViewFailed,
    kCreateUnorderedAccessViewFailed,
    kCreateVertexShaderFailed,
    kCreatePixelShaderFailed,
    kCreateComputeShaderFailed,
    kCreateDepthStencilStateFailed,
    kCreateSamplerStateFailed,
    kMapBufferFailed,
};

[[nodiscard]] std::error_code make_error_code(Error error) noexcept;

[[nodiscard]] std::error_code ToErrorCode(HRESULT result, Error fallback) noexcept;
}  // namespace blur::error::direct3d

export template <>
struct std::is_error_code_enum<blur::error::direct3d::Error> : std::true_type {};
