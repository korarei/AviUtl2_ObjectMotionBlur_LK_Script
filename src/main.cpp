#include <windows.h>

#include <cstdint>  // IWYU pragma: keep

#include <logger2.h>
#include <plugin2.h>

#include "src/scene/scene.hpp"

import blur.aviutl;
import blur.object;

#ifndef PROJECT_VERSION
#define PROJECT_VERSION L"0.1.0"
#endif

#ifndef AVIUTL2_VERSION
#define AVIUTL2_VERSION 2000100u
#endif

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
