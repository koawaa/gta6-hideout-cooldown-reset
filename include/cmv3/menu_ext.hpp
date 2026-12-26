#pragma once

#include <vise.h>

#include <cstddef>
#include <cstdint>

namespace cmv3 {

inline constexpr uint16_t kMenuExtAbiMajor = 1u;

using vise_menu_ext_handle_t = uint64_t;
using vise_menu_action_fn = void (VISE_CALL*)(void* user);
using vise_menu_toggle_fn = void (VISE_CALL*)(void* user, int32_t enabled);
using vise_menu_int_fn = void (VISE_CALL*)(void* user, int32_t value);
using vise_menu_float_fn = void (VISE_CALL*)(void* user, float value);

struct vise_menu_ext_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;

    vise_status_t (VISE_CALL* register_submenu)(
        const char* page_id,
        const char* title,
        const char* description,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL* unregister_submenu)(
        vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL* register_action)(
        const char* page_id,
        const char* label,
        const char* description,
        vise_menu_action_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL* register_toggle)(
        const char* page_id,
        const char* label,
        const char* description,
        int32_t initial_value,
        vise_menu_toggle_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL* unregister_item)(
        vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL* set_toggle_state)(
        vise_menu_ext_handle_t handle,
        int32_t enabled);

    // ABI 1.1
    int32_t (VISE_CALL* is_menu_open)(void);

    // ABI 1.2
    vise_status_t (VISE_CALL* register_int)(
        const char* page_id,
        const char* label,
        const char* description,
        int32_t initial_value,
        int32_t min_value,
        int32_t max_value,
        int32_t step,
        vise_menu_int_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL* register_float)(
        const char* page_id,
        const char* label,
        const char* description,
        float initial_value,
        float min_value,
        float max_value,
        float step,
        vise_menu_float_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL* register_list)(
        const char* page_id,
        const char* label,
        const char* description,
        const char* const* options,
        uint32_t option_count,
        int32_t initial_index,
        vise_menu_int_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL* register_header)(
        const char* page_id,
        const char* label,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL* set_int)(vise_menu_ext_handle_t handle, int32_t value);
    vise_status_t (VISE_CALL* set_float)(vise_menu_ext_handle_t handle, float value);
    vise_status_t (VISE_CALL* set_list_index)(vise_menu_ext_handle_t handle, int32_t index);

    vise_status_t (VISE_CALL* register_info)(
        const char* page_id,
        const char* label,
        const char* text,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL* set_info_text)(vise_menu_ext_handle_t handle, const char* text);
    vise_status_t (VISE_CALL* set_label)(vise_menu_ext_handle_t handle, const char* label);
    vise_status_t (VISE_CALL* set_description)(vise_menu_ext_handle_t handle, const char* description);
    vise_status_t (VISE_CALL* set_visible)(vise_menu_ext_handle_t handle, int32_t visible);

    // ABI 1.3
    vise_status_t (VISE_CALL* run_row)(const char* row_id);
    vise_status_t (VISE_CALL* get_row_toggle_state)(const char* row_id, int32_t* out_enabled);
};

using vise_menu_get_ext_v1_fn = const vise_menu_ext_v1* (VISE_CALL*)(void);

[[nodiscard]] inline bool menu_ext_compatible(const vise_menu_ext_v1* ext) noexcept {
    return ext != nullptr &&
           ext->size >= offsetof(vise_menu_ext_v1, is_menu_open) &&
           ext->abi_major == kMenuExtAbiMajor &&
           ext->register_submenu != nullptr &&
           ext->unregister_submenu != nullptr &&
           ext->register_action != nullptr &&
           ext->register_toggle != nullptr &&
           ext->unregister_item != nullptr;
}

[[nodiscard]] inline bool menu_ext_has_abi_1_1(const vise_menu_ext_v1* ext) noexcept {
    return menu_ext_compatible(ext) &&
           ext->size >= offsetof(vise_menu_ext_v1, is_menu_open) + sizeof(ext->is_menu_open) &&
           ext->is_menu_open != nullptr;
}

[[nodiscard]] inline bool menu_ext_has_abi_1_2(const vise_menu_ext_v1* ext) noexcept {
    return menu_ext_compatible(ext) &&
           ext->size >= offsetof(vise_menu_ext_v1, set_visible) + sizeof(ext->set_visible) &&
           ext->register_list != nullptr &&
           ext->register_header != nullptr &&
           ext->register_info != nullptr &&
           ext->set_info_text != nullptr &&
           ext->set_label != nullptr &&
           ext->set_description != nullptr &&
           ext->set_visible != nullptr &&
           ext->set_list_index != nullptr;
}

} // namespace cmv3
