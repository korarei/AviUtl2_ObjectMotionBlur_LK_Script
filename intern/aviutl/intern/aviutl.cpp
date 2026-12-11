module;

#include <windows.h>

#include <cstdint>  // IWYU pragma: keep

#include <logger2.h>
#include <plugin2.h>

module blur.aviutl;

import std;

import blur.string;

namespace blur::aviutl {
namespace logger {
namespace {
class Logger {
  private:
    using LogFn = void (*)(LOG_HANDLE*, LPCWSTR);

  public:
    constexpr Logger() noexcept = default;

    void Init(LOG_HANDLE* const handle) noexcept {
        if (handle == nullptr) {
            Deinit();
            return;
        }

        handle_ = handle;
        dispatch_ = {
            .log = handle->log != nullptr ? handle->log : &IgnoreLog,
            .info = handle->info != nullptr ? handle->info : &IgnoreLog,
            .warn = handle->warn != nullptr ? handle->warn : &IgnoreLog,
            .error = handle->error != nullptr ? handle->error : &IgnoreLog,
            .verbose = handle->verbose != nullptr ? handle->verbose : &IgnoreLog,
        };
    }

    void Deinit() noexcept {
        handle_ = nullptr;
        dispatch_ = kDefaultDispatch;
    }

    void Write(LogFn LOG_HANDLE::* const member, const string::utf16::Char* const msg) const noexcept {
        if (msg == nullptr) {
            (dispatch_.*member)(handle_, L"unable to log message: null pointer");
            return;
        }

        (dispatch_.*member)(handle_, msg);
    }

    void Write(LogFn LOG_HANDLE::* const member, const string::utf16::String& msg) const noexcept {
        Write(member, msg.c_str());
    }

    void Write(LogFn LOG_HANDLE::* const member, const string::utf8::View msg) const noexcept {
        try {
            if (const auto u16 = string::ToUtf16(msg); u16.has_value()) {
                Write(member, *u16);
            } else {
                Write(member, L"unable to log message: failed to convert 'utf-8' to 'utf-16 le'");
            }
        } catch (...) {
            Write(member, L"unable to log message: unexpected exception");
        }
    }

    void Write(LogFn LOG_HANDLE::* const member, const std::error_code& ec) const noexcept {
        try {
            const auto msg = ec.value() < 0
                                 ? std::format("{} (0x{:08X}): {}", ec.category().name(),
                                               static_cast<uint32_t>(ec.value()), ec.message())
                                 : std::format("{} ({}): {}", ec.category().name(), ec.value(), ec.message());
            if (const auto u16 = string::ToUtf16(msg); u16.has_value()) {
                Write(member, *u16);
            } else {
                Write(member, L"unable to log error_code: failed to convert 'acp' to 'utf-16 le'");
            }
        } catch (...) {
            Write(member, L"unable to log error_code: unexpected exception");
        }
    }

  private:
    static void IgnoreLog([[maybe_unused]] LOG_HANDLE* const handle, [[maybe_unused]] const LPCWSTR msg) noexcept {}

    static constexpr LOG_HANDLE kDefaultDispatch{
        .log = &IgnoreLog,
        .info = &IgnoreLog,
        .warn = &IgnoreLog,
        .error = &IgnoreLog,
        .verbose = &IgnoreLog,
    };

    LOG_HANDLE dispatch_ = kDefaultDispatch;
    LOG_HANDLE* handle_ = nullptr;
};

constinit Logger instance{};
}  // namespace

void Init(LOG_HANDLE* const handle) noexcept { instance.Init(handle); }

void Deinit() noexcept { instance.Deinit(); }

void Debug(const string::utf16::Char* const msg) noexcept { instance.Write(&LOG_HANDLE::verbose, msg); }
void Debug(const string::utf16::String& msg) noexcept { instance.Write(&LOG_HANDLE::verbose, msg); }
void Debug(const string::utf8::View msg) noexcept { instance.Write(&LOG_HANDLE::verbose, msg); }
void Debug(const std::error_code& ec) noexcept { instance.Write(&LOG_HANDLE::verbose, ec); }

void Info(const string::utf16::Char* const msg) noexcept { instance.Write(&LOG_HANDLE::info, msg); }
void Info(const string::utf16::String& msg) noexcept { instance.Write(&LOG_HANDLE::info, msg); }
void Info(const string::utf8::View msg) noexcept { instance.Write(&LOG_HANDLE::info, msg); }
void Info(const std::error_code& ec) noexcept { instance.Write(&LOG_HANDLE::info, ec); }

void Warn(const string::utf16::Char* const msg) noexcept { instance.Write(&LOG_HANDLE::warn, msg); }
void Warn(const string::utf16::String& msg) noexcept { instance.Write(&LOG_HANDLE::warn, msg); }
void Warn(const string::utf8::View msg) noexcept { instance.Write(&LOG_HANDLE::warn, msg); }
void Warn(const std::error_code& ec) noexcept { instance.Write(&LOG_HANDLE::warn, ec); }

void Error(const string::utf16::Char* const msg) noexcept { instance.Write(&LOG_HANDLE::error, msg); }
void Error(const string::utf16::String& msg) noexcept { instance.Write(&LOG_HANDLE::error, msg); }
void Error(const string::utf8::View msg) noexcept { instance.Write(&LOG_HANDLE::error, msg); }
void Error(const std::error_code& ec) noexcept { instance.Write(&LOG_HANDLE::error, ec); }
}  // namespace logger

namespace context {
namespace {
class Context {
  private:
    static int GetDefaultState() noexcept { return EDIT_HANDLE::EDIT_STATE_EDIT; }

  public:
    constexpr Context() noexcept = default;

    void Init(EDIT_HANDLE* const handle) noexcept {
        get_edit_state_ =
            handle != nullptr && handle->get_edit_state != nullptr ? handle->get_edit_state : &GetDefaultState;
    }

    void Deinit() noexcept { get_edit_state_ = &GetDefaultState; }

    [[nodiscard]] State GetState() const noexcept {
        switch (get_edit_state_()) {
            case EDIT_HANDLE::EDIT_STATE_EDIT:
                return State::kIdle;
            case EDIT_HANDLE::EDIT_STATE_PLAY:
                return State::kPlaying;
            case EDIT_HANDLE::EDIT_STATE_SAVE:
                return State::kRendering;
            default:
                return State::kIdle;
        }
    }

  private:
    decltype(EDIT_HANDLE::get_edit_state) get_edit_state_ = &GetDefaultState;
};

constinit Context instance{};
}  // namespace

void Init(EDIT_HANDLE* const handle) noexcept { instance.Init(handle); }

void Deinit() noexcept { instance.Deinit(); }

State GetState() noexcept { return instance.GetState(); }
}  // namespace context
}  // namespace blur::aviutl
