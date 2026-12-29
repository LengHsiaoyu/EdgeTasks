#pragma once
#include <windows.h>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace et {
enum class ThemeMode { System, Light, Dark };
ThemeMode parseTheme(std::string_view value);
const char* themeKey(ThemeMode mode);
bool systemUsesDarkTheme();
enum class CloseMode { Ask, Tray, Exit };
CloseMode parseCloseMode(std::string_view value);
const char* closeModeKey(CloseMode mode);

enum class AccentPalette { Green, Blue, Violet, Amber };
AccentPalette parseAccentPalette(std::string_view value);
const char* accentPaletteKey(AccentPalette palette);
// UI-thread selection shared by the main panel and newly opened dialog skins.
AccentPalette uiAccentPalette();
void setUiAccentPalette(AccentPalette palette);
std::optional<COLORREF> parseAccentColor(std::wstring_view value); // HEX or RGB input
std::string customAccentKey(COLORREF color); // canonical #RRGGBB for ui.accent
std::optional<COLORREF> uiCustomAccent();
void setUiAccentPreference(std::string_view value); // preset key or #RRGGBB

struct UiColors {
    COLORREF bg, card, primary, selected, warning, ink, muted, strongBorder, border, soft, hover, accentText;
    COLORREF primaryHover, stripBg, stripBadge;
    COLORREF primaryInk = RGB(255,255,255);
    COLORREF stripInk = RGB(255,255,255);
    COLORREF stripMuted = RGB(214,239,231);
};
struct UiColorRole {
    const char* key;
    const wchar_t* label;
    COLORREF UiColors::*member;
};
inline constexpr std::array uiColorRoles{
    UiColorRole{"bg", L"面板背景", &UiColors::bg},
    UiColorRole{"card", L"卡片与输入框", &UiColors::card},
    UiColorRole{"primary", L"主按钮与强调", &UiColors::primary},
    UiColorRole{"primaryHover", L"主按钮悬停", &UiColors::primaryHover},
    UiColorRole{"primaryInk", L"主按钮文字与图标", &UiColors::primaryInk},
    UiColorRole{"selected", L"选中项背景", &UiColors::selected},
    UiColorRole{"accentText", L"强调文字", &UiColors::accentText},
    UiColorRole{"ink", L"正文文字", &UiColors::ink},
    UiColorRole{"muted", L"次要文字", &UiColors::muted},
    UiColorRole{"warning", L"提醒文字", &UiColors::warning},
    UiColorRole{"border", L"细边框与分隔线", &UiColors::border},
    UiColorRole{"strongBorder", L"控件边框", &UiColors::strongBorder},
    UiColorRole{"soft", L"标题栏与已完成项", &UiColors::soft},
    UiColorRole{"hover", L"列表悬停背景", &UiColors::hover},
    UiColorRole{"stripBg", L"边栏背景", &UiColors::stripBg},
    UiColorRole{"stripInk", L"边栏标题文字", &UiColors::stripInk},
    UiColorRole{"stripMuted", L"边栏次要文字", &UiColors::stripMuted},
    UiColorRole{"stripBadge", L"边栏徽标", &UiColors::stripBadge},
};
using UiColorOverrides = std::array<std::optional<COLORREF>, uiColorRoles.size()>;
constexpr const char* uiColorPrefKey(bool dark) { return dark ? "ui.colors.dark" : "ui.colors.light"; }
UiColorOverrides parseUiColorOverrides(std::string_view value);
std::optional<COLORREF> parseUiRoleHex(std::wstring_view value);
std::string uiColorOverridesKey(const UiColorOverrides& overrides);
const UiColorOverrides& uiColorOverrides(bool dark);
void setUiColorOverrides(bool dark, const UiColorOverrides& overrides);
const UiColors& uiBaseColors(bool dark); // selected accent without role overrides
UiColors resolveUiColors(const UiColors& base, const UiColorOverrides& overrides);
bool hasLowUiColorContrast(const UiColors& base, const UiColors& colors);
const UiColors& uiColors(bool dark);
const UiColors& uiColors(bool dark, AccentPalette palette);
UiColors customUiColors(bool dark, COLORREF color);

// Returns the raw selected color on Apply; preview and Cancel don't change the active palette.
std::optional<COLORREF> showAccentPicker(HWND owner, int dpi, bool dark);
// Returns a draft only on Apply. An empty override array resets all roles in this mode.
// std::optional<UiColorOverrides> showColorRoleEditor(HWND owner, int dpi, bool dark);

// Shared edge/corner drag for frameless top-level and embedded windows.
struct EdgeResize {
    static int hit(HWND h, POINT p, int grip);
    static bool cursor(int edges);
    bool begin(HWND h, POINT p, int grip);
    void move(HWND h, POINT p, SIZE minimum) const;
    bool end(HWND h);
    int edges = 0;
    RECT start{};
    POINT pointer{};
};
void updateRoundRegion(HWND h, int diameter);

// Shared chrome for popups; editable fields and buttons keep native Win32 input and accessibility.
class DialogSkin {
public:
    DialogSkin(int dpi, bool dark, std::wstring_view title, std::wstring_view subtitle,
               bool useDefaultColors = false);
    ~DialogSkin();
    DialogSkin(const DialogSkin&) = delete;
    void attach(HWND hwnd, bool draggable = true);
    void paint(HDC dc, RECT client) const;
    HWND control(const wchar_t* cls, const wchar_t* caption, DWORD style, int x, int y, int w, int h, int id = 0);
    HWND label(const wchar_t* caption, int x, int y, int w, int h, int id = 0);
    HWND edit(int id, int x, int y, int w, int h, bool multiline = false);
    HWND button(const wchar_t* caption, int id, int x, int y, int w, int h, bool primary = false);
    void markPrimary(HWND button, bool primary);
    void styleList(HWND list);
    int px(int value) const { return MulDiv(value, dpi_, 96); }
private:
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR);
    void drawItem(const DRAWITEMSTRUCT& item);
    void endDrag(HWND hwnd);
    void dragTo(HWND hwnd, POINT pointer);
    void resizeContents(HWND hwnd);
    EdgeResize resize_;
    int dpi_, initialDpi_;
    SIZE initialSize_{};
    struct Part { HWND hwnd; RECT rect; int rowHeight; };
    std::vector<Part> parts_;
    const UiColors colors_;
    std::wstring title_, subtitle_;
    HWND hwnd_ = nullptr;
    POINT dragOffset_{};
    bool dragging_ = false;
    bool draggable_ = true;
    HFONT body_, heading_;
    HBRUSH bg_, card_;
};
HWND createSkinnedPopup(HWND owner, HINSTANCE inst, const wchar_t* cls, const wchar_t* caption,
                        int widthPx, int heightPx, const RECT* anchor = nullptr);
int fitDialogDpi(HWND owner, int dpi, int widthDip, int heightDip);
HWND activeEmbeddedModal(HWND owner);
void runEmbeddedModal(HWND window, HWND initialFocus,
                      const std::function<bool(const MSG&)>& onMessage = {});
// Returns whether permission was given, without exposing the desktop or modifying data itself.
int showThemedChoice(HWND owner, int dpi, bool dark, const wchar_t* title, const wchar_t* description,
                     const wchar_t* primary, const wchar_t* secondary = nullptr, bool* remember = nullptr);
}
