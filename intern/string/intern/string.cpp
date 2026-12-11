module;

#include <windows.h>

module blur.string;

import std;

import blur.error;

namespace blur::string {
namespace {
[[nodiscard]] std::expected<utf16::String, std::error_code> Convert(const UINT code_page,
                                                                    const std::string_view str) noexcept try {
    if (str.empty()) {
        return {};
    }

    if (!std::in_range<int>(str.size())) {
        return std::unexpected(std::make_error_code(std::errc::value_too_large));
    }

    const int size_in = static_cast<int>(str.size());
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
    const int size_out = MultiByteToWideChar(code_page, MB_ERR_INVALID_CHARS, str.data(), size_in, nullptr, 0);

    if (size_out == 0) {
        return std::unexpected(std::error_code{static_cast<int>(GetLastError()), std::system_category()});
    }

    utf16::String result(size_out, L'\0');
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
    if (MultiByteToWideChar(code_page, MB_ERR_INVALID_CHARS, str.data(), size_in, result.data(), size_out) == 0) {
        return std::unexpected(std::error_code{static_cast<int>(GetLastError()), std::system_category()});
    }

    return result;
} catch (const std::bad_alloc&) {
    return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
} catch (const std::length_error&) {
    return std::unexpected(std::make_error_code(std::errc::value_too_large));
} catch (...) {
    return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
}

[[nodiscard]] std::expected<std::string, std::error_code> Convert(const UINT code_page, const utf16::View str) noexcept
    try {
    if (str.empty()) {
        return {};
    }

    if (!std::in_range<int>(str.size())) {
        return std::unexpected(std::make_error_code(std::errc::value_too_large));
    }

    const DWORD flags = code_page == CP_UTF8 ? WC_ERR_INVALID_CHARS : 0;
    const int size_in = static_cast<int>(str.size());
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
    const int size_out = WideCharToMultiByte(code_page, flags, str.data(), size_in, nullptr, 0, nullptr, nullptr);

    if (size_out == 0) {
        return std::unexpected(std::error_code{static_cast<int>(GetLastError()), std::system_category()});
    }

    std::string result(size_out, '\0');
    // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
    if (WideCharToMultiByte(code_page, flags, str.data(), size_in, result.data(), size_out, nullptr, nullptr) == 0) {
        return std::unexpected(std::error_code{static_cast<int>(GetLastError()), std::system_category()});
    }

    return result;
} catch (const std::bad_alloc&) {
    return std::unexpected(std::make_error_code(std::errc::not_enough_memory));
} catch (const std::length_error&) {
    return std::unexpected(std::make_error_code(std::errc::value_too_large));
} catch (...) {
    return std::unexpected(make_error_code(error::generic::Error::kUnexpectedException));
}
}  // namespace

std::expected<utf16::String, std::error_code> ToUtf16(const utf8::View str) noexcept { return Convert(CP_UTF8, str); }

std::expected<utf8::String, std::error_code> ToUtf8(const utf16::View str) noexcept { return Convert(CP_UTF8, str); }

namespace acp {
std::expected<utf16::String, std::error_code> ToUtf16(const View str) noexcept { return Convert(CP_ACP, str); }

std::expected<utf8::String, std::error_code> ToUtf8(const View str) noexcept {
    const auto u16 = ToUtf16(str);
    if (!u16.has_value()) {
        return std::unexpected(u16.error());
    }

    return blur::string::ToUtf8(*u16);
}
}  // namespace acp
}  // namespace blur::string
