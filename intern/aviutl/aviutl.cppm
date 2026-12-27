module;

#include <windows.h>

#include <cstddef>  // IWYU pragma: keep
#include <cstdint>  // IWYU pragma: keep

#include <filter2.h>
#include <logger2.h>
#include <plugin2.h>

export module blur.aviutl;

import std.compat;

import blur.string;

export {
    using ::CAMERA_MODE;
    using ::CAMERA_PARAM;
    using ::EDIT_HANDLE;
    using ::EDIT_SECTION;
    using ::EFFECT_HANDLE;
    using ::FILTER_ITEM_CHECK;
    using ::FILTER_ITEM_DATA;
    using ::FILTER_ITEM_FILE;
    using ::FILTER_ITEM_GROUP;
    using ::FILTER_ITEM_HIDE_RULE;
    using ::FILTER_ITEM_SELECT;
    using ::FILTER_ITEM_SEPARATOR;
    using ::FILTER_ITEM_STRING;
    using ::FILTER_ITEM_TRACK;
    using ::FILTER_PLUGIN_TABLE;
    using ::FILTER_PROC_VIDEO;
    using ::HOST_APP_TABLE;
    using ::LOG_HANDLE;
    using ::OBJECT_FLAG_TYPE;
    using ::OBJECT_IMAGE_PARAM;
    using ::PIXEL_RGBA;
}

export namespace blur::aviutl {
namespace logger {
void Init(LOG_HANDLE* handle) noexcept;
void Deinit() noexcept;

void Debug(const string::utf16::Char* msg) noexcept;
void Debug(const string::utf16::String& msg) noexcept;
void Debug(string::utf8::View msg) noexcept;
void Debug(const std::error_code& ec) noexcept;

void Info(const string::utf16::Char* msg) noexcept;
void Info(const string::utf16::String& msg) noexcept;
void Info(string::utf8::View msg) noexcept;
void Info(const std::error_code& ec) noexcept;

void Warn(const string::utf16::Char* msg) noexcept;
void Warn(const string::utf16::String& msg) noexcept;
void Warn(string::utf8::View msg) noexcept;
void Warn(const std::error_code& ec) noexcept;

void Error(const string::utf16::Char* msg) noexcept;
void Error(const string::utf16::String& msg) noexcept;
void Error(string::utf8::View msg) noexcept;
void Error(const std::error_code& ec) noexcept;
}  // namespace logger

namespace context {
enum class State : uint8_t {
    kIdle = 0u,
    kPlaying,
    kRendering,
};

void Init(EDIT_HANDLE* handle) noexcept;
void Deinit() noexcept;

[[nodiscard]] State GetState() noexcept;
}  // namespace context
}  // namespace blur::aviutl
