#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace cmv3 {

inline constexpr uint32_t kDefaultToggleVk = 0x21u; // VK_PRIOR (PageUp, v2.0.0 primary key)

inline constexpr float kDefaultUiScale = 1.0f;
inline constexpr float kMinUiScale = 0.7f;
inline constexpr float kMaxUiScale = 2.0f;

struct OverlayConfig {
    uint32_t toggle_vk = kDefaultToggleVk;
    float ui_scale = kDefaultUiScale;
};

[[nodiscard]] float clamp_ui_scale(float value) noexcept;

struct ScrollWindow {
    size_t start = 0;
    size_t end = 0; // exclusive
};

[[nodiscard]] bool is_valid_rebind_vk(uint32_t vk) noexcept;
[[nodiscard]] std::string vk_to_name(uint32_t vk);
[[nodiscard]] bool parse_vk_name(std::string_view text, uint32_t& out_vk);

[[nodiscard]] OverlayConfig parse_overlay_ini(std::string_view text);
[[nodiscard]] std::string format_overlay_ini(const OverlayConfig& cfg);

[[nodiscard]] ScrollWindow compute_scroll_window(size_t total, size_t selected, size_t max_visible) noexcept;

} // namespace cmv3
