#include <windows.h>
#include <d3d9.h>
#include "imgui.h"
#include "backends/imgui_impl_dx9.h"
#include "backends/imgui_impl_win32.h"

extern "C" {
int g_enable = 1;
float g_wave_scale = 1.0f;
float g_wave_speed = 1.0f;
float g_normal_strength = 0.15f;
float g_spec_strength = 1.2f;
float g_spec_power = 96.0f;
float g_fresnel_strength = 0.9f;
float g_alpha_scale = 1.0f;
float g_spec_r = 1.0f, g_spec_g = 0.95f, g_spec_b = 0.82f;
float g_light_r = 1.0f, g_light_g = 1.0f, g_light_b = 1.0f;
int g_water_transparent = 1;
float g_ripple_strength = 0.5f;
float g_detail_distance = 400.0f;
float g_bright_distance = 400.0f;
float g_sky_r = 0.42f, g_sky_g = 0.64f, g_sky_b = 0.92f;
float g_tint_r = 0.03f, g_tint_g = 0.10f, g_tint_b = 0.16f;
float g_w_radius_base = 1200.0f;
float g_w_radius_max = 2000.0f;
float g_w_height_scale = 800.0f;
float g_w_height_range = 45.0f;
float g_w_near_radius = 70.0f;
float g_w_near_boat = 120.0f;
float g_w_near_margin = 90.0f;
float g_w_detail_radius = 500.0f;
float g_w_alpha_offset = 64.0f;
float g_w_alpha_min = -30.0f;
float g_w_alpha_slope = 0.05f;
float g_w_height_min = 15.0f;
float g_w_height_max = 60.0f;
void water_save_cfg(void);
void water_log_line(const char *s);
void wfx_game_get_cursor(float *x, float *y);
}

static bool g_menu_open = false;
static bool g_imgui_ready = false;
static WNDPROC g_orig_wndproc = NULL;
static HWND g_hwnd = NULL;
static float g_vmouse_x = 960.0f, g_vmouse_y = 540.0f;
extern "C" void wfx_ui_get_mouse(float *x, float *y) { *x = g_vmouse_x; *y = g_vmouse_y; }
static int g_vmouse_buttons = 0;
static int g_vmouse_wheel = 0;
static HCURSOR g_saved_cursor = NULL;
static int g_game_cursor_visible = 0;
extern "C" void wfx_ui_set_game_cursor(int visible) { g_game_cursor_visible = visible; }

extern "C" void wfx_ui_feed_mouse(int dx, int dy, int wheel, int buttons) {
    if (!g_menu_open) return;
    g_vmouse_x += (float)dx;
    g_vmouse_y += (float)dy;
    if (g_vmouse_x < 0) g_vmouse_x = 0;
    if (g_vmouse_y < 0) g_vmouse_y = 0;
    float w = (float)GetSystemMetrics(SM_CXSCREEN);
    float h = (float)GetSystemMetrics(SM_CYSCREEN);
    if (g_vmouse_x > w) g_vmouse_x = w;
    if (g_vmouse_y > h) g_vmouse_y = h;
    g_vmouse_buttons = buttons;
    if (wheel) g_vmouse_wheel += wheel;
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

extern "C" int wfx_menu_open(void) { return g_menu_open ? 1 : 0; }

static LRESULT CALLBACK hooked_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        if (wParam == VK_F8 && !(lParam & 0x40000000)) {
            g_menu_open = !g_menu_open;
            water_log_line(g_menu_open ? "F8: menu opened" : "F8: menu closed");
            if (g_menu_open) {
                float gx = 0, gy = 0;
                wfx_game_get_cursor(&gx, &gy);
                if (gx > 0 && gx < (float)GetSystemMetrics(SM_CXSCREEN) && gy > 0 && gy < (float)GetSystemMetrics(SM_CYSCREEN)) {
                    g_vmouse_x = gx; g_vmouse_y = gy;
                } else {
                    g_vmouse_x = (float)GetSystemMetrics(SM_CXSCREEN) * 0.5f;
                    g_vmouse_y = (float)GetSystemMetrics(SM_CYSCREEN) * 0.5f;
                }
                g_vmouse_buttons = 0;
                g_vmouse_wheel = 0;
            } else {
            }
            return 0;
        }
    }
    if (g_imgui_ready && g_menu_open) {
        switch (msg) {
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
            return 1;
        case WM_SETCURSOR:
            SetCursor(NULL);
            return TRUE;
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        case WM_CHAR:
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
            return 1;
        }
    }
    if (g_orig_wndproc)
        return CallWindowProcW(g_orig_wndproc, hwnd, msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

extern "C" void wfx_ui_init(void *hwnd_, void *dev_) {
    if (g_imgui_ready) return;
    g_hwnd = (HWND)hwnd_;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.MouseDrawCursor = false;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    ImGui::StyleColorsDark();
    ImGuiStyle &st = ImGui::GetStyle();
    st.WindowRounding = 6.0f;
    st.FrameRounding = 4.0f;
    st.WindowPadding = ImVec2(10, 8);
    if (g_hwnd) ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX9_Init((IDirect3DDevice9 *)dev_);
    g_imgui_ready = true;
    if (g_hwnd) {
        g_orig_wndproc = (WNDPROC)SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)hooked_wndproc);
    }
}

extern "C" void wfx_ui_frame(void) {
    if (!g_imgui_ready) return;
    if (g_menu_open) {
        SetCursor(NULL);
    }
    ImGui_ImplDX9_NewFrame();
    {
        ImGuiIO &io0 = ImGui::GetIO();
        io0.MouseDrawCursor = g_menu_open && !g_game_cursor_visible;
    }
    ImGui_ImplWin32_NewFrame();
    if (g_menu_open) {
        ImGuiIO &io = ImGui::GetIO();
        io.AddMousePosEvent(g_vmouse_x, g_vmouse_y);
        for (int b = 0; b < 3; b++)
            io.AddMouseButtonEvent(b, (g_vmouse_buttons & (1 << b)) != 0);
        if (g_vmouse_wheel) {
            io.AddMouseWheelEvent(0.0f, (float)g_vmouse_wheel);
            g_vmouse_wheel = 0;
        }
    }
    ImGui::NewFrame();
    if (g_menu_open) {
        ImGui::SetNextWindowPos(ImVec2(30, 30), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(460, 820), ImGuiCond_FirstUseEver);
        ImGui::Begin("Water FX  (F8 toggle)");
        bool changed = false;
        changed |= ImGui::Checkbox("Enable shader", (bool *)&g_enable);
        ImGui::Separator();
        changed |= ImGui::SliderFloat("Ripple scale", &g_wave_scale, 0.25f, 4.0f, "%.2f");
        changed |= ImGui::SliderFloat("Wave speed", &g_wave_speed, 0.0f, 4.0f, "%.2f");
        changed |= ImGui::SliderFloat("Normal strength", &g_normal_strength, 0.0f, 1.0f, "%.3f");
        changed |= ImGui::SliderFloat("Ripple distortion", &g_ripple_strength, 0.0f, 2.0f, "%.2f");
        changed |= ImGui::SliderFloat("Fresnel", &g_fresnel_strength, 0.0f, 1.5f, "%.2f");
        changed |= ImGui::SliderFloat("Spec strength", &g_spec_strength, 0.0f, 4.0f, "%.2f");
        changed |= ImGui::SliderFloat("Spec power", &g_spec_power, 4.0f, 256.0f, "%.0f");
        changed |= ImGui::SliderFloat("Water opacity", &g_alpha_scale, 0.0f, 1.0f, "%.2f");
        changed |= ImGui::Checkbox("Transparent water (alpha blend)", (bool *)&g_water_transparent);
        changed |= ImGui::SliderFloat("Detail distance", &g_detail_distance, 10.0f, 8000.0f, "%.0f");
        changed |= ImGui::SliderFloat("Bright distance", &g_bright_distance, 10.0f, 8000.0f, "%.0f");
        ImGui::Separator();
        {
            float sky[3] = { g_sky_r, g_sky_g, g_sky_b };
            if (ImGui::ColorEdit3("Sky color", sky)) { g_sky_r = sky[0]; g_sky_g = sky[1]; g_sky_b = sky[2]; changed = true; }
            float tint[3] = { g_tint_r, g_tint_g, g_tint_b };
            if (ImGui::ColorEdit3("Water tint", tint)) { g_tint_r = tint[0]; g_tint_g = tint[1]; g_tint_b = tint[2]; changed = true; }
            float light[3] = { g_light_r, g_light_g, g_light_b };
            if (ImGui::ColorEdit3("Detail light color", light)) { g_light_r = light[0]; g_light_g = light[1]; g_light_b = light[2]; changed = true; }
            float spec[3] = { g_spec_r, g_spec_g, g_spec_b };
            if (ImGui::ColorEdit3("Spec color", spec)) { g_spec_r = spec[0]; g_spec_g = spec[1]; g_spec_b = spec[2]; changed = true; }
        }
        ImGui::Separator();
        ImGui::Text("Game water grid / LOD (engine)");
        changed |= ImGui::SliderFloat("Water radius base", &g_w_radius_base, 300.0f, 4000.0f, "%.0f");
        changed |= ImGui::SliderFloat("Water radius max", &g_w_radius_max, 300.0f, 8000.0f, "%.0f");
        changed |= ImGui::SliderFloat("Height radius scale", &g_w_height_scale, 0.0f, 2000.0f, "%.0f");
        changed |= ImGui::SliderFloat("Height range", &g_w_height_range, 10.0f, 200.0f, "%.0f");
        changed |= ImGui::SliderFloat("Water quad radius (walk)", &g_w_near_radius, 10.0f, 2000.0f, "%.0f");
        changed |= ImGui::SliderFloat("Water quad radius (boat)", &g_w_near_boat, 10.0f, 3000.0f, "%.0f");
        changed |= ImGui::SliderFloat("Water quad margin", &g_w_near_margin, 0.0f, 1000.0f, "%.0f");
        changed |= ImGui::SliderFloat("Water detail cutoff", &g_w_detail_radius, 50.0f, 5000.0f, "%.0f");
        changed |= ImGui::SliderFloat("Water alpha offset", &g_w_alpha_offset, 0.0f, 400.0f, "%.0f");
        changed |= ImGui::SliderFloat("Water alpha slope", &g_w_alpha_slope, 0.001f, 0.5f, "%.3f");
        changed |= ImGui::SliderFloat("Water alpha min", &g_w_alpha_min, -100.0f, 100.0f, "%.0f");
        changed |= ImGui::SliderFloat("Height radius min", &g_w_height_min, 0.0f, 100.0f, "%.0f");
        changed |= ImGui::SliderFloat("Height radius max", &g_w_height_max, 0.0f, 300.0f, "%.0f");
        ImGui::Spacing();
        if (ImGui::Button("Save config")) water_save_cfg();
        ImGui::SameLine();
        if (ImGui::Button("Reset defaults")) {
            g_wave_scale = 1.0f; g_wave_speed = 1.0f; g_normal_strength = 0.15f;
            g_spec_strength = 1.2f; g_spec_power = 96.0f; g_fresnel_strength = 0.9f;
            g_alpha_scale = 1.0f; g_ripple_strength = 0.5f; g_detail_distance = 400.0f; g_bright_distance = 400.0f;
            g_sky_r = 0.42f; g_sky_g = 0.64f; g_sky_b = 0.92f;
            g_tint_r = 0.03f; g_tint_g = 0.10f; g_tint_b = 0.16f;
            g_spec_r = 1.0f; g_spec_g = 0.95f; g_spec_b = 0.82f;
            g_light_r = 1.0f; g_light_g = 1.0f; g_light_b = 1.0f;
            g_water_transparent = 1;
            g_w_radius_base = 1200.0f; g_w_radius_max = 2000.0f;
            g_w_height_scale = 800.0f; g_w_height_range = 45.0f;
            g_w_near_radius = 70.0f; g_w_near_boat = 120.0f; g_w_near_margin = 90.0f;
            g_w_detail_radius = 500.0f;
            g_w_alpha_offset = 64.0f; g_w_alpha_min = -30.0f; g_w_alpha_slope = 0.05f;
            g_w_height_min = 15.0f; g_w_height_max = 60.0f;
        }
        ImGui::TextDisabled("Changes apply live. Save writes plugins\\waterfx.cfg");
        ImGui::End();
        (void)changed;
    }
    ImGui::EndFrame();
    ImGui::Render();
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
}

extern "C" void wfx_ui_pre_reset(void) {
    if (g_imgui_ready) ImGui_ImplDX9_InvalidateDeviceObjects();
}
extern "C" void wfx_ui_post_reset(void) {
    if (g_imgui_ready) ImGui_ImplDX9_CreateDeviceObjects();
}
