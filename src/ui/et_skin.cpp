#include "et_skin.hpp"
#include "../platform/et_platform.hpp"
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace et {
ThemeMode parseTheme(std::string_view s) {
    return s == "light" ? ThemeMode::Light : s == "dark" ? ThemeMode::Dark : ThemeMode::System;
}
const char* themeKey(ThemeMode mode) {
    return mode == ThemeMode::Light ? "light" : mode == ThemeMode::Dark ? "dark" : "system";
}
bool systemUsesDarkTheme() {
    DWORD light = 1, size = sizeof(light);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) == ERROR_SUCCESS && light == 0;
}
CloseMode parseCloseMode(std::string_view s) {
    return s == "tray" ? CloseMode::Tray : s == "exit" ? CloseMode::Exit : CloseMode::Ask;
}
const char* closeModeKey(CloseMode mode) {
    return mode == CloseMode::Tray ? "tray" : mode == CloseMode::Exit ? "exit" : "ask";
}
namespace {
struct AccentTones { COLORREF primary, hover, selected, text, stripBadge; };

// 背景、卡片及语义色仍仅由浅/深模式决定。小条底色保留旧主题的主色值。
constexpr UiColors lightColors(AccentTones a) {
    return {RGB(245,248,247), RGB(255,255,255), a.primary, a.selected,
        RGB(155,66,20), RGB(25,40,37), RGB(81,103,97), RGB(131,154,146), RGB(219,229,224),
        RGB(237,243,241), RGB(230,238,235), a.text, a.hover, RGB(17,90,73), a.stripBadge};
}
constexpr UiColors darkColors(AccentTones a) {
    return {RGB(20,30,28), RGB(29,42,38), a.primary, a.selected,
        RGB(255,179,120), RGB(232,242,237), RGB(178,201,191), RGB(124,158,145), RGB(59,80,73),
        RGB(34,49,44), RGB(39,59,53), a.text, a.hover, RGB(26,103,83), a.stripBadge};
}

struct Palette { AccentPalette id; const char* key; UiColors light, dark; };
constexpr Palette palettes[]{
    {AccentPalette::Green, "green",
        lightColors({RGB(17,90,73), RGB(12,70,56), RGB(222,241,234), RGB(17,90,73), RGB(42,111,95)}),
        darkColors({RGB(26,103,83), RGB(12,70,56), RGB(39,71,61), RGB(154,227,199), RGB(42,111,95)})},
    {AccentPalette::Blue, "blue",
        lightColors({RGB(29,79,152), RGB(22,60,119), RGB(221,235,253), RGB(26,69,134), RGB(42,84,150)}),
        darkColors({RGB(44,96,169), RGB(33,75,136), RGB(39,58,87), RGB(166,204,255), RGB(49,95,163)})},
    {AccentPalette::Violet, "violet",
        lightColors({RGB(99,58,147), RGB(74,43,115), RGB(239,229,251), RGB(87,50,135), RGB(108,68,151)}),
        darkColors({RGB(119,72,166), RGB(96,54,138), RGB(64,47,85), RGB(219,184,255), RGB(121,78,163)})},
    {AccentPalette::Amber, "amber",
        lightColors({RGB(120,74,14), RGB(92,55,9), RGB(250,234,206), RGB(108,63,8), RGB(133,82,22)}),
        darkColors({RGB(139,87,26), RGB(110,66,15), RGB(76,56,34), RGB(255,207,139), RGB(144,94,34)})},
};
AccentPalette activeAccent = AccentPalette::Green;
std::optional<COLORREF> activeCustom;
UiColors customLight{}, customDark{};
std::array<UiColorOverrides,2> activeOverrides{};
std::array<UiColors,2> effectiveColors{palettes[0].light,palettes[0].dark};

void refreshUiColors(bool dark) {
    effectiveColors[dark]=resolveUiColors(uiBaseColors(dark),activeOverrides[dark]);
}

template<class Char>
std::optional<COLORREF> parseHex(std::basic_string_view<Char> text, bool allowShort) {
    if (text.size()!=6 && !(allowShort && text.size()==3)) return {};
    unsigned value=0;
    for (const auto ch:text) {
        const int digit=ch>='0' && ch<='9' ? ch-'0' : ch>='a' && ch<='f' ? ch-'a'+10 :
                        ch>='A' && ch<='F' ? ch-'A'+10 : -1;
        if (digit<0) return {};
        value=(value<<4) | unsigned(digit);
    }
    if (text.size()==3) return RGB((value>>8)*17,((value>>4)&15)*17,(value&15)*17);
    return RGB(value>>16,(value>>8)&255,value&255);
}

std::wstring_view trimColorEntry(std::wstring_view text) {
    constexpr auto spaces=L" \t\r\n\u00a0\u3000";
    const auto first=text.find_first_not_of(spaces);
    return first==text.npos ? std::wstring_view{} : text.substr(first,text.find_last_not_of(spaces)-first+1);
}

constexpr COLORREF black=RGB(0,0,0), white=RGB(255,255,255);
constexpr double textContrast=4.5;
constexpr double maxForWhite=1.05/textContrast-.05;

COLORREF blend(COLORREF from,COLORREF to,int amount) {
    const auto channel=[&](int a,int b) { return (a*(100-amount)+b*amount+50)/100; };
    return RGB(channel(GetRValue(from),GetRValue(to)),channel(GetGValue(from),GetGValue(to)),
               channel(GetBValue(from),GetBValue(to)));
}

double luminance(COLORREF color) {
    const auto linear=[](int byte) {
        const double s=byte/255.0;
        return s<=.04045 ? s/12.92 : std::pow((s+.055)/1.055,2.4);
    };
    return .2126*linear(GetRValue(color))+.7152*linear(GetGValue(color))+.0722*linear(GetBValue(color));
}

// Blend only as far as needed, so even very light/dark entries keep their hue where possible.
COLORREF fitLuminance(COLORREF color,double low,double high) {
    const auto original=luminance(color);
    if (original>=low && original<=high) return color;
    const auto target=original<low ? white : black;
    for (int p=1;p<100;++p) {
        const auto next=blend(color,target,p);
        const auto y=luminance(next);
        if (y>=low && y<=high) return next;
    }
    // An extreme is attainable for an unbounded end. Otherwise use the center of the allowed range.
    if (low<=0 || high>=1) return target;
    const auto linear=(low+high)/2;
    const auto srgb=linear<=.0031308 ? linear*12.92 : 1.055*std::pow(linear,1/2.4)-.055;
    const auto gray=static_cast<int>(std::lround(srgb*255));
    return RGB(gray,gray,gray);
}

const Palette& paletteFor(AccentPalette id) {
    for (const auto& palette : palettes)
        if (palette.id == id) return palette;
    return palettes[0];
}
}  // namespace

AccentPalette parseAccentPalette(std::string_view value) {
    for (const auto& palette : palettes)
        if (value == palette.key) return palette.id;
    return palettes[0].id;
}
const char* accentPaletteKey(AccentPalette palette) { return paletteFor(palette).key; }
AccentPalette uiAccentPalette() { return activeAccent; }
void setUiAccentPalette(AccentPalette palette) {
    activeAccent=paletteFor(palette).id;
    activeCustom.reset();
    refreshUiColors(false);
    refreshUiColors(true);
}
const UiColors& uiColors(bool dark, AccentPalette palette) {
    const auto& p = paletteFor(palette);
    return dark ? p.dark : p.light;
}
const UiColors& uiBaseColors(bool dark) {
    if (activeCustom) return dark ? customDark : customLight;
    return uiColors(dark,uiAccentPalette());
}
const UiColors& uiColors(bool dark) { return effectiveColors[dark]; }

UiColorOverrides parseUiColorOverrides(std::string_view value) {
    UiColorOverrides overrides{};
    while (!value.empty()) {
        const auto end=value.find(';');
        const auto entry=value.substr(0,end);
        const auto equal=entry.find('=');
        if (equal!=entry.npos) {
            const auto hex=entry.substr(equal+1);
            if (hex.size()==7 && hex.front()=='#') {
                if (const auto color=parseHex(hex.substr(1),false)) {
                    const auto name=entry.substr(0,equal);
                    for (size_t i=0;i<uiColorRoles.size();++i)
                        if (name==uiColorRoles[i].key) { overrides[i]=color; break; }
                }
            }
        }
        if (end==value.npos) break;
        value.remove_prefix(end+1);
    }
    return overrides;
}

std::string uiColorOverridesKey(const UiColorOverrides& overrides) {
    std::string result;
    for (size_t i=0;i<overrides.size();++i) if (overrides[i]) {
        if (!result.empty()) result+=';';
        result+=uiColorRoles[i].key;
        result+='=';
        result+=customAccentKey(*overrides[i]);
    }
    return result;
}

const UiColorOverrides& uiColorOverrides(bool dark) { return activeOverrides[dark]; }
void setUiColorOverrides(bool dark,const UiColorOverrides& overrides) {
    activeOverrides[dark]=overrides;
    refreshUiColors(dark);
}
UiColors resolveUiColors(const UiColors& base,const UiColorOverrides& overrides) {
    auto colors=base;
    for (size_t i=0;i<overrides.size();++i)
        if (overrides[i]) colors.*uiColorRoles[i].member=*overrides[i];
    return colors;
}

std::optional<COLORREF> parseUiRoleHex(std::wstring_view value) {
    value=trimColorEntry(value);
    if (value.starts_with(L'#')) value.remove_prefix(1);
    return parseHex(value,false);
}

bool hasLowUiColorContrast(const UiColors& base,const UiColors& colors) {
    const auto low=[](COLORREF beforeText,COLORREF beforeBg,COLORREF text,COLORREF bg) {
        if (beforeText==text && beforeBg==bg) return false;
        const auto fg=luminance(text)+.05, surface=luminance(bg)+.05;
        return std::max(fg,surface)/std::min(fg,surface)<textContrast;
    };
    return low(base.ink,base.bg,colors.ink,colors.bg) || low(base.ink,base.card,colors.ink,colors.card) ||
           low(base.ink,base.soft,colors.ink,colors.soft) || low(base.ink,base.hover,colors.ink,colors.hover) ||
           low(base.ink,base.selected,colors.ink,colors.selected) || low(base.muted,base.bg,colors.muted,colors.bg) ||
           low(base.muted,base.card,colors.muted,colors.card) || low(base.warning,base.bg,colors.warning,colors.bg) ||
           low(base.accentText,base.selected,colors.accentText,colors.selected) ||
           low(base.accentText,base.card,colors.accentText,colors.card) ||
           low(base.primaryInk,base.primary,colors.primaryInk,colors.primary) ||
           low(base.primaryInk,base.primaryHover,colors.primaryInk,colors.primaryHover) ||
           low(base.primaryInk,base.stripBadge,colors.primaryInk,colors.stripBadge) ||
           low(base.stripInk,base.stripBg,colors.stripInk,colors.stripBg) ||
           low(base.stripMuted,base.stripBg,colors.stripMuted,colors.stripBg);
}

std::optional<COLORREF> parseAccentColor(std::wstring_view value) {
    value=trimColorEntry(value);
    if (value.starts_with(L'#')) return parseHex(value.substr(1),true);
    if (const auto hex=parseHex(value,false)) return hex;
    if (value.size()>=5 && (value[0]==L'r' || value[0]==L'R') && (value[1]==L'g' || value[1]==L'G') &&
        (value[2]==L'b' || value[2]==L'B') && value[3]==L'(' && value.back()==L')')
        value=value.substr(4,value.size()-5);
    unsigned rgb[3]{};
    for (int i=0;i<3;++i) {
        const auto comma=value.find_first_of(L",，");
        if ((comma==value.npos)!=(i==2)) return {};
        const auto component=trimColorEntry(value.substr(0,comma));
        if (component.empty() || component.size()>3) return {};
        for (const auto ch:component) {
            if (ch<L'0' || ch>L'9') return {};
            rgb[i]=rgb[i]*10+unsigned(ch-L'0');
        }
        if (rgb[i]>255) return {};
        if (i<2) value.remove_prefix(comma+1);
    }
    return RGB(rgb[0],rgb[1],rgb[2]);
}

std::string customAccentKey(COLORREF color) {
    constexpr auto digits="0123456789ABCDEF";
    std::string key="#";
    for (const auto channel:{GetRValue(color),GetGValue(color),GetBValue(color)}) {
        key+=digits[channel>>4];
        key+=digits[channel&15];
    }
    return key;
}

std::optional<COLORREF> uiCustomAccent() { return activeCustom; }
void setUiAccentPreference(std::string_view value) {
    if (value.starts_with('#')) if (const auto color=parseHex(value.substr(1),false)) {
        activeAccent=AccentPalette::Green;
        activeCustom=color;
        customLight=customUiColors(false,*color);
        customDark=customUiColors(true,*color);
        refreshUiColors(false);
        refreshUiColors(true);
        return;
    }
    setUiAccentPalette(parseAccentPalette(value));
}

UiColors customUiColors(bool dark,COLORREF color) {
    // Keep all neutral/semantic colors. Filled accents have fixed white labels and marks.
    auto result=uiColors(dark,AccentPalette::Green);
    const double card=luminance(result.card), bg=luminance(result.bg);
    const double minFill=dark ? 3*(std::max(card,bg)+.05)-.05 : 0;
    result.primary=fitLuminance(color,minFill,maxForWhite);
    const double y=luminance(result.primary);
    const auto hoverTarget=y<(dark ? (minFill+maxForWhite)/2 : .06) ? white : black;
    result.primaryHover=fitLuminance(blend(result.primary,hoverTarget,14),minFill,maxForWhite);
    result.stripBadge=fitLuminance(color,0,maxForWhite);
    if (result.stripBadge==result.stripBg) result.stripBadge=blend(result.stripBadge,black,24);

    // Tint the selection from the card, using a legible foreground tone to keep very pale/dark entries visible.
    const auto textTone=[&](double surface) {
        return dark ? fitLuminance(color,textContrast*(surface+.05)-.05,1) :
                      fitLuminance(color,0,(surface+.05)/textContrast-.05);
    };
    const auto surface=dark ? std::max(card,bg) : std::min(card,bg);
    result.selected=blend(result.card,textTone(surface),dark ? 26 : 16);
    const auto selected=luminance(result.selected);
    result.accentText=textTone(dark ? std::max(surface,selected) : std::min(surface,selected));
    return result;
}

static HFONT fontAt(int dpi, int size, int weight) {
    LOGFONTW f{}; f.lfHeight = -MulDiv(size,dpi,96); f.lfWeight = weight;
    f.lfQuality = CLEARTYPE_QUALITY; wcscpy_s(f.lfFaceName,L"Microsoft YaHei UI");
    return CreateFontIndirectW(&f);
}
static void surface(HDC dc, RECT r, int diameter, COLORREF bg, COLORREF border) {
    auto br = SelectObject(dc, GetStockObject(DC_BRUSH));
    auto pen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, bg); SetDCPenColor(dc, border);
    RoundRect(dc,r.left,r.top,r.right,r.bottom,diameter,diameter);
    SelectObject(dc,pen); SelectObject(dc,br);
}
namespace { enum { LeftEdge=1, RightEdge=2, TopEdge=4, BottomEdge=8 }; }
int EdgeResize::hit(HWND h,POINT p,int grip) {
    RECT r{};
    if (!GetClientRect(h,&r) || !PtInRect(&r,p)) return 0;
    return (p.x<grip ? LeftEdge : p.x>=r.right-grip ? RightEdge : 0) |
           (p.y<grip ? TopEdge : p.y>=r.bottom-grip ? BottomEdge : 0);
}
bool EdgeResize::cursor(int edges) {
    const int horizontal=edges&(LeftEdge|RightEdge), vertical=edges&(TopEdge|BottomEdge);
    if (!edges) return false;
    const auto name=horizontal && vertical ? ((edges==(LeftEdge|TopEdge) || edges==(RightEdge|BottomEdge)) ? IDC_SIZENWSE : IDC_SIZENESW)
                   : horizontal ? IDC_SIZEWE : IDC_SIZENS;
    SetCursor(LoadCursorW(nullptr,name));
    return true;
}
bool EdgeResize::begin(HWND h,POINT p,int grip) {
    const int edge=hit(h,p,grip);
    if (!edge || !GetWindowRect(h,&start) || !ClientToScreen(h,&p)) return false;
    SetCapture(h);
    if (GetCapture()!=h) return false;
    edges=edge;
    pointer=p;
    return true;
}
void EdgeResize::move(HWND h,POINT p,SIZE minimum) const {
    if (!edges || GetCapture()!=h || !ClientToScreen(h,&p)) return;
    const bool child=(GetWindowLongPtrW(h,GWL_STYLE)&WS_CHILD)!=0;
    const auto parent=child ? GetAncestor(h,GA_PARENT) : nullptr;
    RECT bounds{};
    if (parent) {
        if (!GetClientRect(parent,&bounds)) return;
        MapWindowPoints(parent,nullptr,reinterpret_cast<POINT*>(&bounds),2);
    } else {
        MONITORINFO info{sizeof(info)};
        if (!GetMonitorInfoW(MonitorFromRect(&start,MONITOR_DEFAULTTONEAREST),&info)) return;
        bounds=info.rcWork;
    }
    // Keep the opposite edge fixed and do not jump if the initial rectangle spans a work-area edge.
    bounds.left=std::min(bounds.left,start.left); bounds.top=std::min(bounds.top,start.top);
    bounds.right=std::max(bounds.right,start.right); bounds.bottom=std::max(bounds.bottom,start.bottom);
    const auto dx=p.x-pointer.x, dy=p.y-pointer.y;
    auto r=start;
    minimum.cx=std::min(minimum.cx,start.right-start.left);
    minimum.cy=std::min(minimum.cy,start.bottom-start.top);
    if (edges&LeftEdge) r.left=std::clamp(start.left+dx,bounds.left,start.right-minimum.cx);
    if (edges&RightEdge) r.right=std::clamp(start.right+dx,start.left+minimum.cx,bounds.right);
    if (edges&TopEdge) r.top=std::clamp(start.top+dy,bounds.top,start.bottom-minimum.cy);
    if (edges&BottomEdge) r.bottom=std::clamp(start.bottom+dy,start.top+minimum.cy,bounds.bottom);
    RECT current{};
    if (GetWindowRect(h,&current) && EqualRect(&r,&current)) return;
    if (parent) MapWindowPoints(nullptr,parent,reinterpret_cast<POINT*>(&r),2);
    SetWindowPos(h,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE|SWP_NOZORDER|SWP_DEFERERASE);
}
bool EdgeResize::end(HWND h) {
    if (!edges) return false;
    edges=0;
    if (GetCapture()==h) ReleaseCapture();
    return true;
}
void updateRoundRegion(HWND h,int diameter) {
    RECT r{};
    if (!GetClientRect(h,&r) || IsRectEmpty(&r)) return;
    const auto region=CreateRoundRectRgn(0,0,r.right+1,r.bottom+1,diameter,diameter);
    if (region && !SetWindowRgn(h,region,FALSE)) DeleteObject(region);
}
static void rememberDialogSize(HWND h);
constexpr int titleBottomDip=42;
DialogSkin::DialogSkin(int dpi, bool dark, std::wstring_view title, std::wstring_view subtitle, bool useDefaultColors)
    : dpi_(dpi), initialDpi_(dpi), colors_(useDefaultColors ? uiColors(dark,AccentPalette::Green) : uiColors(dark)),
      title_(title), subtitle_(subtitle),
      body_(fontAt(dpi,14,FW_NORMAL)), heading_(fontAt(dpi,22,FW_BOLD)),
      bg_(CreateSolidBrush(colors_.bg)), card_(CreateSolidBrush(colors_.card)) {}
DialogSkin::~DialogSkin() {
    if (hwnd_) { endDrag(hwnd_); RemoveWindowSubclass(hwnd_,proc,1); }
    DeleteObject(body_); DeleteObject(heading_); DeleteObject(bg_); DeleteObject(card_);
}
void DialogSkin::attach(HWND hwnd, bool draggable) {
    hwnd_ = hwnd;
    draggable_ = draggable;
    if (SetWindowSubclass(hwnd,proc,1,reinterpret_cast<DWORD_PTR>(this)))
        SetPropW(hwnd,L"ETPaintSkin",reinterpret_cast<HANDLE>(this));
    RECT r{}; GetClientRect(hwnd,&r);
    initialSize_={r.right,r.bottom};
    updateRoundRegion(hwnd,px(24));
    button(L"×",6550,MulDiv(r.right,96,dpi_)-38,10,28,28);
}
void DialogSkin::resizeContents(HWND h) {
    RECT r{}; GetClientRect(h,&r);
    if (!initialSize_.cx || !initialSize_.cy || IsRectEmpty(&r)) return;
    if (parts_.empty()) {
        for (HWND c=GetWindow(h,GW_CHILD); c; c=GetWindow(c,GW_HWNDNEXT)) {
            RECT box{}; GetWindowRect(c,&box);
            MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&box),2);
            wchar_t cls[16]{}; GetClassNameW(c,cls,16);
            int row=0;
            if (!lstrcmpiW(cls,L"LISTBOX")) row=int(SendMessageW(c,LB_GETITEMHEIGHT,0,0));
            if (!lstrcmpiW(cls,L"COMBOBOX")) {
                RECT dropped{};
                if (SendMessageW(c,CB_GETDROPPEDCONTROLRECT,0,reinterpret_cast<LPARAM>(&dropped)))
                    box.bottom=box.top+(dropped.bottom-dropped.top);
            }
            parts_.push_back({c,box,row});
        }
        if (parts_.empty()) return;
    }
    const int next=std::max(1L,std::min(r.right*initialDpi_/initialSize_.cx,r.bottom*initialDpi_/initialSize_.cy));
    if (next!=dpi_) {
        const auto body=fontAt(next,14,FW_NORMAL), heading=fontAt(next,22,FW_BOLD);
        dpi_=next;
        for (const auto& part:parts_) {
            SendMessageW(part.hwnd,WM_SETFONT,reinterpret_cast<WPARAM>(body),FALSE);
            if (part.rowHeight>0) SendMessageW(part.hwnd,LB_SETITEMHEIGHT,0,std::max(1,MulDiv(part.rowHeight,dpi_,initialDpi_)));
            wchar_t cls[8]{}; GetClassNameW(part.hwnd,cls,8);
            if (!lstrcmpiW(cls,L"EDIT")) SendMessageW(part.hwnd,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(px(6),px(6)));
        }
        DeleteObject(body_); DeleteObject(heading_);
        body_=body; heading_=heading;
    }
    const auto scale=[&](int n) { return MulDiv(n,dpi_,initialDpi_); };
    const auto xInset=(r.right-scale(initialSize_.cx))/2;
    const auto placement=[&](const Part& part) {
        const auto& b=part.rect;
        const auto x=GetDlgCtrlID(part.hwnd)==6550 ? r.right-px(38) : xInset+scale(b.left);
        const auto y=scale(b.top);
        return RECT{x,y,x+std::max(1,scale(b.right-b.left)),y+std::max(1,scale(b.bottom-b.top))};
    };
    // Previously, each SetWindowPos could repaint before the next control moved.
    constexpr UINT flags=SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOREDRAW|SWP_DEFERERASE;
    auto batch=BeginDeferWindowPos(int(parts_.size()));
    for (const auto& part:parts_) {
        if (!batch) break;
        const auto q=placement(part);
        batch=DeferWindowPos(batch,part.hwnd,nullptr,q.left,q.top,q.right-q.left,q.bottom-q.top,flags);
    }
    if (!batch || !EndDeferWindowPos(batch)) {
        for (const auto& part:parts_) {
            const auto q=placement(part);
            SetWindowPos(part.hwnd,nullptr,q.left,q.top,q.right-q.left,q.bottom-q.top,flags);
        }
    }
    updateRoundRegion(h,px(24));
    RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_NOERASE|RDW_ALLCHILDREN);
}
void DialogSkin::paint(HDC dc, RECT client) const {
    FillRect(dc,&client,bg_);
    // The title band separates layers; the outline only needs a neutral hairline.
    // surface(dc,client,px(24),colors_.accentText,colors_.accentText);
    surface(dc,client,px(24),colors_.strongBorder,colors_.strongBorder);
    auto interior=client;
    // const int stroke=std::max(1,px(2));
    const int stroke=std::max(1,px(1));
    InflateRect(&interior,-stroke,-stroke);
    if (!IsRectEmpty(&interior)) {
        const int rounding=std::max(1,px(24)-2*stroke);
        surface(dc,interior,rounding,colors_.bg,colors_.bg);
        if (const int saved=SaveDC(dc)) {
            IntersectClipRect(dc,interior.left,interior.top,interior.right,px(titleBottomDip));
            surface(dc,interior,rounding,colors_.soft,colors_.soft);
            RestoreDC(dc,saved);
        }
    }
    auto old = SelectObject(dc,heading_);
    SetBkMode(dc,TRANSPARENT); SetTextColor(dc,colors_.ink);
    RECT header{px(20),px(12),client.right-px(44),px(titleBottomDip)};
    DrawTextW(dc,title_.c_str(),-1,&header,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    SelectObject(dc,body_); SetTextColor(dc,colors_.muted);
    RECT subtitle{px(20),px(43),client.right-px(20),px(66)};
    DrawTextW(dc,subtitle_.c_str(),-1,&subtitle,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    SelectObject(dc,old);
}
HWND DialogSkin::control(const wchar_t* cls,const wchar_t* caption,DWORD style,int x,int y,int w,int h,int id) {
    HWND c = CreateWindowExW(0,cls,caption,WS_CHILD|WS_VISIBLE|style,px(x),px(y),px(w),px(h),hwnd_,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    if (c) SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(body_),FALSE);
    return c;
}
HWND DialogSkin::label(const wchar_t* s,int x,int y,int w,int h,int id) {
    return control(L"STATIC",s,SS_NOPREFIX,x,y,w,h,id);
}
HWND DialogSkin::edit(int id,int x,int y,int w,int h,bool multiline) {
    HWND e = control(L"EDIT",L"", WS_TABSTOP|(multiline ? ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL : ES_AUTOHSCROLL),x,y,w,h,id);
    if (e) SendMessageW(e,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(px(6),px(6)));
    return e;
}
HWND DialogSkin::button(const wchar_t* s,int id,int x,int y,int w,int h,bool primary) {
    HWND b = control(L"BUTTON",s,BS_OWNERDRAW|WS_TABSTOP,x,y,w,h,id);
    markPrimary(b,primary);
    return b;
}
void DialogSkin::markPrimary(HWND button,bool primary) {
    if (!button) return;
    if (primary) SetPropW(button,L"ETPrimary",reinterpret_cast<HANDLE>(1));
    else RemovePropW(button,L"ETPrimary");
    InvalidateRect(button,nullptr,FALSE);
}
void DialogSkin::styleList(HWND list) {
    if (!list) return;
    SendMessageW(list,LB_SETITEMHEIGHT,0,px(34));
}
void DialogSkin::drawItem(const DRAWITEMSTRUCT& item) {
#if defined(__MINGW32__)
    HDC dc = item.hDC;
#else
    HDC dc = item.hdc;
#endif
    auto r = item.rcItem;
    const int saved = SaveDC(dc);
    const bool hit = item.itemState & ODS_SELECTED, focus = item.itemState & ODS_FOCUS;
    const bool primary = item.CtlType == ODT_BUTTON && GetPropW(item.hwndItem,L"ETPrimary");
    const bool disabled = item.itemState & ODS_DISABLED;
    COLORREF bg = primary && !disabled ? colors_.primary : hit ? colors_.selected : colors_.card;
    if (item.CtlType == ODT_BUTTON) {
        FillRect(dc,&r,bg_);
        surface(dc,r,px(13),bg,focus ? colors_.accentText : primary && !disabled ? bg : colors_.strongBorder);
    } else {
        SetDCBrushColor(dc,bg); FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
    }
    wchar_t label[512]{};
    if (item.CtlType == ODT_LISTBOX) {
        if (item.itemID != UINT(-1)) {
            auto len = SendMessageW(item.hwndItem,LB_GETTEXTLEN,item.itemID,0);
            if (len >= 0 && len < 512) SendMessageW(item.hwndItem,LB_GETTEXT,item.itemID,(LPARAM)label);
        }
        InflateRect(&r,-px(10),0);
        if (focus) DrawFocusRect(dc,&r);
    } else {
        GetWindowTextW(item.hwndItem,label,512); InflateRect(&r,-px(4),0);
    }
    SelectObject(dc,body_); SetBkMode(dc,TRANSPARENT);
    // Primary labels previously always used white.
    SetTextColor(dc,primary && !disabled ? colors_.primaryInk : disabled ? colors_.muted : colors_.ink);
    DrawTextW(dc,label,-1,&r,DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS|
              (item.CtlType == ODT_BUTTON ? DT_CENTER : DT_LEFT));
    if (saved) RestoreDC(dc,saved);
}
void DialogSkin::endDrag(HWND h) {
    if (!dragging_) return;
    dragging_=false;
    if (GetCapture()==h) ReleaseCapture();
}

static void positionEmbedded(HWND h, const RECT& area, POINT origin, SIZE preferred) {
    const auto width=std::min(preferred.cx,area.right);
    const auto height=std::min(preferred.cy,area.bottom);
    const auto x=std::clamp(origin.x,0L,area.right-width);
    const auto y=std::clamp(origin.y,0L,area.bottom-height);
    RECT want{x,y,x+width,y+height}, actual{};
    if (GetWindowRect(h,&actual)) {
        MapWindowPoints(nullptr,GetAncestor(h,GA_PARENT),reinterpret_cast<POINT*>(&actual),2);
        if (EqualRect(&want,&actual)) return;
    }
    SetWindowPos(h,nullptr,x,y,width,height,SWP_NOACTIVATE|SWP_NOZORDER|SWP_DEFERERASE);
}

void DialogSkin::dragTo(HWND h, POINT pointer) {
    const bool child=(GetWindowLongPtrW(h,GWL_STYLE)&WS_CHILD)!=0;
    const auto host=child ? GetAncestor(h,GA_PARENT) : GetWindow(h,GW_OWNER);
    RECT area{}, window{};
    if (!GetClientRect(host,&area) || !GetWindowRect(h,&window)) return;
    ClientToScreen(h,&pointer);
    const POINT origin{pointer.x-dragOffset_.x,pointer.y-dragOffset_.y};
    auto local=origin;
    ScreenToClient(host,&local);
    const SIZE size{window.right-window.left,window.bottom-window.top};
    // The old pointer threshold left the dialog pinned against the edge until
    // the pointer crossed it. Switch as soon as the intended frame would clip,
    // and only dock again when it fits without changing the grab position.
    const bool dock=local.x>=area.left && local.y>=area.top &&
                    local.x+size.cx<=area.right && local.y+size.cy<=area.bottom;
    POINT next=local;
    if (!dock) {
        MONITORINFO info{sizeof(info)};
        if (!GetMonitorInfoW(MonitorFromPoint(pointer,MONITOR_DEFAULTTONEAREST),&info)) return;
        const auto& work=info.rcWork;
        next.x=std::clamp(origin.x,work.left,std::max(work.left,work.right-size.cx));
        next.y=std::clamp(origin.y,work.top,std::max(work.top,work.bottom-size.cy));
    }
    const bool transition=dock!=child;
    constexpr UINT moveFlags=SWP_NOACTIVATE|SWP_NOSIZE;
    if (transition) {
        const LONG_PTR style=GetWindowLongPtrW(h,GWL_STYLE);
        const auto ex=GetWindowLongPtrW(h,GWL_EXSTYLE);
        const auto focus=GetFocus();
        const auto active=GetActiveWindow();
        // Keep the same HWND and edit controls so text, selection and form state survive.
        if (dock) {
            SetWindowLongPtrW(h,GWL_STYLE,(style&~WS_POPUP)|WS_CHILD);
            SetLastError(ERROR_SUCCESS);
            if (!SetParent(h,host) && GetLastError()!=ERROR_SUCCESS) {
                SetWindowLongPtrW(h,GWL_STYLE,style);
                return;
            }
            SetWindowLongPtrW(h,GWL_EXSTYLE,ex&~WS_EX_TOOLWINDOW);
        } else {
            SetLastError(ERROR_SUCCESS);
            if (!SetParent(h,nullptr) && GetLastError()!=ERROR_SUCCESS) return;
            SetWindowLongPtrW(h,GWL_STYLE,(style&~WS_CHILD)|WS_POPUP);
            SetWindowLongPtrW(h,GWLP_HWNDPARENT,reinterpret_cast<LONG_PTR>(host));
            SetWindowLongPtrW(h,GWL_EXSTYLE,ex|WS_EX_TOOLWINDOW);
        }
        // Commit the new frame and its final position together, in the new
        // coordinate system, instead of repainting first at the old position.
        SetWindowPos(h,HWND_TOP,next.x,next.y,0,0,moveFlags|SWP_FRAMECHANGED);
        if (active==h || active==host) {
            SetActiveWindow(dock ? host : h);
            if (focus==h || IsChild(h,focus)) SetFocus(focus);
        }
        if (GetCapture()!=h) SetCapture(h);
        dragging_=GetCapture()==h;
    } else {
        auto current=POINT{window.left,window.top};
        if (dock) ScreenToClient(host,&current);
        if (next.x!=current.x || next.y!=current.y)
            SetWindowPos(h,nullptr,next.x,next.y,0,0,moveFlags|SWP_NOZORDER);
    }
}

LRESULT CALLBACK DialogSkin::proc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR data) {
    auto& self = *reinterpret_cast<DialogSkin*>(data);
    switch (m) {
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT ps{};
        const auto target=m==WM_PAINT ? BeginPaint(h,&ps) : reinterpret_cast<HDC>(w);
        RECT r{}; GetClientRect(h,&r);
        // Paint the background, title and field surrounds offscreen, then present together.
        const auto memory=m==WM_PAINT ? CreateCompatibleDC(target) : nullptr;
        const auto bitmap=memory ? CreateCompatibleBitmap(target,r.right,r.bottom) : nullptr;
        const auto previous=bitmap ? SelectObject(memory,bitmap) : nullptr;
        const auto dc=previous ? memory : target;
        self.paint(dc,r);
        struct FramePaint { HDC dc; HWND host; } frames{dc,h};
        EnumChildWindows(h,[](HWND c,LPARAM p)->BOOL {
            const auto& frame=*reinterpret_cast<const FramePaint*>(p);
            if (GetParent(c)!=frame.host || !(GetWindowLongPtrW(c,GWL_STYLE)&WS_VISIBLE)) return TRUE;
            const auto dc=frame.dc;
            wchar_t cls[16]{}; GetClassNameW(c,cls,16);
            if (lstrcmpiW(cls,L"Edit") && lstrcmpiW(cls,L"ListBox")) return TRUE;
            RECT fr{}; GetWindowRect(c,&fr);
            auto parent=GetParent(c); MapWindowPoints(nullptr,parent,(POINT*)&fr,2);
            auto* skin = reinterpret_cast<DialogSkin*>(GetPropW(parent,L"ETPaintSkin"));
            if (skin) {
                InflateRect(&fr,skin->px(2),skin->px(2));
                surface(dc,fr,skin->px(8),skin->colors_.card,skin->colors_.strongBorder);
            }
            return TRUE;
        },reinterpret_cast<LPARAM>(&frames));
        if (previous) {
            const auto dirty=ps.rcPaint;
            BitBlt(target,dirty.left,dirty.top,dirty.right-dirty.left,dirty.bottom-dirty.top,dc,dirty.left,dirty.top,SRCCOPY);
            SelectObject(memory,previous);
        }
        if (bitmap) DeleteObject(bitmap);
        if (memory) DeleteDC(memory);
        if (m == WM_PAINT) EndPaint(h,&ps);
        return 0;
    }
    case WM_SIZE:
        if (w!=SIZE_MINIMIZED && activeEmbeddedModal(h)) self.resizeContents(h);
        break;
    case WM_SETCURSOR:
        if (reinterpret_cast<HWND>(w)==h && activeEmbeddedModal(h)==h) {
            POINT p{}; GetCursorPos(&p); ScreenToClient(h,&p);
            if (EdgeResize::cursor(self.resize_.edges ? self.resize_.edges : EdgeResize::hit(h,p,self.px(7)))) return TRUE;
        }
        break;
    case WM_ERASEBKGND: return 1;
    case WM_COMMAND:
        if (LOWORD(w)==6550 && HIWORD(w)==BN_CLICKED) { PostMessageW(h,WM_CLOSE,0,0); return 0; }
        break;
    case WM_NCHITTEST:
        // return p.y >= 0 && p.y < self.px(42) ? HTCAPTION : HTCLIENT;
        // Use client mouse messages rather than the system move loop (HTCAPTION).
        return HTCLIENT;
    case WM_LBUTTONDOWN: {
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        if (IsWindowEnabled(h) && activeEmbeddedModal(h)==h && self.resize_.begin(h,p,self.px(7))) return 0;
        RECT title{}; GetClientRect(h,&title);
        title.bottom=std::min<LONG>(title.bottom,self.px(titleBottomDip));
        if (self.draggable_ && PtInRect(&title,p) && IsWindowEnabled(h) && activeEmbeddedModal(h)==h) {
            SetCapture(h);
            if (GetCapture()==h) { self.dragOffset_=p; self.dragging_=true; }
            return 0;
        }
        break;
    }
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
        if (self.resize_.edges) {
            if (m==WM_LBUTTONUP || (w&MK_LBUTTON)) {
                self.resize_.move(h,{GET_X_LPARAM(l),GET_Y_LPARAM(l)},
                                  {self.initialSize_.cx*3/4,self.initialSize_.cy*3/4});
                rememberDialogSize(h);
            }
            if (m==WM_LBUTTONUP || !(w&MK_LBUTTON)) self.resize_.end(h);
            return 0;
        }
        if (self.dragging_) {
            if (GetCapture()==h && activeEmbeddedModal(h)==h && (m==WM_LBUTTONUP || (w&MK_LBUTTON))) {
                self.dragTo(h,{GET_X_LPARAM(l),GET_Y_LPARAM(l)});
                if (m==WM_MOUSEMOVE) return 0;
            }
            self.endDrag(h);
            return 0;
        }
        break;
    case WM_CAPTURECHANGED: self.dragging_=false; self.resize_.edges=0; break;
    case WM_CANCELMODE: self.resize_.end(h); self.endDrag(h); break;
    case WM_ENABLE:
        if (!w) { self.resize_.end(h); self.endDrag(h); }
        break;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
        wchar_t cls[8]{};
        if (m==WM_CTLCOLORSTATIC) GetClassNameW(reinterpret_cast<HWND>(l),cls,8);
        const bool field = m != WM_CTLCOLORSTATIC || lstrcmpiW(cls,L"EDIT")==0;
        auto dc=(HDC)w;
        SetTextColor(dc,self.colors_.ink);
        SetBkColor(dc,field ? self.colors_.card : self.colors_.bg);
        return (LRESULT)(field ? self.card_ : self.bg_);
    }
    case WM_DRAWITEM: {
        auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(l);
        if (item && (item->CtlType == ODT_BUTTON || item->CtlType == ODT_LISTBOX)) {
            self.drawItem(*item); return TRUE;
        }
        break;
    }
    case WM_NCDESTROY:
        self.resize_.end(h);
        self.endDrag(h);
        RemovePropW(h,L"ETPaintSkin"); self.hwnd_=nullptr;
        RemoveWindowSubclass(h,proc,1); break;
    }
    return DefSubclassProc(h,m,w,l);
}
namespace {
constexpr wchar_t activeModalKey[] = L"ETActiveEmbeddedModal";
// Every frame lives for the lifetime of its (possibly nested) modal loop.
struct EmbeddedModal {
    HWND window;
    EmbeddedModal* previous;
    SIZE preferred;
};
HWND dialogHost(HWND owner) {
    auto root=owner ? GetAncestor(owner,GA_ROOT) : nullptr;
    // An undocked modal is now a top-level tool window owned by the panel.
    if (auto parent=GetWindow(root,GW_OWNER); parent && GetPropW(parent,activeModalKey)) return parent;
    return root;
}
EmbeddedModal* modalStack(HWND host) {
    return host ? reinterpret_cast<EmbeddedModal*>(GetPropW(host,activeModalKey)) : nullptr;
}
RECT dialogRect(HWND host,int width,int height) {
    RECT client{}; GetClientRect(host,&client);
    width=std::clamp(width,0,std::max(0,int(client.right)-12));
    height=std::clamp(height,0,std::max(0,int(client.bottom)-12));
    const auto x=(client.right-width)/2, y=(client.bottom-height)/2;
    return {x,y,x+width,y+height};
}
LRESULT CALLBACK modalHostProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    if (m==WM_NCDESTROY) {
        RemovePropW(h,activeModalKey);
        RemoveWindowSubclass(h,modalHostProc,id);
    }
    auto top=modalStack(h);
    if (top && IsWindow(top->window)) {
        if (m==WM_NCHITTEST) return HTCLIENT;
        const bool edgeInput=m==WM_LBUTTONDOWN && EdgeResize::hit(h,{GET_X_LPARAM(l),GET_Y_LPARAM(l)},MulDiv(7,dpiFor(h),96));
        if (((m>=WM_MOUSEFIRST && m<=WM_MOUSELAST) && !edgeInput && GetCapture()!=h) ||
            (m>=WM_KEYFIRST && m<=WM_KEYLAST) || m==WM_CONTEXTMENU) return 0;
    }
    if (top && m==WM_SIZE && w!=SIZE_MINIMIZED) {
        // Old resize path: center only the active overlay without resizing it.
        // auto dst=dialogRect(h,r.right-r.left,r.bottom-r.top);
        // SetWindowPos(modal,nullptr,dst.left,dst.top,0,0,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOSIZE);
        // Clamp the full stack without erasing each window's dragged position.
        RECT area{};
        GetClientRect(h,&area);
        for (auto frame=top; frame; frame=frame->previous) {
            if (!(GetWindowLongPtrW(frame->window,GWL_STYLE)&WS_CHILD)) continue;
            RECT r{};
            if (!GetWindowRect(frame->window,&r)) continue;
            POINT origin{r.left,r.top};
            MapWindowPoints(nullptr,h,&origin,1);
            positionEmbedded(frame->window,area,origin,frame->preferred);
        }
    }
    return DefSubclassProc(h,m,w,l);
}
}

static void rememberDialogSize(HWND h) {
    auto frame=modalStack(dialogHost(h));
    if (frame && frame->window==h) {
        RECT r{};
        if (GetClientRect(h,&r)) frame->preferred={r.right,r.bottom};
    }
}

int fitDialogDpi(HWND owner,int dpi,int widthDip,int heightDip) {
    RECT client{};
    if (!GetClientRect(dialogHost(owner),&client)) return dpi;
    return std::max(1,std::min({dpi,(int(client.right)-12)*96/widthDip,(int(client.bottom)-12)*96/heightDip}));
}

HWND createSkinnedPopup(HWND owner,HINSTANCE inst,const wchar_t* cls,const wchar_t* caption,
                        int width,int height,const RECT* /*anchor*/) {
#if 0  // 旧的屏幕坐标与顶层弹窗；应用弹层现在共用主面板的客户区。
    auto work=workAreaFor(owner); RECT p=work; if (owner) GetWindowRect(owner,&p);
    auto x=anchor ? anchor->left : p.left+(p.right-p.left-width)/2;
    auto y=anchor ? anchor->bottom+4 : p.top+(p.bottom-p.top-height)/2;
    if (anchor && y+height>work.bottom) y=anchor->top-height-4;
    x=std::clamp<LONG>(x,work.left,std::max<LONG>(work.left,work.right-width));
    y=std::clamp<LONG>(y,work.top,std::max<LONG>(work.top,work.bottom-height));
    return CreateWindowExW(WS_EX_TOOLWINDOW,cls,caption,WS_POPUP|WS_CLIPCHILDREN|WS_SYSMENU,
                           x,y,width,height,owner,nullptr,inst,nullptr);
#endif
    auto host=dialogHost(owner);
    if (!host) return nullptr;
    auto r=dialogRect(host,width,height);
    if (IsRectEmpty(&r)) return nullptr;
    return CreateWindowExW(WS_EX_CONTROLPARENT,cls,caption,WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS,
                           r.left,r.top,r.right-r.left,r.bottom-r.top,host,nullptr,inst,nullptr);
}

HWND activeEmbeddedModal(HWND owner) {
    auto top=modalStack(dialogHost(owner));
    return top && IsWindow(top->window) ? top->window : nullptr;
}

void runEmbeddedModal(HWND h,HWND initialFocus,const std::function<bool(const MSG&)>& onMessage) {
    auto host=dialogHost(h);
    if (!host) return;
    auto focus=GetFocus();
    RECT r{}; GetWindowRect(h,&r);
    EmbeddedModal frame{h,modalStack(host),{r.right-r.left,r.bottom-r.top}};
    if (!SetPropW(host,activeModalKey,&frame) || (!frame.previous && !SetWindowSubclass(host,modalHostProc,1,0))) {
        if (!frame.previous) RemovePropW(host,activeModalKey);
        DestroyWindow(h);
        return;
    }

    // Disabling the top-level host would also disable its own modal child.
    std::vector<HWND> disabled;
    for (auto child=GetWindow(host,GW_CHILD); child; child=GetWindow(child,GW_HWNDNEXT)) {
        if (child!=h && IsWindowEnabled(child)) { disabled.push_back(child); EnableWindow(child,FALSE); }
    }
    // A lower floating window would cover a newly opened embedded confirmation.
    HWND hidden=nullptr;
    if (frame.previous && GetWindow(frame.previous->window,GW_OWNER)==host) {
        const auto prev=frame.previous->window;
        if (IsWindowEnabled(prev)) { disabled.push_back(prev); EnableWindow(prev,FALSE); }
        if (GetWindowLongPtrW(prev,GWL_STYLE)&WS_VISIBLE) { hidden=prev; ShowWindow(prev,SW_HIDE); }
    }
    SetWindowPos(h,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);
    if (initialFocus) SetFocus(initialFocus);

    MSG msg{};
    while (IsWindow(h)) {
        if (!PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if (IsWindow(h)) MsgWaitForMultipleObjectsEx(0,nullptr,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            continue;
        }
        if (msg.message==WM_QUIT) { PostQuitMessage(int(msg.wParam)); break; }
        const bool inside=msg.hwnd==h || IsChild(h,msg.hwnd);
        // Let a child dropdown consume Escape before the containing dialog does.
        if (onMessage && onMessage(msg)) continue;
        if (inside && msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE) {
            SendMessageW(h,WM_CLOSE,0,0); continue;
        }
        if (!inside || !IsDialogMessageW(h,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    if (IsWindow(h)) DestroyWindow(h);
    if (!IsWindow(host)) return;
    if (frame.previous) SetPropW(host,activeModalKey,frame.previous);
    else { RemovePropW(host,activeModalKey); RemoveWindowSubclass(host,modalHostProc,1); }
    for (auto child:disabled) if (IsWindow(child)) EnableWindow(child,TRUE);
    if (IsWindow(hidden)) ShowWindow(hidden,SW_SHOWNOACTIVATE);
    if (IsWindow(focus) && dialogHost(focus)==host && IsWindowVisible(focus) && IsWindowEnabled(focus)) {
        if (hidden && (focus==hidden || IsChild(hidden,focus))) SetActiveWindow(hidden);
        SetFocus(focus);
    }
    else if (auto previous=activeEmbeddedModal(host)) SetFocus(previous);
}

struct Choice { int result = 0; bool remembered = false; };
static LRESULT CALLBACK choiceProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    if (m==WM_NCCREATE) SetWindowLongPtrW(h,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
    if (m==WM_COMMAND && HIWORD(w)==BN_CLICKED) {
        auto* st=reinterpret_cast<Choice*>(GetWindowLongPtrW(h,GWLP_USERDATA));
        switch (LOWORD(w)) {
        case 4:
            if (st) {
                st->remembered = !st->remembered;
                SetDlgItemTextW(h,4,st->remembered ? L"✓  记住此选择" : L"□  记住此选择");
                auto button=GetDlgItem(h,4);
                if (st->remembered) SetPropW(button,L"ETPrimary",reinterpret_cast<HANDLE>(1));
                else RemovePropW(button,L"ETPrimary");
                InvalidateRect(button,nullptr,FALSE);
            }
            return 0;
        case 1: case 2: case 3:
            if (st) st->result = LOWORD(w)==3 ? 0 : LOWORD(w);
            DestroyWindow(h); return 0;
        }
    }
    if (m==WM_CLOSE) { DestroyWindow(h); return 0; }
    return DefWindowProcW(h,m,w,l);
}
int showThemedChoice(HWND owner,int dpi,bool dark,const wchar_t* title,const wchar_t* description,
                     const wchar_t* primary,const wchar_t* secondary,bool* remember) {
    if (remember) *remember=false;
    auto inst=GetModuleHandleW(nullptr);
    static ATOM reg=[&] { WNDCLASSW c{}; c.lpfnWndProc=choiceProc; c.hInstance=inst;
        c.lpszClassName=L"EdgeTasksChoice"; c.hCursor=LoadCursorW(nullptr,IDC_ARROW); return RegisterClassW(&c); }();
    if (!reg) return 0;
    // 旧布局：368 宽，提示正文与副标题共用一行。
    constexpr int width=336;
    const int height=remember ? 204 : 168;
    DialogSkin skin(fitDialogDpi(owner,dpi,width,height),dark,title,L"");
    HWND h=createSkinnedPopup(owner,inst,L"EdgeTasksChoice",title,skin.px(width),skin.px(height));
    if (!h) return 0;
    Choice st; SetWindowLongPtrW(h,GWLP_USERDATA,(LONG_PTR)&st);
    skin.attach(h);
    auto text=skin.control(L"EDIT",description,WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY|WS_TABSTOP,
                           20,51,width-40,57,5);
    if (text) SendMessageW(text,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(skin.px(2),skin.px(2)));
    if (remember) skin.button(L"□  记住此选择",4,20,115,123,29);
    auto cancel=primary ? skin.button(L"取消",3,20,height-48,60,32) : nullptr;
    if (secondary) skin.button(secondary,2,86,height-48,104,32);
    auto accept=skin.button(primary ? primary : L"知道了",1,202,height-48,114,32,true);
    runEmbeddedModal(h,cancel ? cancel : accept);
    if (remember && st.result) *remember=st.remembered;
    return st.result;
}
}
