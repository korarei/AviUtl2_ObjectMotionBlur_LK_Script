module;

#include <cassert>

#include <d3d11.h>
#include <wrl/client.h>

#include "shaders/blur.h"
#include "shaders/fullscreen.h"

module blur.object;

import std.compat;

import blur.error;

import :renderer;
import :types;

namespace blur::object::renderer {
static_assert(kMaxExtent<int> > 0 && kMaxExtent<int> <= D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION);

namespace {
using Microsoft::WRL::ComPtr;

using error::direct3d::Error;
using error::direct3d::ToErrorCode;

struct Resources {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11DepthStencilState> dss;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11Buffer> traj;
    ComPtr<ID3D11ShaderResourceView> traj_srv;
};

Resources resources;

[[nodiscard]] std::error_code Check(ID3D11Device* const device, const HRESULT hr, const Error fallback) noexcept {
    if (hr != DXGI_ERROR_DEVICE_REMOVED && hr != DXGI_ERROR_DEVICE_RESET && hr != DXGI_ERROR_DEVICE_HUNG) {
        return ToErrorCode(hr, fallback);
    }

    const HRESULT reason = device->GetDeviceRemovedReason();
    Reset();

    return FAILED(reason) ? ToErrorCode(reason, Error::kDeviceRemoved) : ToErrorCode(hr, fallback);
}

[[nodiscard]] std::error_code Init(ComPtr<ID3D11Device> device) {
    Resources next;
    device->GetImmediateContext(&next.ctx);

    {
        D3D11_DEPTH_STENCIL_DESC desc{};
        desc.DepthFunc = D3D11_COMPARISON_ALWAYS;
        desc.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
        desc.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
        desc.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
        desc.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
        desc.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
        desc.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        desc.BackFace = desc.FrontFace;

        if (const HRESULT hr = device->CreateDepthStencilState(&desc, &next.dss); FAILED(hr)) {
            return Check(device.Get(), hr, Error::kCreateDepthStencilStateFailed);
        }
    }

    if (const HRESULT hr = device->CreateVertexShader(g_fullscreen, sizeof(g_fullscreen), nullptr, &next.vs);
        FAILED(hr)) {
        return Check(device.Get(), hr, Error::kCreateVertexShaderFailed);
    }

    if (const HRESULT hr = device->CreatePixelShader(g_blur, sizeof(g_blur), nullptr, &next.ps); FAILED(hr)) {
        return Check(device.Get(), hr, Error::kCreatePixelShaderFailed);
    }

    {
        D3D11_SAMPLER_DESC desc{};
        desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        desc.AddressU = D3D11_TEXTURE_ADDRESS_BORDER;
        desc.AddressV = D3D11_TEXTURE_ADDRESS_BORDER;
        desc.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
        desc.MaxAnisotropy = 1;
        desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        desc.MaxLOD = D3D11_FLOAT32_MAX;

        if (const HRESULT hr = device->CreateSamplerState(&desc, &next.sampler); FAILED(hr)) {
            return Check(device.Get(), hr, Error::kCreateSamplerStateFailed);
        }
    }

    {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = sizeof(Param);
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

        if (const HRESULT hr = device->CreateBuffer(&desc, nullptr, &next.cb); FAILED(hr)) {
            return Check(device.Get(), hr, Error::kCreateBufferFailed);
        }
    }

    {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = kMaxSamples<UINT> * static_cast<UINT>(sizeof(Float2x3));
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

        if (const HRESULT hr = device->CreateBuffer(&desc, nullptr, &next.traj); FAILED(hr)) {
            return Check(device.Get(), hr, Error::kCreateBufferFailed);
        }
    }

    {
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = DXGI_FORMAT_R32G32_FLOAT;
        view.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        view.Buffer.NumElements = 3u * kMaxSamples<UINT>;

        if (const HRESULT hr = device->CreateShaderResourceView(next.traj.Get(), &view, &next.traj_srv); FAILED(hr)) {
            return Check(device.Get(), hr, Error::kCreateShaderResourceViewFailed);
        }
    }

    next.device = std::move(device);
    resources = std::move(next);

    return {};
}

[[nodiscard]] std::expected<void*, std::error_code> MapBuffer(ID3D11Buffer* const buffer) {
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (const HRESULT hr = resources.ctx->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped); FAILED(hr)) {
        return std::unexpected(Check(resources.device.Get(), hr, Error::kMapBufferFailed));
    }

    return mapped.pData;
}
}  // namespace

Pass::Mapping::~Mapping() {
    if (!data_.empty()) {
        resources.ctx->Unmap(resources.traj.Get(), 0);
    }
}

std::error_code Pass::Update(ID3D11Texture2D* const tex) {
    ComPtr<ID3D11Device> device;
    tex->GetDevice(&device);
    if (resources.device == device) {
        return {};
    }

    return Init(std::move(device));
}

std::expected<Pass::Mapping, std::error_code> Pass::Map(const int samples) {
    static_assert(std::is_trivially_default_constructible_v<Float2x3> && std::is_trivially_destructible_v<Float2x3>);
    assert(samples > 0 && samples <= kMaxSamples<int>);

    const auto mapped = MapBuffer(resources.traj.Get());
    if (!mapped) {
        return std::unexpected(mapped.error());
    }

    const auto count = static_cast<size_t>(samples);
    auto* const data = ::new (*mapped) Float2x3[count];

    return Mapping{std::span{data, count}};
}

std::error_code Pass::Draw(const Target& target, const Input& input, const Param& param) {
    auto* const ctx = resources.ctx.Get();

    {
        const auto mapped = MapBuffer(resources.cb.Get());
        if (!mapped) {
            return mapped.error();
        }

        std::memcpy(*mapped, &param, sizeof(param));
        ctx->Unmap(resources.cb.Get(), 0);
    }

    ComPtr<ID3D11ShaderResourceView> img_srv;
    ComPtr<ID3D11ShaderResourceView> map_srv;
    ComPtr<ID3D11RenderTargetView> rtv;
    {
        auto* const device = resources.device.Get();
        if (const HRESULT hr = device->CreateShaderResourceView(input.img, nullptr, &img_srv); FAILED(hr)) {
            return Check(device, hr, Error::kCreateShaderResourceViewFailed);
        }

        if (const HRESULT hr = device->CreateShaderResourceView(input.map, nullptr, &map_srv); FAILED(hr)) {
            return Check(device, hr, Error::kCreateShaderResourceViewFailed);
        }

        if (const HRESULT hr = device->CreateRenderTargetView(target.tex, nullptr, &rtv); FAILED(hr)) {
            return Check(device, hr, Error::kCreateRenderTargetViewFailed);
        }
    }

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ctx->VSSetShader(resources.vs.Get(), nullptr, 0);
    ctx->HSSetShader(nullptr, nullptr, 0);
    ctx->DSSetShader(nullptr, nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);

    {
        D3D11_VIEWPORT vp{};
        vp.Width = target.w;
        vp.Height = target.h;
        vp.MaxDepth = 1.0f;

        ctx->RSSetState(nullptr);
        ctx->RSSetViewports(1, &vp);
    }

    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
    ctx->OMSetDepthStencilState(resources.dss.Get(), 0);
    ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);

    ID3D11ShaderResourceView* const srvs[] = {img_srv.Get(), map_srv.Get(), resources.traj_srv.Get()};
    ctx->PSSetShader(resources.ps.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, resources.cb.GetAddressOf());
    ctx->PSSetShaderResources(0, 3, srvs);
    ctx->PSSetSamplers(0, 1, resources.sampler.GetAddressOf());

    ctx->Draw(3, 0);

    static constexpr ID3D11ShaderResourceView* null_srvs[3]{};
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
    ctx->PSSetShaderResources(0, 3, null_srvs);

    return {};
}

void Reset() { resources = {}; }
}  // namespace blur::object::renderer
