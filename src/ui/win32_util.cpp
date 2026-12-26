#include "win32_util.h"

#include <cwchar>

namespace payroll::ui::win32 {
namespace {

constexpr UINT kReferenceDpi = 96;
constexpr int kFallbackPointSize = 9;
constexpr int kTitleExtraPoints = 5;
constexpr wchar_t kFallbackFaceName[] = L"Segoe UI";

// 读取系统消息字体（NONCLIENTMETRICS::lfMessageFont），失败时退回 9pt Segoe UI。
LOGFONTW QueryMessageLogFont() noexcept {
    LOGFONTW lf{};
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);

    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0) != FALSE) {
        lf = metrics.lfMessageFont;
    }

    if (lf.lfFaceName[0] == L'\0') {
        const int systemDpi = static_cast<int>(GetSystemDpi());
        lf.lfHeight = -MulDiv(kFallbackPointSize, systemDpi, 72);
        lf.lfWeight = FW_NORMAL;
        lf.lfCharSet = DEFAULT_CHARSET;
        (void)wcscpy_s(lf.lfFaceName, kFallbackFaceName);
    }
    if (lf.lfHeight == 0) {
        lf.lfHeight = -MulDiv(kFallbackPointSize, static_cast<int>(GetSystemDpi()), 72);
    }
    return lf;
}

// 将系统提供的消息字体换算为基准磅值，再按目标 DPI 生成指定字重/额外磅值的字体。
// 这样在主显示器非 96 DPI（如 125% / 150%）时不会出现二次放大。
HFONT CreateScaledFont(UINT dpi, int extraPoints, LONG weight) noexcept {
    if (dpi == 0) {
        dpi = kReferenceDpi;
    }

    const int systemDpi = static_cast<int>(GetSystemDpi());
    const LOGFONTW base = QueryMessageLogFont();
    const int basePixelHeight = (base.lfHeight < 0) ? -base.lfHeight : base.lfHeight;

    int pointSize = MulDiv(basePixelHeight, 72, systemDpi);
    if (pointSize <= 0) {
        pointSize = kFallbackPointSize;
    }

    LOGFONTW lf = base;
    lf.lfHeight = -MulDiv(pointSize + extraPoints, static_cast<int>(dpi), 72);
    lf.lfWeight = weight;
    if (lf.lfQuality == 0) {
        lf.lfQuality = DEFAULT_QUALITY;
    }
    return CreateFontIndirectW(&lf);
}

}  // namespace

UINT GetSystemDpi() noexcept {
    const HDC screenDc = GetDC(nullptr);
    if (screenDc == nullptr) {
        return kReferenceDpi;
    }
    const int dpi = GetDeviceCaps(screenDc, LOGPIXELSY);
    ReleaseDC(nullptr, screenDc);
    return (dpi > 0) ? static_cast<UINT>(dpi) : kReferenceDpi;
}

UINT GetWindowDpi(HWND hwnd) noexcept {
    if (hwnd != nullptr) {
        const UINT dpi = GetDpiForWindow(hwnd);
        if (dpi != 0) {
            return dpi;
        }
    }
    const UINT systemDpi = GetDpiForSystem();
    return (systemDpi != 0) ? systemDpi : kReferenceDpi;
}

int ScaleDip(int dip, UINT dpi) noexcept {
    if (dpi == 0) {
        dpi = kReferenceDpi;
    }
    return MulDiv(dip, static_cast<int>(dpi), static_cast<int>(kReferenceDpi));
}

HFONT CreateUiFont(UINT dpi) noexcept {
    return CreateScaledFont(dpi, 0, FW_NORMAL);
}

HFONT CreateTitleFont(UINT dpi) noexcept {
    return CreateScaledFont(dpi, kTitleExtraPoints, FW_BOLD);
}

void SetControlFont(HWND control, HFONT font) noexcept {
    if (control == nullptr || font == nullptr) {
        return;
    }
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), MAKELPARAM(TRUE, 0));
}

}  // namespace payroll::ui::win32
