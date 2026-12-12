#include "CompositionHintWindow.h"
#include <cstdio>

HINSTANCE g_moduleInstance = nullptr;

namespace KeyKeyTSF
{
    struct CompositionHintWindowTestAccess
    {
        static bool Create(CompositionHintWindow* hint)
        {
            // A hidden synthetic window supplies geometry only. Never show it,
            // activate an application, or inspect a real input field.
            hint->m_window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP,
                0, 0, 200, 40, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            return hint->m_window != nullptr;
        }
        static void Paint(CompositionHintWindow* hint, HDC device, bool error)
        {
            hint->m_text = L"AB 日月";
            hint->m_compositionError = error;
            hint->Paint(device);
        }
        static bool Cleared(const CompositionHintWindow& hint)
        { return hint.m_text.empty() && !hint.m_compositionError; }
    };
}

int main()
{
    using KeyKeyTSF::CompositionHintWindowTestAccess;
    KeyKeyTSF::CompositionHintWindow hint;
    if (!CompositionHintWindowTestAccess::Create(&hint))
        return 2;
    HDC device = CreateCompatibleDC(nullptr);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = 200;
    info.bmiHeader.biHeight = -40;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(device, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!device || !bitmap) {
        if (bitmap) DeleteObject(bitmap);
        if (device) DeleteDC(device);
        return 2;
    }
    HGDIOBJ oldBitmap = SelectObject(device, bitmap);
    unsigned int cases = 0;
    unsigned int failures = 0;
    const auto check = [&](bool passed, const char* name) {
        ++cases;
        std::printf("case=%s passed=%d\n", name, passed);
        if (!passed) ++failures;
    };
    CompositionHintWindowTestAccess::Paint(&hint, device, true);
    check(GetTextColor(device) == RGB(139, 0, 0), "exact_requested_dark_red");
    check(GetPixel(device, 3, 3) == RGB(48, 48, 48), "error_preserves_background");
    unsigned int redPixels = 0;
    for (int y = 2; y < 38; ++y) {
        for (int x = 8; x < 192; ++x) {
            const COLORREF pixel = GetPixel(device, x, y);
            if (GetRValue(pixel) > GetGValue(pixel) + 10 &&
                GetRValue(pixel) > GetBValue(pixel) + 10)
                ++redPixels;
        }
    }
    check(redPixels > 0, "text_is_actually_rendered_red");
    CompositionHintWindowTestAccess::Paint(&hint, device, false);
    check(GetTextColor(device) == RGB(242, 242, 242), "valid_prefix_restores_normal_color");
    check(GetPixel(device, 3, 3) == RGB(48, 48, 48), "normal_background_unchanged");
    CompositionHintWindowTestAccess::Paint(&hint, device, true);
    hint.Hide();
    check(CompositionHintWindowTestAccess::Cleared(hint), "hide_clears_text_and_error_flag");
    CompositionHintWindowTestAccess::Paint(&hint, device, false);
    check(GetTextColor(device) == RGB(242, 242, 242), "next_composition_has_no_stale_red");
    SelectObject(device, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(device);
    std::printf("hint_error_cases=%u failures=%u\n", cases, failures);
    return failures ? 1 : 0;
}
