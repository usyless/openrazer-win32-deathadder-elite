#pragma once

#include <da_elite_version.h>

#include <usylibpp/usylibpp.hpp>

#include <windows.h>
#include <wil/resource.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

namespace da_elite {

namespace fs = std::filesystem;

using ulp::str::FixedBasicString;
using ulp::str::FixedString;
using ulp::str::FixedWString;
using ulp::str::append_to;
using ulp::str::concat_to;
using ulp::str::concat_utf8;
using ulp::str::concat_wide;
using ulp::str::contains_ascii_icase;
using ulp::str::find_ascii_icase;
using ulp::str::fold_ascii_lower;
using ulp::str::overwrite_to;
using ulp::str::parse_long;
using ulp::str::to_fixed_str;
using ulp::str::to_fixed_wstr;
using ulp::str::to_utf8;
using ulp::str::to_wide;
using ulp::win::attach_parent_console_if_present;
using ulp::win::win32_error_utf8;
using ulp::win::darkmode::is_apps_dark_theme;
using ulp::win::fs::write_file_bytes;
using ulp::win::fs::write_file_bytes_atomic;
using ulp::win::input::append_key_input;
using ulp::win::input::append_mouse_input;
using ulp::win::input::format_vk_label;
using ulp::win::input::is_extended_vk;
using usylibpp::util::StartupCommandCandidates;
using usylibpp::util::extract_startup_command_exe;
using usylibpp::util::is_startup_approved_bytes;

inline constexpr const wchar_t* APP_NAME = L"DeathAdder Elite";
inline constexpr const wchar_t* APP_VERSION = DA_ELITE_VERSION_WSTR;
inline constexpr const wchar_t* SERVICE_CLASS = L"da_elite.service";
inline constexpr const wchar_t* CONFIG_CLASS = L"da_elite.config";
inline constexpr const wchar_t* INSTANCE_MUTEX = L"Local\\da_elite.instance";

inline constexpr uint16_t RAZER_VID = 0x1532;
inline constexpr uint16_t DEATHADDER_ELITE_PID = 0x005C;

enum class AppCmd : uint32_t {
    ShowConfig = 0x4441'0001,
    ApplySettings,
    Quit,
};

[[nodiscard]] inline const fs::path& exe_path() {
    static const fs::path p = [] {
        std::wstring buf;
        size_t cap = MAX_PATH;
        for (;;) {
            bool done = false;
            buf.resize_and_overwrite(cap, [&](wchar_t* ptr, size_t n) noexcept {
                const DWORD len = GetModuleFileNameW(nullptr, ptr, static_cast<DWORD>(n));
                if (len < n) {
                    done = true;
                    return static_cast<size_t>(len);
                }
                return n;
            });
            if (done || cap >= 65536u) break;
            cap *= 2;
        }
        return fs::path{std::move(buf)};
    }();
    return p;
}

[[nodiscard]] inline const fs::path& exe_dir() {
    static const fs::path p = exe_path().parent_path();
    return p;
}

[[nodiscard]] inline const fs::path& data_dir() {
    static const fs::path p = [] {
        const fs::path d = exe_dir() / L"data";
        std::error_code ec;
        fs::create_directories(d, ec);
        return d;
    }();
    return p;
}

[[nodiscard]] inline const fs::path& settings_path() {
    static const fs::path p = data_dir() / L"settings.json";
    return p;
}

[[nodiscard]] inline HWND find_service_window() noexcept {
    return FindWindowW(SERVICE_CLASS, nullptr);
}

inline bool send_app_cmd(HWND target, AppCmd cmd) noexcept {
    if (target == nullptr) return false;
    COPYDATASTRUCT cds{};
    cds.dwData = static_cast<ULONG_PTR>(cmd);
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(target, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds),
                               SMTO_ABORTIFHUNG, 2000, &result) != 0;
}

} // namespace da_elite
