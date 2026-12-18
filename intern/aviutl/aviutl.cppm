module;

#include <windows.h>

#include <cstdint>  // IWYU pragma: keep

#include <logger2.h>
#include <plugin2.h>

export module blur.aviutl;

import std;

import blur.string;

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
