#pragma once

#include "common.hpp"
#include "razer_protocol.hpp"

#include <glaze/glaze.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace da_elite {

enum class ButtonId : uint8_t {
    Middle = 0,
    X1,
    X2,
    DpiUp,
    DpiDown,
    Count,
};

enum class ActionKind : uint8_t {
    Default = 0,
    Disabled,
    DpiCycleUp,
    DpiCycleDown,
    MouseLeft,
    MouseRight,
    MouseMiddle,
    MouseX1,
    MouseX2,
    KeyCombo,
};

struct ButtonBinding {
    std::string kind = "default";
    uint32_t vk = 0;
    uint32_t mods = 0; // MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN
};

struct ButtonMappings {
    ButtonBinding middle{};
    ButtonBinding x1{};
    ButtonBinding x2{};
    ButtonBinding dpi_up{};
    ButtonBinding dpi_down{};
};

struct Settings {
    uint16_t polling_rate = 1000;
    uint16_t dpi_x = 800;
    uint16_t dpi_y = 800;
    bool link_xy = true;
    std::vector<uint16_t> dpi_stages = {400, 800, 1600, 3200};
    bool launch_on_startup = false;
    ButtonMappings buttons{};
};

[[nodiscard]] inline ActionKind parse_action_kind(std::string_view kind) noexcept {
    if (kind == "disabled") return ActionKind::Disabled;
    if (kind == "dpi_up") return ActionKind::DpiCycleUp;
    if (kind == "dpi_down") return ActionKind::DpiCycleDown;
    if (kind == "mouse_left") return ActionKind::MouseLeft;
    if (kind == "mouse_right") return ActionKind::MouseRight;
    if (kind == "mouse_middle") return ActionKind::MouseMiddle;
    if (kind == "mouse_x1") return ActionKind::MouseX1;
    if (kind == "mouse_x2") return ActionKind::MouseX2;
    if (kind == "key") return ActionKind::KeyCombo;
    return ActionKind::Default;
}

[[nodiscard]] inline std::string_view action_kind_name(ActionKind kind) noexcept {
    switch (kind) {
        case ActionKind::Default: return "default";
        case ActionKind::Disabled: return "disabled";
        case ActionKind::DpiCycleUp: return "dpi_up";
        case ActionKind::DpiCycleDown: return "dpi_down";
        case ActionKind::MouseLeft: return "mouse_left";
        case ActionKind::MouseRight: return "mouse_right";
        case ActionKind::MouseMiddle: return "mouse_middle";
        case ActionKind::MouseX1: return "mouse_x1";
        case ActionKind::MouseX2: return "mouse_x2";
        case ActionKind::KeyCombo: return "key";
    }
    return "default";
}

[[nodiscard]] inline const ButtonBinding& get_binding(const ButtonMappings& m, ButtonId id) noexcept {
    switch (id) {
        case ButtonId::Middle: return m.middle;
        case ButtonId::X1: return m.x1;
        case ButtonId::X2: return m.x2;
        case ButtonId::DpiUp: return m.dpi_up;
        case ButtonId::DpiDown: return m.dpi_down;
        case ButtonId::Count: break;
    }
    return m.middle;
}

[[nodiscard]] inline ButtonBinding& get_binding(ButtonMappings& m, ButtonId id) noexcept {
    switch (id) {
        case ButtonId::Middle: return m.middle;
        case ButtonId::X1: return m.x1;
        case ButtonId::X2: return m.x2;
        case ButtonId::DpiUp: return m.dpi_up;
        case ButtonId::DpiDown: return m.dpi_down;
        case ButtonId::Count: break;
    }
    return m.middle;
}

inline constexpr size_t MAX_DPI_STAGES = 16;

struct RuntimeBinding {
    ActionKind kind = ActionKind::Default;
    uint32_t vk = 0;
    uint32_t mods = 0;

    friend constexpr bool operator==(const RuntimeBinding&, const RuntimeBinding&) noexcept = default;
};

[[nodiscard]] inline RuntimeBinding to_runtime_binding(const ButtonBinding& b) noexcept {
    return RuntimeBinding{
        .kind = parse_action_kind(b.kind),
        .vk = b.vk,
        .mods = b.mods,
    };
}

[[nodiscard]] inline bool is_binding_remapped(const ButtonBinding& b) noexcept {
    const ActionKind k = parse_action_kind(b.kind);
    if (k == ActionKind::Default) return false;
    if (k == ActionKind::KeyCombo && b.vk == 0) return false;
    return true;
}

[[nodiscard]] inline bool any_mouse_hook_needed(const Settings& s) noexcept {
    return is_binding_remapped(s.buttons.middle) ||
           is_binding_remapped(s.buttons.x1) ||
           is_binding_remapped(s.buttons.x2);
}

[[nodiscard]] inline bool any_driver_mode_needed(const Settings& s) noexcept {
    return is_binding_remapped(s.buttons.dpi_up) ||
           is_binding_remapped(s.buttons.dpi_down);
}

inline void sanitize_settings(Settings& s) {
    if (!protocol::is_valid_poll_rate(s.polling_rate)) {
        s.polling_rate = 1000;
    }
    s.dpi_x = protocol::clamp_dpi(s.dpi_x);
    s.dpi_y = s.link_xy ? s.dpi_x : protocol::clamp_dpi(s.dpi_y);

    for (uint16_t& stage : s.dpi_stages) {
        stage = protocol::clamp_dpi(stage);
    }
    std::ranges::sort(s.dpi_stages);
    const auto dup = std::ranges::unique(s.dpi_stages);
    s.dpi_stages.erase(dup.begin(), dup.end());
    if (s.dpi_stages.size() > MAX_DPI_STAGES) {
        s.dpi_stages.resize(MAX_DPI_STAGES);
    }
    if (s.dpi_stages.empty()) {
        s.dpi_stages = {400, 800, 1600, 3200};
    }

    constexpr uint32_t VALID_MODS = MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN;
    for (size_t i = 0; i < static_cast<size_t>(ButtonId::Count); ++i) {
        auto& b = get_binding(s.buttons, static_cast<ButtonId>(i));
        b.kind = action_kind_name(parse_action_kind(b.kind));
        b.mods &= VALID_MODS;
        if (b.vk > 0xFEu) b.vk = 0;
    }
}

inline constexpr const wchar_t* STARTUP_VALUE_NAME = L"da-elite";

[[nodiscard]] inline bool is_startup_enabled() noexcept {
    try {
        return ulp::win::startup::is_enabled(STARTUP_VALUE_NAME, exe_path());
    } catch (...) {
        return false;
    }
}

inline bool set_startup_enabled(bool enable) {
    return ulp::win::startup::set_enabled(STARTUP_VALUE_NAME, exe_path(), enable, L"--tray");
}

inline constexpr auto JSON_READ = glz::opts{.error_on_unknown_keys = false};
inline constexpr auto JSON_WRITE = glz::opts{.prettify = true};

inline bool save_settings(const Settings& s, std::string& json_scratch) {
    const fs::path& path = settings_path();
    json_scratch.clear();
    if (glz::write<JSON_WRITE>(s, json_scratch)) return false;
    return write_file_bytes_atomic(path, json_scratch);
}

inline bool save_settings(const Settings& s) {
    std::string scratch;
    return save_settings(s, scratch);
}

[[nodiscard]] inline Settings load_settings(bool* parse_ok = nullptr) {
    Settings s{};
    if (parse_ok != nullptr) *parse_ok = true;
    const fs::path& path = settings_path();
    std::error_code ec;
    const bool existed = fs::exists(path, ec);
    if (auto bytes = usylibpp::files::read_as_bytes(path)) {
        const auto err = glz::read<JSON_READ>(s, *bytes);
        if (err) {
            s = Settings{};
            if (parse_ok != nullptr) *parse_ok = false;
        }
    }
    sanitize_settings(s);
    s.launch_on_startup = is_startup_enabled();
    if (!existed) {
        (void)save_settings(s);
    }
    return s;
}

} // namespace da_elite
