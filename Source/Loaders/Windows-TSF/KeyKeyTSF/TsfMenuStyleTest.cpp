// Tests only this executable's native menus; no TIP activation or global input.
#include "TsfMenuStyle.h"
#include "TsfFunctionMenu.h"
#include "TsfErrorSound.h"
#include "KeyKeyTSFResources.h"

#include <cstdio>
#include <algorithm>
#include <climits>
#include <filesystem>
#include <fstream>
#include <vector>

HINSTANCE g_moduleInstance = nullptr;
volatile LONG g_moduleReferenceCount = 0;

namespace KeyKeyTSF
{
    struct MenuStyleTestAccess
    {
        static bool Tracking(const MenuStyle& style) { return style.m_tracking || style.m_framePending; }
        static void Frame(MenuStyle& style, HDC dc, RECT bounds, UINT dpi)
        {
            const UINT previous = style.m_dpi;
            style.m_dpi = dpi;
            style.DrawFrame(dc, bounds);
            style.m_dpi = previous;
        }
        static COLORREF Highlight(const MenuStyle& style) { return style.m_frameHighlight; }
        static COLORREF Shadow(const MenuStyle& style) { return style.m_frameShadow; }
        static bool Owns(const MenuStyle& style, HWND window) { return style.OwnsPopup(window); }
    };
}

namespace
{
    unsigned cases = 0, failures = 0;
    void Check(bool passed, const char* name)
    {
        ++cases;
        if (!passed) ++failures;
        std::printf("case=%s passed=%d\n", name, passed);
    }

    struct Surface
    {
        HDC dc = CreateCompatibleDC(nullptr);
        HBITMAP bitmap = nullptr;
        HGDIOBJ previous = nullptr;
        void* pixels = nullptr;
        BITMAPINFO info = {};
        Surface(int width, int height)
        {
            info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            info.bmiHeader.biWidth = width;
            info.bmiHeader.biHeight = -height;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            info.bmiHeader.biCompression = BI_RGB;
            bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
            previous = SelectObject(dc, bitmap);
        }
        ~Surface()
        {
            SelectObject(dc, previous);
            DeleteObject(bitmap);
            DeleteDC(dc);
        }
        bool Save(const std::filesystem::path& path)
        {
            GdiFlush();
            BITMAPFILEHEADER header = {};
            header.bfType = 0x4d42;
            header.bfOffBits = sizeof(header) + sizeof(BITMAPINFOHEADER);
            const DWORD size = info.bmiHeader.biWidth * -info.bmiHeader.biHeight * 4;
            header.bfSize = header.bfOffBits + size;
            std::ofstream file(path, std::ios::binary);
            file.write(reinterpret_cast<const char*>(&header), sizeof(header));
            file.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(BITMAPINFOHEADER));
            file.write(static_cast<const char*>(pixels), size);
            return file.good();
        }
        bool Contains(COLORREF color, int width, int height) const
        {
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x)
                    if (GetPixel(dc, x, y) == color) return true;
            return false;
        }
    };

    struct Item { HMENU menu; UINT position; MENUITEMINFOW info; std::wstring label; };
    void Read(HMENU menu, std::vector<Item>& items)
    {
        for (int index = 0; index < GetMenuItemCount(menu); ++index) {
            wchar_t text[128] = {};
            MENUITEMINFOW info = { sizeof(info) };
            info.fMask = MIIM_FTYPE | MIIM_DATA | MIIM_ID | MIIM_STATE | MIIM_SUBMENU | MIIM_STRING;
            info.dwTypeData = text;
            info.cch = ARRAYSIZE(text);
            if (!GetMenuItemInfoW(menu, index, TRUE, &info)) continue;
            info.dwTypeData = nullptr;
            items.push_back({ menu, static_cast<UINT>(index), info, text });
            if (info.hSubMenu) Read(info.hSubMenu, items);
        }
    }

    bool Draw(HWND owner, const Item& item, Surface& surface, UINT state, int width, int height)
    {
        DRAWITEMSTRUCT draw = {};
        draw.CtlType = ODT_MENU;
        draw.itemID = item.info.wID;
        draw.itemAction = ODA_DRAWENTIRE;
        draw.itemState = state;
        draw.hwndItem = reinterpret_cast<HWND>(item.menu);
        draw.hDC = surface.dc;
        draw.rcItem = { 0, 0, width, height };
        draw.itemData = item.info.dwItemData;
        return SendMessageW(owner, WM_DRAWITEM, 0, reinterpret_cast<LPARAM>(&draw)) == TRUE;
    }

    struct Navigation
    {
        KeyKeyTSF::MenuStyle* style;
        HWND owner;
        HMENU popup;
        std::filesystem::path output;
        std::wstring prefix;
        int mode;
        int step = 0;
        bool passed = true;
        bool timedOut = false;
        bool frames = true;
    };
    Navigation* navigation = nullptr;
    unsigned visibleMenus = 0;
    BOOL CALLBACK CountMenus(HWND window, LPARAM)
    {
        wchar_t name[32] = {};
        GetClassNameW(window, name, ARRAYSIZE(name));
        if (!wcscmp(name, L"#32768") && IsWindowVisible(window)) ++visibleMenus;
        return TRUE;
    }
    unsigned MenuCount()
    {
        visibleMenus = 0;
        EnumThreadWindows(GetCurrentThreadId(), CountMenus, 0);
        return visibleMenus;
    }
    HWND MenuWindow(HWND owner, HMENU menu)
    {
        RECT row = {};
        if (!GetMenuItemRect(owner, menu, 0, &row)) return nullptr;
        HWND window = WindowFromPoint({ (row.left + row.right) / 2, (row.top + row.bottom) / 2 });
        wchar_t name[32] = {};
        GetClassNameW(window, name, ARRAYSIZE(name));
        return GetWindowThreadProcessId(window, nullptr) == GetCurrentThreadId() &&
            !wcscmp(name, L"#32768") ? window : nullptr;
    }
    bool Capture(HWND owner, HMENU menu, const std::filesystem::path& path)
    {
        HWND window = MenuWindow(owner, menu);
        RECT bounds = {};
        if (!window || !GetWindowRect(window, &bounds)) return false;
        Surface surface(bounds.right - bounds.left, bounds.bottom - bounds.top);
        HDC dc = GetWindowDC(window);
        const bool copied = dc && BitBlt(surface.dc, 0, 0, bounds.right - bounds.left,
            bounds.bottom - bounds.top, dc, 0, 0, SRCCOPY);
        if (dc) ReleaseDC(window, dc);
        return copied && surface.Save(path);
    }
    bool FrameVisible(HMENU menu)
    {
        using Access = KeyKeyTSF::MenuStyleTestAccess;
        auto& test = *navigation;
        HWND window = MenuWindow(test.owner, menu);
        RECT bounds = {};
        if (!window || !GetWindowRect(window, &bounds) || !Access::Owns(*test.style, window)) return false;
        HDC dc = GetWindowDC(window);
        if (!dc) return false;
        const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
        const bool result = GetPixel(dc, width / 2, 0) == Access::Highlight(*test.style) &&
            GetPixel(dc, 0, height / 2) == Access::Highlight(*test.style) &&
            GetPixel(dc, width / 2, height - 1) == Access::Shadow(*test.style) &&
            GetPixel(dc, width - 1, height / 2) == Access::Shadow(*test.style);
        std::printf("native_frame width=%d height=%d passed=%d colors=%06x,%06x,%06x,%06x\n", width, height, result,
            GetPixel(dc, width / 2, 0), GetPixel(dc, 0, height / 2),
            GetPixel(dc, width / 2, height - 1), GetPixel(dc, width - 1, height / 2));
        ReleaseDC(window, dc);
        return result;
    }
    bool CaptureLayers(const std::vector<HMENU>& menus, const std::filesystem::path& path, COLORREF color)
    {
        RECT total = { LONG_MAX, LONG_MAX, LONG_MIN, LONG_MIN };
        std::vector<RECT> bounds;
        std::vector<HWND> windows;
        for (HMENU menu : menus) {
            HWND window = MenuWindow(navigation->owner, menu);
            RECT rect = {};
            if (!window || !GetWindowRect(window, &rect)) return false;
            windows.push_back(window);
            bounds.push_back(rect);
            total.left = (std::min)(total.left, rect.left);
            total.top = (std::min)(total.top, rect.top);
            total.right = (std::max)(total.right, rect.right);
            total.bottom = (std::max)(total.bottom, rect.bottom);
        }
        const int width = total.right - total.left + 40, height = total.bottom - total.top + 40;
        Surface surface(width, height);
        SetDCBrushColor(surface.dc, color);
        RECT fill = { 0, 0, width, height };
        FillRect(surface.dc, &fill, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        for (size_t index = 0; index < windows.size(); ++index) {
            HDC dc = GetWindowDC(windows[index]);
            const auto& rect = bounds[index];
            const bool copied = dc && BitBlt(surface.dc, rect.left - total.left + 20,
                rect.top - total.top + 20, rect.right - rect.left, rect.bottom - rect.top,
                dc, 0, 0, SRCCOPY);
            if (dc) ReleaseDC(windows[index], dc);
            if (!copied) return false;
        }
        return surface.Save(path);
    }
    void Key(UINT key)
    {
        const LPARAM flags = 1 | (MapVirtualKeyW(key, MAPVK_VK_TO_VSC) << 16) |
            ((key == VK_UP || key == VK_DOWN || key == VK_RIGHT || key == VK_LEFT) ? (1 << 24) : 0);
        PostMessageW(navigation->owner, WM_KEYDOWN, key, flags);
        PostMessageW(navigation->owner, WM_KEYUP, key, flags | static_cast<LPARAM>(0xc0000000U));
    }
    void CALLBACK Navigate(HWND, UINT, UINT_PTR, DWORD)
    {
        auto& test = *navigation;
        if (test.mode == 1) { Key(VK_ESCAPE); return; }
        if (test.mode == 2) {
            ++test.step;
            test.passed &= Capture(test.owner, test.popup,
                test.output / (test.prefix + L"-sound.bmp"));
            Key(VK_ESCAPE);
            return;
        }
        HMENU child = GetSubMenu(test.popup, 6);
        HMENU grandchild = GetSubMenu(child, 0);
        HMENU custom = test.mode == 3 ? GetSubMenu(grandchild, 2) : nullptr;
        std::printf("navigation_step=%d menus=%u first_state=%u parent_state=%u\n",
            test.step, MenuCount(), GetMenuState(test.popup, 0, MF_BYPOSITION),
            GetMenuState(test.popup, 2, MF_BYPOSITION));
        switch (test.step++) {
        case 0: Key(VK_DOWN); break;
        case 1:
            test.passed &= (GetMenuState(test.popup, 0, MF_BYPOSITION) & MF_HILITE) != 0;
            test.passed &= Capture(test.owner, test.popup, test.output / (test.prefix + L"-about.bmp"));
            for (int index = 0; index < 4; ++index) Key(VK_DOWN);
            break;
        case 2:
            test.passed &= (GetMenuState(test.popup, 6, MF_BYPOSITION) & MF_HILITE) != 0;
            Key(VK_RIGHT);
            break;
        case 3:
            test.passed &= MenuCount() == 2;
            Key(VK_RIGHT);
            break;
        case 4:
            test.passed &= MenuCount() == 3;
            test.frames &= FrameVisible(test.popup) && FrameVisible(child) && FrameVisible(grandchild);
            test.passed &= Capture(test.owner, test.popup, test.output / (test.prefix + L"-menu.bmp"));
            test.passed &= Capture(test.owner, child, test.output / (test.prefix + L"-methods.bmp"));
            test.passed &= Capture(test.owner, grandchild, test.output / (test.prefix + L"-commands.bmp"));
            test.passed &= CaptureLayers({ test.popup, child, grandchild },
                test.output / (test.prefix + L"-layers-light.bmp"), RGB(255, 255, 255));
            test.passed &= CaptureLayers({ test.popup, child, grandchild },
                test.output / (test.prefix + L"-layers-dark.bmp"), RGB(24, 24, 24));
            if (test.mode == 3) { Key(VK_DOWN); Key(VK_DOWN); Key(VK_RIGHT); break; }
            Key(VK_LEFT);
            break;
        case 5:
            test.passed &= MenuCount() == (test.mode == 3 ? 4U : 2U);
            if (test.mode == 3) {
                test.frames &= FrameVisible(test.popup) && FrameVisible(child) &&
                    FrameVisible(grandchild) && FrameVisible(custom);
                test.passed &= Capture(test.owner, custom, test.output / (test.prefix + L"-custom.bmp"));
                test.passed &= CaptureLayers({ test.popup, child, grandchild, custom },
                    test.output / (test.prefix + L"-layers-light.bmp"), RGB(255, 255, 255));
                test.passed &= CaptureLayers({ test.popup, child, grandchild, custom },
                    test.output / (test.prefix + L"-layers-dark.bmp"), RGB(24, 24, 24));
            }
            Key(VK_LEFT);
            break;
        case 6:
            test.passed &= MenuCount() == (test.mode == 3 ? 3U : 1U);
            if (test.mode == 3) Key(VK_LEFT);
            else { for (int index = 0; index < 4; ++index) Key(VK_UP); }
            break;
        case 7: if (test.mode == 3) { test.passed &= MenuCount() == 2; Key(VK_LEFT); } else Key(VK_RETURN); break;
        case 8: test.passed &= test.mode == 3 && MenuCount() == 1; EndMenu(); break;
        default: test.passed = false; EndMenu(); break;
        }
    }
    void CALLBACK Timeout(HWND, UINT, UINT_PTR, DWORD)
    {
        navigation->timedOut = true;
        EndMenu();
    }
    bool NavigateMenu(KeyKeyTSF::MenuStyle& style, HMENU popup, POINT point,
        const std::filesystem::path& output, const wchar_t* prefix, int mode)
    {
        const HWND owner = style.Owner();
        POINT cursor = {};
        GetCursorPos(&cursor);
        std::printf("navigation_start mode=%d point=%ld,%ld cursor=%ld,%ld modifiers=%d,%d,%d\n", mode,
            point.x, point.y, cursor.x, cursor.y, GetAsyncKeyState(VK_MENU) < 0,
            GetAsyncKeyState(VK_CONTROL) < 0, GetAsyncKeyState(VK_SHIFT) < 0);
        Navigation test = { &style, owner, popup, output, prefix, mode };
        navigation = &test;
        const UINT_PTR timeout = SetTimer(nullptr, 0, 5000, Timeout);
        const UINT_PTR tick = SetTimer(nullptr, 0, 100, Navigate);
        if (!timeout || !tick) {
            if (timeout) KillTimer(nullptr, timeout);
            if (tick) KillTimer(nullptr, tick);
            navigation = nullptr;
            return false;
        }
        const bool foreground = SetForegroundWindow(owner) != FALSE;
        std::printf("navigation_foreground mode=%d requested=%d active=%d\n", mode,
            foreground, GetForegroundWindow() == owner);
        const UINT selected = style.Track(popup, point,
            TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_NOANIMATION);
        PostMessageW(owner, WM_NULL, 0, 0);
        // TrackPopupMenu can return after the posted key-down that accepts an
        // item, before the matching key-up reaches this private test window.
        // Do not let that leftover test input cancel the next popup.
        MSG message = {};
        while (PeekMessageW(&message, owner, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE)) {}
        KillTimer(nullptr, tick);
        KillTimer(nullptr, timeout);
        navigation = nullptr;
        std::printf("navigation_mode=%d selected=%u timed_out=%d passed=%d steps=%d\n",
            mode, selected, test.timedOut, test.passed, test.step);
        Check(!KeyKeyTSF::MenuStyleTestAccess::Tracking(style), "frame_repainting_stops_after_menu_tracking");
        if (mode == 0 || mode == 3) Check(test.frames, "all_native_popup_frames_visible_including_custom_fourth_level");
        return !test.timedOut && test.passed && (mode != 2 || test.step > 0) &&
            selected == (mode == 0 ? static_cast<UINT>(IDM_ABOUT) : 0U);
    }
}

int wmain(int argc, wchar_t** argv)
{
    using namespace KeyKeyTSF;
    if (argc != 2) return 2;
    g_moduleInstance = GetModuleHandleW(nullptr);
    FunctionMenu::SetTestSettingsKey(L"Software\\OpenTPM\\Tests\\RecoveryMenuStyle-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    const std::wstring soundRegistry = L"Software\\OpenTPM\\Tests\\SoundMenuStyle-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    wchar_t temp[MAX_PATH] = {}, windowsDirectory[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, temp) || !GetWindowsDirectoryW(windowsDirectory, MAX_PATH)) return 2;
    const auto sounds = std::filesystem::path(temp) / (L"OpenTPM-MenuStyle-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!std::filesystem::create_directory(sounds)) return 2;
    const auto defaultSound = sounds / L"Windows Critical Stop.wav", customSound = sounds / L"custom.wav";
    std::filesystem::copy_file(std::filesystem::path(windowsDirectory) / L"Media\\Windows Critical Stop.wav", defaultSound);
    ErrorSound::SetTestStorage(sounds.wstring(), soundRegistry);
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    HIGHCONTRASTW contrast = { sizeof(contrast) };
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
    const bool highContrast = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
    const COLORREF gray = highContrast ? GetSysColor(COLOR_MENU) : RGB(134, 134, 134);
    const COLORREF black = highContrast ? GetSysColor(COLOR_MENUTEXT) : RGB(0, 0, 0);
    const COLORREF blue = highContrast ? GetSysColor(COLOR_HIGHLIGHT) : RGB(0, 69, 196);
    const COLORREF white = highContrast ? GetSysColor(COLOR_HIGHLIGHTTEXT) : RGB(255, 255, 255);
    const COLORREF disabled = highContrast ? GetSysColor(COLOR_GRAYTEXT) : RGB(96, 96, 96);
    const COLORREF separatorHighlight = highContrast ? GetSysColor(COLOR_3DHILIGHT) : RGB(182, 182, 182);
    const COLORREF separatorShadow = highContrast ? GetSysColor(COLOR_3DSHADOW) : RGB(108, 108, 108);
    const COLORREF globalMenu = GetSysColor(COLOR_MENU);
    BOOL globalShadow = FALSE;
    SystemParametersInfoW(SPI_GETDROPSHADOW, 0, &globalShadow, 0);
    RECT work = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const POINT point = { work.left + 60, work.top + 60 };

    for (int variant = 0; variant < 4; ++variant) {
        const int language = variant / 2;
        const bool custom = variant % 2 != 0;
        if (custom) std::filesystem::copy_file(defaultSound, customSound);
        Check(ErrorSound::SetEnabled(!custom) && ErrorSound::SetFileName(custom ?
            L"custom.wav" : L"Windows Critical Stop.wav"), "set_isolated_default_or_custom_disabled_visual_state");
        HMENU root = FunctionMenu::Load(language == 0 ?
            FunctionMenu::Language::TraditionalChinese : FunctionMenu::Language::English);
        HMENU popup = GetSubMenu(root, 0);
        std::vector<Item> before;
        Read(popup, before);
        HWND owner = nullptr;
        {
            MenuStyle style;
            Check(style.Initialize(popup, point) == S_OK, "style_owner_initializes");
            owner = style.Owner();
            std::vector<Item> items;
            Read(popup, items);
            bool preserved = before.size() == 18 && items.size() == before.size();
            bool styled = preserved, measured = preserved, colors = preserved;
            for (size_t index = 0; index < items.size(); ++index) {
                const auto& item = items[index];
                if (index < before.size()) {
                    const auto& original = before[index];
                    preserved &= item.label == original.label && item.info.wID == original.info.wID &&
                        item.info.fState == original.info.fState && item.info.hSubMenu == original.info.hSubMenu;
                }
                styled &= (item.info.fType & MFT_OWNERDRAW) && item.info.dwItemData;
                MENUINFO info = { sizeof(info) };
                info.fMask = MIM_BACKGROUND;
                LOGBRUSH brush = {};
                styled &= GetMenuInfo(item.menu, &info) &&
                    GetObjectW(info.hbrBack, sizeof(brush), &brush) && brush.lbColor == gray;
                MEASUREITEMSTRUCT measure = {};
                measure.CtlType = ODT_MENU;
                measure.itemID = item.info.wID;
                measure.itemData = item.info.dwItemData;
                const bool separator = (item.info.fType & MFT_SEPARATOR) != 0;
                measured &= SendMessageW(owner, WM_MEASUREITEM, 0, reinterpret_cast<LPARAM>(&measure)) &&
                    (separator ? measure.itemWidth > 0 && measure.itemWidth < 1000 :
                        measure.itemWidth > 32 && measure.itemWidth < 1000) &&
                    measure.itemHeight > (separator ? 2U : 10U) && measure.itemHeight < 200;
                if (!measure.itemWidth || !measure.itemHeight) { colors = false; continue; }
                Surface surface(measure.itemWidth, measure.itemHeight);
                const bool unavailable = (item.info.fState & MFS_DISABLED) != 0;
                if (separator) {
                    colors &= Draw(owner, item, surface, 0, measure.itemWidth, measure.itemHeight) &&
                        GetPixel(surface.dc, 0, 0) == gray &&
                        surface.Contains(separatorHighlight, measure.itemWidth, measure.itemHeight) &&
                        surface.Contains(separatorShadow, measure.itemWidth, measure.itemHeight);
                }
                else {
                    colors &= Draw(owner, item, surface, unavailable ? ODS_DISABLED : 0,
                        measure.itemWidth, measure.itemHeight) && GetPixel(surface.dc, 0, 0) == gray &&
                        surface.Contains(unavailable ? disabled : black, measure.itemWidth, measure.itemHeight);
                    colors &= Draw(owner, item, surface, ODS_SELECTED | (unavailable ? ODS_DISABLED : 0),
                        measure.itemWidth, measure.itemHeight) && GetPixel(surface.dc, 0, 0) == (unavailable ? gray : blue) &&
                        surface.Contains(unavailable ? disabled : white, measure.itemWidth, measure.itemHeight);
                }
            }
            Check(preserved, "all_18_labels_ids_states_and_submenus_preserved");
            Check(styled, "all_levels_ownerdrawn_with_gray_background");
            Check(measured, "all_labels_measured_for_system_menu_font");
            Check(colors, "normal_selected_disabled_pixel_colors");
            Surface surface(400, 80);
            SetTextColor(surface.dc, RGB(1, 2, 3));
            SetBkColor(surface.dc, RGB(4, 5, 6));
            SetBkMode(surface.dc, OPAQUE);
            const HGDIOBJ font = GetCurrentObject(surface.dc, OBJ_FONT);
            Check(Draw(owner, items.front(), surface, ODS_SELECTED, 400, 80) &&
                GetTextColor(surface.dc) == RGB(1, 2, 3) && GetBkColor(surface.dc) == RGB(4, 5, 6) &&
                GetBkMode(surface.dc) == OPAQUE && GetCurrentObject(surface.dc, OBJ_FONT) == font,
                "draw_restores_host_device_context");
            const wchar_t* prefix = language == 0 ? (custom ? L"ch-custom" : L"ch") :
                (custom ? L"en-custom" : L"en");
            for (UINT dpi : { 96U, 120U, 144U, 192U }) {
                Surface frame(180, 100);
                RECT rect = { 0, 0, 180, 100 };
                SetDCBrushColor(frame.dc, gray);
                FillRect(frame.dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                MenuStyleTestAccess::Frame(style, frame.dc, rect, dpi);
                const int edge = MulDiv(1, dpi, 96);
                Check(GetPixel(frame.dc, 90, 0) == MenuStyleTestAccess::Highlight(style) &&
                    GetPixel(frame.dc, 0, 50) == MenuStyleTestAccess::Highlight(style) &&
                    GetPixel(frame.dc, 90, 99) == MenuStyleTestAccess::Shadow(style) &&
                    GetPixel(frame.dc, 179, 50) == MenuStyleTestAccess::Shadow(style) &&
                    GetPixel(frame.dc, edge, edge) == gray && GetPixel(frame.dc, 90, edge) == gray,
                    "one_dip_frame_does_not_paint_over_content_at_100_125_150_200_percent");
            }
            Check(NavigateMenu(style, popup, point, output, prefix, 0), "native_keyboard_submenus_and_enter");
            Check(NavigateMenu(style, popup, point, output, prefix, 1), "native_escape_cancels");
            Check(NavigateMenu(style, GetSubMenu(GetSubMenu(popup, 6), 0), point,
                output, prefix, 2), "native_sound_submenu_preview");
            Check(NavigateMenu(style, popup, { work.right - 20, work.top + 60 }, output,
                (std::wstring(prefix) + L"-overlap").c_str(), 3), "native_four_level_left_opening_sound_settings");
            DestroyMenu(root);
        }
        Check(!IsWindow(owner), "popup_owner_is_destroyed");
        if (custom) std::filesystem::remove(customSound);
    }
    const DWORD handles = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    const DWORD windows = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    for (int index = 0; index < 30; ++index) {
        HMENU root = FunctionMenu::Load(FunctionMenu::Language::English);
        {
            MenuStyle style;
            if (FAILED(style.Initialize(GetSubMenu(root, 0), point))) ++failures;
            DestroyMenu(root);
        }
    }
    Check(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) == handles, "repeated_popups_do_not_leak_gdi_handles");
    Check(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) == windows, "repeated_popups_do_not_leak_user_handles");
    Check(GetSysColor(COLOR_MENU) == globalMenu, "windows_global_palette_is_unchanged");
    BOOL shadowAfter = FALSE;
    Check(SystemParametersInfoW(SPI_GETDROPSHADOW, 0, &shadowAfter, 0) && shadowAfter == globalShadow,
        "windows_global_shadow_setting_is_unchanged");
    Check(RegDeleteKeyExW(HKEY_CURRENT_USER, soundRegistry.c_str(), KEY_WOW64_64KEY, 0) == ERROR_SUCCESS,
        "only_owned_sound_visual_test_settings_removed");
    ErrorSound::SetTestStorage({}, {});
    std::filesystem::remove(defaultSound);
    Check(std::filesystem::remove(sounds), "only_owned_sound_visual_test_files_removed");
    std::printf("high_contrast=%d cases=%u failures=%u\n", highContrast, cases, failures);
    return failures ? 1 : 0;
}
