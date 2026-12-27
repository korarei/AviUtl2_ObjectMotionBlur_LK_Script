#include <windows.h>

#include <cstdint>  // IWYU pragma: keep

#include <logger2.h>
#include <plugin2.h>

#include "src/scene/scene.hpp"

import std.compat;

import blur.aviutl;
import blur.object;

#ifndef PROJECT_VERSION
#define PROJECT_VERSION L"0.1.0"
#endif

#ifndef AVIUTL2_VERSION
#define AVIUTL2_VERSION 2000100u
#endif

static_assert(std::numeric_limits<unsigned char>::digits == 8);
static_assert(std::endian::native == std::endian::little);

static_assert(sizeof(bool) == 1uz);
static_assert(std::same_as<signed char, int8_t> && std::same_as<unsigned char, uint8_t>);
static_assert(sizeof(wchar_t) == 2uz && std::unsigned_integral<wchar_t>);

// NOLINTBEGIN(google-runtime-int)
static_assert(std::same_as<short, int16_t> && std::same_as<unsigned short, uint16_t>);
static_assert(std::same_as<int, int32_t> && std::same_as<unsigned int, uint32_t>);
static_assert(sizeof(long) == 4uz && sizeof(unsigned long) == 4uz);
static_assert(std::same_as<long long, int64_t> && std::same_as<unsigned long long, uint64_t>);
// NOLINTEND(google-runtime-int)

static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4uz);
static_assert(std::numeric_limits<double>::is_iec559 && sizeof(double) == 8uz);

static_assert(sizeof(void*) == 4uz || sizeof(void*) == 8uz);
static_assert(sizeof(size_t) == sizeof(void*) && sizeof(ptrdiff_t) == sizeof(void*));
static_assert(sizeof(uintptr_t) == sizeof(void*) && sizeof(intptr_t) == sizeof(void*));

static_assert(sizeof(DWORD) == 4uz && std::unsigned_integral<DWORD>);
static_assert(std::same_as<UINT, uint32_t>);
static_assert(sizeof(HRESULT) == 4uz && std::signed_integral<HRESULT>);
static_assert(std::same_as<WCHAR, wchar_t>);
static_assert(sizeof(ULONG_PTR) == sizeof(uintptr_t) && std::unsigned_integral<ULONG_PTR>);
static_assert(sizeof(SIZE_T) == sizeof(size_t) && std::unsigned_integral<SIZE_T>);

namespace {
constinit COMMON_PLUGIN_TABLE desc = {
    .name = L"MotionBlur_K Hub",
    .information = L"MotionBlur_K Hub v" PROJECT_VERSION L" by Korarei",
};
}  // namespace

extern "C" {
__declspec(dllexport) DWORD RequiredVersion() { return AVIUTL2_VERSION; }

__declspec(dllexport) void InitializeLogger(LOG_HANDLE* const handle) { blur::aviutl::logger::Init(handle); }

__declspec(dllexport) bool InitializePlugin(const DWORD version) { return version >= RequiredVersion(); }

__declspec(dllexport) void UninitializePlugin() {
    blur::scene::Unregister();
    blur::object::Unregister();

    blur::aviutl::context::Deinit();
    blur::aviutl::logger::Deinit();
}

__declspec(dllexport) COMMON_PLUGIN_TABLE* GetCommonPluginTable() { return &desc; }

__declspec(dllexport) void RegisterPlugin(HOST_APP_TABLE* const host) {
    blur::aviutl::context::Init(host->create_edit_handle());

    blur::object::Register(host);
    blur::scene::Register(host);
}
}
