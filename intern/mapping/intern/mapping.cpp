module;

#include <combaseapi.h>
#include <windows.h>

module blur.mapping;

import std.compat;

namespace blur::mapping {
namespace {
using Handle = std::unique_ptr<void, decltype([](HANDLE handle) noexcept { CloseHandle(handle); })>;

[[nodiscard]] std::error_code GetLastErrorCode() noexcept {
    return {static_cast<int>(GetLastError()), std::system_category()};
}

[[nodiscard]] int FilterException(const EXCEPTION_RECORD& record, const std::byte* const data,
                                  const size_t size) noexcept {
    if (record.ExceptionCode != EXCEPTION_IN_PAGE_ERROR || record.NumberParameters < 2u) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const auto addr = record.ExceptionInformation[1];
    const auto base = std::bit_cast<uintptr_t>(data);
    return addr >= base && (addr - base) < size ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

[[nodiscard]] std::expected<Handle, std::error_code> CreateTempFile() noexcept {
    constexpr size_t max_attempts = 4uz;
    constexpr size_t dir_capacity = MAX_PATH + 1uz;
    constexpr size_t guid_len = std::wstring_view{L"00000000-0000-0000-0000-000000000000"}.size();
    constexpr std::wstring_view prefix = L"au-mb";
    constexpr std::wstring_view suffix = L".tmp";
    constexpr size_t capacity = (dir_capacity - 1uz) + prefix.size() + 1uz + guid_len + suffix.size() + 1uz;

    static auto* const get_temp_path = [] noexcept {
        auto* const kernel = GetModuleHandleW(L"kernel32.dll");
        if (kernel == nullptr) {
            return &GetTempPathW;
        }

        auto* const proc = GetProcAddress(kernel, "GetTempPath2W");
        return proc != nullptr ? std::bit_cast<decltype(&GetTempPathW)>(proc) : &GetTempPathW;
    }();

    std::array<wchar_t, capacity> path{};
    const auto len = get_temp_path(static_cast<DWORD>(dir_capacity), path.data());
    if (len == 0u) {
        return std::unexpected(GetLastErrorCode());
    }

    if (len >= dir_capacity) {
        return std::unexpected(std::make_error_code(std::errc::filename_too_long));
    }

    const auto name = std::span{path}.subspan(len);
    std::ranges::copy(prefix, name.begin());
    const auto guid_dst = name.subspan<prefix.size()>();

    for (size_t attempt = 0uz; attempt < max_attempts; ++attempt) {
        GUID guid{};
        if (const auto hr = CoCreateGuid(&guid); FAILED(hr)) {
            return std::unexpected(std::error_code{static_cast<int>(hr), std::system_category()});
        }

        if (StringFromGUID2(guid, guid_dst.data(), static_cast<int>(guid_dst.size())) == 0) {
            return std::unexpected(std::make_error_code(std::errc::no_buffer_space));
        }

        guid_dst.front() = L'-';
        *std::ranges::copy(suffix, guid_dst.subspan<1uz + guid_len>().begin()).out = L'\0';

        auto* const file = CreateFileW(path.data(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            return Handle{file};
        }

        const auto err = GetLastError();
        if (err != static_cast<DWORD>(ERROR_FILE_EXISTS)) {
            return std::unexpected(std::error_code{static_cast<int>(err), std::system_category()});
        }
    }

    return std::unexpected(std::error_code{static_cast<int>(ERROR_FILE_EXISTS), std::system_category()});
}
}  // namespace

std::expected<File, std::error_code> File::Create(const size_t size) noexcept {
    if (size == 0uz || !std::in_range<int64_t>(size)) {
        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    }

    Handle mapping;
    {
        const auto file = CreateTempFile();
        if (!file.has_value()) {
            return std::unexpected(file.error());
        }

        const uint64_t bytes = size;
        mapping.reset(CreateFileMappingW(file->get(), nullptr, PAGE_READWRITE, static_cast<DWORD>(bytes >> 32u),
                                         static_cast<DWORD>(bytes), nullptr));
        if (mapping == nullptr) {
            return std::unexpected(GetLastErrorCode());
        }
    }

    auto* const data = MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, size);
    if (data == nullptr) {
        return std::unexpected(GetLastErrorCode());
    }

    return File{::new (data) std::byte[size], size};
}

void File::Unmap::operator()(std::byte* const data) const noexcept { UnmapViewOfFile(data); }

bool File::TryInvoke(const void* const arg, Operation op) const noexcept {
    __try {
        op(arg);
    } __except (FilterException(*GetExceptionInformation()->ExceptionRecord, data_.get(), size())) {
        return false;
    }

    return true;
}
}  // namespace blur::mapping
