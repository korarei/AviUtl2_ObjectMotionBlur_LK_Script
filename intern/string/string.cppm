export module blur.string;

import std;

export namespace blur::string {
namespace utf8 {
using Char = char;
using String = std::string;
using View = std::string_view;
}  // namespace utf8

namespace utf16 {
using Char = wchar_t;
using String = std::wstring;
using View = std::wstring_view;
}  // namespace utf16

[[nodiscard]] std::expected<utf16::String, std::error_code> ToUtf16(utf8::View str) noexcept;
[[nodiscard]] std::expected<utf8::String, std::error_code> ToUtf8(utf16::View str) noexcept;

template <typename T>
    requires std::floating_point<T> && std::same_as<T, std::remove_cv_t<T>> &&
             requires(const char* first, const char* last, T& val) { std::from_chars(first, last, val); }
[[nodiscard]] std::expected<T, std::error_code> Parse(const utf8::View str) noexcept {
    if (str.empty()) {
        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    }

    T result{};

    const char* const last = std::to_address(str.end());
    const auto [ptr, ec] = std::from_chars(std::to_address(str.begin()), last, result);

    if (ec != std::errc{}) {
        return std::unexpected(std::make_error_code(ec));
    }

    if (ptr != last) {
        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    }

    return result;
}

template <typename T>
    requires std::integral<T> && std::same_as<T, std::remove_cv_t<T>> &&
             requires(const char* first, const char* last, T& val, int base) {
                 std::from_chars(first, last, val, base);
             }
[[nodiscard]] std::expected<T, std::error_code> Parse(const utf8::View str, const int base = 10) noexcept {
    if (str.empty() || base < 2 || base > 36) {
        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    }

    T result{};

    const char* const last = std::to_address(str.end());
    const auto [ptr, ec] = std::from_chars(std::to_address(str.begin()), last, result, base);

    if (ec != std::errc{}) {
        return std::unexpected(std::make_error_code(ec));
    }

    if (ptr != last) {
        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    }

    return result;
}

namespace acp {
using Char = char;
using String = std::string;
using View = std::string_view;

[[nodiscard]] std::expected<utf16::String, std::error_code> ToUtf16(View str) noexcept;
[[nodiscard]] std::expected<utf8::String, std::error_code> ToUtf8(View str) noexcept;
}  // namespace acp
}  // namespace blur::string
