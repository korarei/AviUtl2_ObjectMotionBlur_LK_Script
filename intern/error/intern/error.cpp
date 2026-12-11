module;

#include <windows.h>

module blur.error;

import std;

namespace blur::error::generic {
namespace {
class ErrorCategory final : public std::error_category {
  public:
    [[nodiscard]] const char* name() const noexcept override { return "blur.generic"; }

    [[nodiscard]] std::string message(const int condition) const override {
        // NOLINTNEXTLINE(readability-trivial-switch)
        switch (static_cast<Error>(condition)) {
            case Error::kUnexpectedException:
                return "unexpected exception";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }
}  // namespace blur::error::generic

namespace blur::error::direct3d {
namespace {
class ErrorCategory final : public std::error_category {
  public:
    [[nodiscard]] const char* name() const noexcept override { return "blur.direct3d"; }

    [[nodiscard]] std::string message(const int condition) const override {
        switch (static_cast<Error>(condition)) {
            case Error::kDeviceHung:
                return "device hung";
            case Error::kDeviceRemoved:
                return "device removed";
            case Error::kDeviceReset:
                return "device reset";
            case Error::kDriverError:
                return "driver error";
            case Error::kAccessDenied:
                return "access denied";
            case Error::kFileNotFound:
                return "file not found";
            case Error::kInvalidCall:
                return "invalid call";
            case Error::kInvalidDeferredMap:
                return "invalid deferred map";
            case Error::kNotFound:
                return "object not found";
            case Error::kStillDrawing:
                return "device still drawing";
            case Error::kTooManyStateObjects:
                return "too many state objects";
            case Error::kTooManyViewObjects:
                return "too many view objects";
            case Error::kUnsupported:
                return "unsupported";
            case Error::kWaitTimeout:
                return "wait timed out";
            case Error::kCreateBufferFailed:
                return "failed to create buffer";
            case Error::kCreateTexture2DFailed:
                return "failed to create texture 2d";
            case Error::kCreateRenderTargetViewFailed:
                return "failed to create render target view";
            case Error::kCreateShaderResourceViewFailed:
                return "failed to create shader resource view";
            case Error::kCreateUnorderedAccessViewFailed:
                return "failed to create unordered access view";
            case Error::kCreateVertexShaderFailed:
                return "failed to create vertex shader";
            case Error::kCreatePixelShaderFailed:
                return "failed to create pixel shader";
            case Error::kCreateComputeShaderFailed:
                return "failed to create compute shader";
            case Error::kCreateDepthStencilStateFailed:
                return "failed to create depth stencil state";
            case Error::kCreateSamplerStateFailed:
                return "failed to create sampler state";
            case Error::kMapBufferFailed:
                return "failed to map buffer";
        }

        return "unknown error";
    }
};

constinit const ErrorCategory kErrorCategory{};
}  // namespace

std::error_code make_error_code(const Error error) noexcept { return {static_cast<int>(error), kErrorCategory}; }

std::error_code ToErrorCode(const HRESULT result, const Error fallback) noexcept {
    if (SUCCEEDED(result)) {
        return {};
    }

    switch (result) {
        case E_ABORT:
            return std::make_error_code(std::errc::operation_canceled);
        case E_ACCESSDENIED:
            return std::make_error_code(std::errc::permission_denied);
        case E_INVALIDARG:
        case E_POINTER:
            return std::make_error_code(std::errc::invalid_argument);
        case E_NOINTERFACE:
        case E_NOTIMPL:
            return std::make_error_code(std::errc::not_supported);
        case E_OUTOFMEMORY:
            return std::make_error_code(std::errc::not_enough_memory);
        case DXGI_ERROR_DEVICE_HUNG:
            return Error::kDeviceHung;
        case DXGI_ERROR_DEVICE_REMOVED:
            return Error::kDeviceRemoved;
        case DXGI_ERROR_DEVICE_RESET:
            return Error::kDeviceReset;
        case DXGI_ERROR_DRIVER_INTERNAL_ERROR:
            return Error::kDriverError;
        case DXGI_ERROR_ACCESS_DENIED:
            return Error::kAccessDenied;
        case D3D11_ERROR_FILE_NOT_FOUND:
            return Error::kFileNotFound;
        case DXGI_ERROR_INVALID_CALL:
            return Error::kInvalidCall;
        case D3D11_ERROR_DEFERRED_CONTEXT_MAP_WITHOUT_INITIAL_DISCARD:
            return Error::kInvalidDeferredMap;
        case DXGI_ERROR_NOT_FOUND:
            return Error::kNotFound;
        case DXGI_ERROR_WAS_STILL_DRAWING:
            return Error::kStillDrawing;
        case D3D11_ERROR_TOO_MANY_UNIQUE_STATE_OBJECTS:
            return Error::kTooManyStateObjects;
        case D3D11_ERROR_TOO_MANY_UNIQUE_VIEW_OBJECTS:
            return Error::kTooManyViewObjects;
        case DXGI_ERROR_UNSUPPORTED:
            return Error::kUnsupported;
        case DXGI_ERROR_WAIT_TIMEOUT:
            return Error::kWaitTimeout;
        case E_FAIL:
        default:
            return fallback;
    }
}
}  // namespace blur::error::direct3d
