#pragma once

#include "common.hpp"
#include "razer_protocol.hpp"

#include <setupapi.h>
#include <wil/resource.h>

extern "C" {
#include <hidsdi.h>
}

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace da_elite {

using ulp::win::hid::HidCollectionInfo;
using ulp::win::hid::HidCollectionList;
using ulp::win::hid::MAX_HID_COLLECTIONS;
using ulp::win::hid::MAX_HID_PATH_CHARS;

/// Thread-safe HID control channel to a Razer DeathAdder Elite (1532:005C).
class DeathAdderEliteDevice {
public:
    DeathAdderEliteDevice() = default;
    ~DeathAdderEliteDevice() = default;
    DeathAdderEliteDevice(const DeathAdderEliteDevice&) = delete;
    DeathAdderEliteDevice& operator=(const DeathAdderEliteDevice&) = delete;
    DeathAdderEliteDevice(DeathAdderEliteDevice&&) = delete;
    DeathAdderEliteDevice& operator=(DeathAdderEliteDevice&&) = delete;

    static void list_collections(HidCollectionList& out) {
        ulp::win::hid::enumerate_collections(RAZER_VID, DEATHADDER_ELITE_PID, out);
    }

    bool connect() {
        const std::scoped_lock lock{mu_};
        return connect_locked();
    }

    void disconnect() noexcept {
        const std::scoped_lock lock{mu_};
        handle_.reset();
        collections_.count = 0;
        control_info_.reset();
    }

    [[nodiscard]] bool is_connected() const noexcept {
        const std::scoped_lock lock{mu_};
        return static_cast<bool>(handle_);
    }

    [[nodiscard]] std::optional<HidCollectionInfo> control_info() const {
        const std::scoped_lock lock{mu_};
        return control_info_;
    }

    void copy_collections(HidCollectionList& out) const noexcept {
        const std::scoped_lock lock{mu_};
        out.count = collections_.count;
        for (size_t i = 0; i < collections_.count; ++i) {
            out.items[i] = collections_.items[i];
        }
    }

    [[nodiscard]] std::string last_error() const {
        const std::scoped_lock lock{mu_};
        return last_error_;
    }

    [[nodiscard]] std::optional<FixedString<24>> get_firmware_version() {
        protocol::RazerReport resp{};
        if (!send_command(protocol::make_get_firmware_version(), resp)) return std::nullopt;
        FixedString<24> out;
        out.assign("v", to_fixed_str(resp.arguments[0]), '.', to_fixed_str(resp.arguments[1]));
        return out;
    }

    [[nodiscard]] std::optional<FixedString<32>> get_serial() {
        protocol::RazerReport resp{};
        if (!send_command(protocol::make_get_serial(), resp)) return std::nullopt;
        FixedString<32> serial;
        for (size_t i = 0; i < 22; ++i) {
            const uint8_t ch = resp.arguments[i];
            if (ch == 0) break;
            if (ch >= 0x20 && ch <= 0x7E) serial.push_back(static_cast<char>(ch));
        }
        if (serial.empty()) return std::nullopt;
        return serial;
    }

    [[nodiscard]] std::optional<uint16_t> get_polling_rate() {
        protocol::RazerReport resp{};
        if (!send_command(protocol::make_get_polling_rate(), resp)) return std::nullopt;
        return protocol::decode_poll_rate(resp.arguments[0]);
    }

    bool set_polling_rate(uint16_t hz) {
        if (!protocol::is_valid_poll_rate(hz)) return false;
        protocol::RazerReport resp{};
        return send_command(protocol::make_set_polling_rate(hz), resp);
    }

    [[nodiscard]] std::optional<std::pair<uint16_t, uint16_t>> get_dpi() {
        protocol::RazerReport resp{};
        if (!send_command(protocol::make_get_dpi_xy(), resp)) return std::nullopt;
        const auto x = static_cast<uint16_t>((static_cast<unsigned>(resp.arguments[1]) << 8u) | resp.arguments[2]);
        const auto y = static_cast<uint16_t>((static_cast<unsigned>(resp.arguments[3]) << 8u) | resp.arguments[4]);
        return std::pair{x, y};
    }

    bool set_dpi(uint16_t dpi_x, uint16_t dpi_y) {
        protocol::RazerReport resp{};
        return send_command(protocol::make_set_dpi_xy(dpi_x, dpi_y), resp);
    }

    [[nodiscard]] std::optional<protocol::DeviceMode> get_device_mode() {
        protocol::RazerReport resp{};
        if (!send_command(protocol::make_get_device_mode(), resp)) return std::nullopt;
        return (resp.arguments[0] == 0x03) ? protocol::DeviceMode::Driver : protocol::DeviceMode::Normal;
    }

    bool set_device_mode(protocol::DeviceMode mode) {
        protocol::RazerReport resp{};
        return send_command(protocol::make_set_device_mode(mode), resp);
    }

private:
    static constexpr int MAX_ATTEMPTS = 5;

    bool connect_locked() {
        list_collections(collections_);

        // Prefer USB interface 0 (&mi_00) and lowest collection number, matching OpenRazer.
        std::ranges::sort(collections_.span(), [](const HidCollectionInfo& a, const HidCollectionInfo& b) {
            const bool a_mi0 = (a.interface_num == 0);
            const bool b_mi0 = (b.interface_num == 0);
            if (a_mi0 != b_mi0) return a_mi0 > b_mi0;
            if (a.interface_num != b.interface_num) return a.interface_num < b.interface_num;
            return a.collection_num < b.collection_num;
        });

        bool any_control = false;
        DWORD last_open_err = ERROR_ACCESS_DENIED;
        for (const auto& candidate : collections_.span()) {
            if (candidate.feature_len != protocol::FEATURE_BUFFER_SIZE) continue;
            any_control = true;
            wil::unique_hfile h = ulp::win::hid::open_hid_handle(candidate.c_str(), true);
            if (h) {
                handle_ = std::move(h);
                control_info_ = candidate;
                last_error_.clear();
                return true;
            }
            last_open_err = GetLastError();
        }

        handle_.reset();
        control_info_.reset();
        if (!any_control) {
            last_error_ = "Razer DeathAdder Elite (1532:005C) not found.";
        } else {
            overwrite_to(last_error_, "Could not open HID control handle: ", win32_error_utf8(last_open_err));
        }
        return false;
    }

    bool send_command(const protocol::RazerReport& request, protocol::RazerReport& response) {
        const std::scoped_lock lock{mu_};
        if (!handle_ && !connect_locked()) return false;

        const auto packed = protocol::pack_feature_report(request);
        const bool is_write_cmd = (request.command_id & 0x80u) == 0;
        for (int attempt = 0; attempt < MAX_ATTEMPTS; ++attempt) {
            if (!handle_ && !connect_locked()) return false;

            std::array<uint8_t, protocol::FEATURE_BUFFER_SIZE> out_buf = packed;
            if (!HidD_SetFeature(handle_.get(), out_buf.data(), static_cast<ULONG>(out_buf.size()))) {
                overwrite_to(last_error_, "HidD_SetFeature failed: ", win32_error_utf8(GetLastError()));
                handle_.reset();
                control_info_.reset();
                if (attempt + 1 < MAX_ATTEMPTS) Sleep(10);
                continue;
            }

            Sleep(2);

            bool got_reply = false;
            for (int poll = 0; poll < MAX_ATTEMPTS; ++poll) {
                std::array<uint8_t, protocol::FEATURE_BUFFER_SIZE> in_buf{};
                in_buf[0] = 0x00;
                if (!HidD_GetFeature(handle_.get(), in_buf.data(), static_cast<ULONG>(in_buf.size()))) {
                    overwrite_to(last_error_, "HidD_GetFeature failed: ", win32_error_utf8(GetLastError()));
                    handle_.reset();
                    control_info_.reset();
                    got_reply = false;
                    break;
                }

                response = protocol::unpack_feature_report(in_buf);
                got_reply = true;
                if (!protocol::response_matches(request, response) ||
                    response.status != static_cast<uint8_t>(protocol::Status::Busy)) {
                    break;
                }
                if (poll + 1 < MAX_ATTEMPTS) Sleep(10);
            }

            const bool matched = got_reply && protocol::response_matches(request, response);
            if (matched &&
                (response.status == static_cast<uint8_t>(protocol::Status::Successful) ||
                 (is_write_cmd && response.status == static_cast<uint8_t>(protocol::Status::Busy)))) {
                last_error_.clear();
                return true;
            }

            if (got_reply) {
                if (matched && response.status == static_cast<uint8_t>(protocol::Status::NotSupported)) {
                    last_error_ = "Command not supported by device firmware.";
                    return false;
                }
                if (!matched) {
                    last_error_ = "Device response did not match request.";
                } else {
                    // Clear any earlier transport error so a final protocol status failure isn't masked.
                    last_error_.clear();
                }
            }

            if (attempt + 1 < MAX_ATTEMPTS) Sleep(10);
        }

        if (last_error_.empty()) {
            append_to(last_error_, "Device command failed or timed out (status=", to_fixed_str(response.status), ").");
        }
        return false;
    }

    mutable std::mutex mu_;
    wil::unique_hfile handle_;
    HidCollectionList collections_{};
    std::optional<HidCollectionInfo> control_info_;
    std::string last_error_;
};

} // namespace da_elite
