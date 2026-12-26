#include "cmv3/overlay_config.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace cmv3 {

namespace {

std::string trim_upper(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    size_t e = sv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    std::string out;
    out.reserve(e - b);
    for (size_t i = b; i < e; ++i) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(sv[i]))));
    }
    return out;
}

} // namespace

bool is_valid_rebind_vk(uint32_t vk) noexcept {
    if (vk < 0x08u || vk > 0xFEu) return false;
    switch (vk) {
    case 0x08u: // VK_BACK
    case 0x09u: // VK_TAB
    case 0x0Du: // VK_RETURN
    case 0x10u: // VK_SHIFT
    case 0x11u: // VK_CONTROL
    case 0x12u: // VK_MENU (Alt)
    case 0x1Bu: // VK_ESCAPE
    case 0x25u: // VK_LEFT
    case 0x26u: // VK_UP
    case 0x27u: // VK_RIGHT
    case 0x28u: // VK_DOWN
    case 0x5Bu: // VK_LWIN
    case 0x5Cu: // VK_RWIN
    case 0x78u: // VK_F9 (VODKA)
    case 0x79u: // VK_F10 (VODKA)
    case 0xA0u: // VK_LSHIFT
    case 0xA1u: // VK_RSHIFT
    case 0xA2u: // VK_LCONTROL
    case 0xA3u: // VK_RCONTROL
    case 0xA4u: // VK_LMENU
    case 0xA5u: // VK_RMENU
        return false;
    default:
        return true;
    }
}

std::string vk_to_name(uint32_t vk) {
    switch (vk) {
    case 0x21u: return "PGUP";
    case 0x22u: return "PGDN";
    case 0x23u: return "END";
    case 0x24u: return "HOME";
    case 0x2Du: return "INSERT";
    case 0x2Eu: return "DELETE";
    case 0x20u: return "SPACE";
    case 0x13u: return "PAUSE";
    case 0x91u: return "SCROLL";
    case 0xC0u: return "TILDE";
    case 0xBDu: return "MINUS";
    case 0xBBu: return "EQUALS";
    case 0xDBu: return "LBRACKET";
    case 0xDDu: return "RBRACKET";
    case 0xDCu: return "BACKSLASH";
    case 0xBAu: return "SEMICOLON";
    case 0xDEu: return "QUOTE";
    case 0xBCu: return "COMMA";
    case 0xBEu: return "PERIOD";
    case 0xBFu: return "SLASH";
    default: break;
    }
    if (vk >= 0x70u && vk <= 0x7Bu) {
        return "F" + std::to_string(vk - 0x70u + 1u);
    }
    if (vk >= 0x30u && vk <= 0x39u) {
        return std::string(1, static_cast<char>(vk));
    }
    if (vk >= 0x41u && vk <= 0x5Au) {
        return std::string(1, static_cast<char>(vk));
    }
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%02X", vk & 0xFFu);
    return std::string(buf);
}

bool parse_vk_name(std::string_view text, uint32_t& out_vk) {
    const std::string s = trim_upper(text);
    if (s.empty()) return false;

    if (s == "PGUP" || s == "PAGEUP" || s == "VK_PRIOR" || s == "PRIOR") { out_vk = 0x21u; return true; }
    if (s == "PGDN" || s == "PAGEDOWN" || s == "VK_NEXT" || s == "NEXT") { out_vk = 0x22u; return true; }
    if (s == "END" || s == "VK_END") { out_vk = 0x23u; return true; }
    if (s == "HOME" || s == "VK_HOME") { out_vk = 0x24u; return true; }
    if (s == "INSERT" || s == "INS" || s == "VK_INSERT") { out_vk = 0x2Du; return true; }
    if (s == "DELETE" || s == "DEL" || s == "VK_DELETE") { out_vk = 0x2Eu; return true; }
    if (s == "SPACE" || s == "VK_SPACE") { out_vk = 0x20u; return true; }
    if (s == "PAUSE" || s == "VK_PAUSE") { out_vk = 0x13u; return true; }
    if (s == "SCROLL" || s == "VK_SCROLL") { out_vk = 0x91u; return true; }
    if (s == "TILDE" || s == "VK_OEM_3") { out_vk = 0xC0u; return true; }
    if (s == "MINUS") { out_vk = 0xBDu; return true; }
    if (s == "EQUALS") { out_vk = 0xBBu; return true; }
    if (s == "LBRACKET") { out_vk = 0xDBu; return true; }
    if (s == "RBRACKET") { out_vk = 0xDDu; return true; }
    if (s == "BACKSLASH") { out_vk = 0xDCu; return true; }
    if (s == "SEMICOLON") { out_vk = 0xBAu; return true; }
    if (s == "QUOTE") { out_vk = 0xDEu; return true; }
    if (s == "COMMA") { out_vk = 0xBCu; return true; }
    if (s == "PERIOD") { out_vk = 0xBEu; return true; }
    if (s == "SLASH") { out_vk = 0xBFu; return true; }

    if (s.size() >= 2u && s[0] == 'F' && std::isdigit(static_cast<unsigned char>(s[1]))) {
        char* endp = nullptr;
        const unsigned long n = std::strtoul(s.c_str() + 1, &endp, 10);
        if (endp && *endp == '\0' && n >= 1ul && n <= 12ul) {
            out_vk = static_cast<uint32_t>(0x70u + (n - 1u));
            return true;
        }
    }
    if (s.size() == 1u && ((s[0] >= '0' && s[0] <= '9') || (s[0] >= 'A' && s[0] <= 'Z'))) {
        out_vk = static_cast<uint32_t>(static_cast<unsigned char>(s[0]));
        return true;
    }

    int base = 10;
    const char* num_str = s.c_str();
    if (s.size() > 2u && s[0] == '0' && s[1] == 'X') {
        base = 16;
        num_str += 2;
    }
    char* endp = nullptr;
    const unsigned long val = std::strtoul(num_str, &endp, base);
    if (endp && endp != num_str && *endp == '\0' && val >= 0x08ul && val <= 0xFEul) {
        out_vk = static_cast<uint32_t>(val);
        return true;
    }
    return false;
}

float clamp_ui_scale(float value) noexcept {
    if (!std::isfinite(value)) return kDefaultUiScale;
    if (value < kMinUiScale) return kMinUiScale;
    if (value > kMaxUiScale) return kMaxUiScale;
    return value;
}

OverlayConfig parse_overlay_ini(std::string_view text) {
    OverlayConfig cfg{};
    std::istringstream iss{std::string(text)};
    std::string line;
    while (std::getline(iss, line)) {
        const size_t comment = line.find_first_of(";#");
        if (comment != std::string::npos) line.resize(comment);
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim_upper(std::string_view(line).substr(0, eq));
        const std::string val = trim_upper(std::string_view(line).substr(eq + 1));
        if (key == "TOGGLE_KEY" || key == "HOTKEY" || key == "MENU_KEY") {
            uint32_t vk = 0;
            if (parse_vk_name(val, vk) && is_valid_rebind_vk(vk)) {
                cfg.toggle_vk = vk;
            }
        } else if (key == "UI_SCALE") {
            char* endp = nullptr;
            const float parsed = std::strtof(val.c_str(), &endp);
            if (endp && endp != val.c_str()) {
                cfg.ui_scale = clamp_ui_scale(parsed);
            }
        }
    }
    return cfg;
}

std::string format_overlay_ini(const OverlayConfig& cfg) {
    char hex_buf[16]{};
    std::snprintf(hex_buf, sizeof(hex_buf), "0x%02X", cfg.toggle_vk & 0xFFu);
    std::string out;
    out += "; Cooldown Manager v3.0 - Standalone Overlay Configuration\n";
    out += "; toggle_key accepts key names (PGUP, PGDN, HOME, END, F6, F7, F8, ...) or hex VK codes (0x21).\n";
    out += "; Note: F9 (0x78) and F10 (0x79) are reserved by VODKA.\n";
    out += "toggle_key=" + vk_to_name(cfg.toggle_vk) + " ; " + std::string(hex_buf) + "\n";
    char scale_buf[32]{};
    std::snprintf(scale_buf, sizeof(scale_buf), "%.2f", clamp_ui_scale(cfg.ui_scale));
    out += "; ui_scale multiplies the resolution scale (0.70 .. 2.00). Default 1.00.\n";
    out += "ui_scale=" + std::string(scale_buf) + "\n";
    return out;
}

ScrollWindow compute_scroll_window(size_t total, size_t selected, size_t max_visible) noexcept {
    ScrollWindow win{};
    if (total == 0u || max_visible == 0u) return win;
    if (selected >= total) selected = total - 1u;
    if (total <= max_visible) {
        win.start = 0u;
        win.end = total;
        return win;
    }
    const size_t half = max_visible / 2u;
    size_t start = (selected > half) ? (selected - half) : 0u;
    if (start + max_visible > total) {
        start = total - max_visible;
    }
    win.start = start;
    win.end = start + max_visible;
    return win;
}

} // namespace cmv3
