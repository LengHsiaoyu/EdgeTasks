#include "et_skin.hpp"
#include <algorithm>
#include <array>
#include <commctrl.h>
#include <windowsx.h>

namespace et {
namespace {
constexpr wchar_t pickerClass[]=L"EdgeTasksAccentPicker";
constexpr int entryId=7101, statusId=7102, previewId=7103, shadeListId=7104, dropdownId=7105, firstSwatch=7120;
constexpr int width=328, height=365;
constexpr COLORREF black=RGB(0,0,0), white=RGB(255,255,255);

struct Swatch { const wchar_t* name; COLORREF color; COLORREF ink; };
constexpr std::array swatches{
    Swatch{L"红色",RGB(190,39,58),white}, Swatch{L"橙色",RGB(230,117,34),black},
    Swatch{L"黄色",RGB(235,190,50),black}, Swatch{L"绿色",RGB(36,126,65),white},
    Swatch{L"青色",RGB(1,142,147),black}, Swatch{L"蓝色",RGB(33,100,187),white},
    Swatch{L"紫色",RGB(121,63,167),white},Swatch{L"灰色",RGB(106,109,118),white},
};
// 0.1.6 offered twelve shades along one fixed dark-to-light ramp per family.
int colorFamily(COLORREF color) {
    const int r=GetRValue(color),g=GetGValue(color),b=GetBValue(color);
    const int hi=std::max({r,g,b}),lo=std::min({r,g,b}),span=hi-lo;
    if (span<=18) return 7;
    const int h0=hi==r ? 60*(g-b)/span : hi==g ? 120+60*(b-r)/span : 240+60*(r-g)/span;
    const int hue=(h0+360)%360;
    if (hue<15 || hue>=339) return 0;
    if (hue<45) return 1;
    if (hue<72) return 2;
    if (hue<162) return 3;
    if (hue<202) return 4;
    if (hue<260) return 5;
    return 6;
}
const auto& colorFamilies() {
    static const auto all=[] {
        std::array<std::vector<COLORREF>,swatches.size()> groups;
        for (int r=0;r<=255;r+=17) for (int g=0;g<=255;g+=17) for (int b=0;b<=255;b+=17) {
            const auto c=RGB(r,g,b);
            groups[colorFamily(c)].push_back(c);
        }
        for (int i=0;i<=255;++i) groups.back().push_back(RGB(i,i,i));
        for (size_t i=0;i<swatches.size();++i) groups[i].push_back(swatches[i].color);
        const auto key=[](COLORREF c) {
            const int r=GetRValue(c),g=GetGValue(c),b=GetBValue(c);
            return (299*r+587*g+114*b)*0x1000000LL+c;
        };
        for (auto& group:groups) {
            std::sort(group.begin(),group.end(),[&](auto l,auto r){return key(l)<key(r);});
            group.erase(std::unique(group.begin(),group.end()),group.end());
        }
        return groups;
    }();
    return all;
}
std::optional<std::pair<unsigned,unsigned>> prefixRange(std::wstring_view text) {
    if ((text.size()!=5 && text.size()!=6) || text.front()!=L'#') return {};
    unsigned value=0;
    for (wchar_t c:text.substr(1)) {
        if (c>=L'0' && c<=L'9') value=value*16+unsigned(c-L'0');
        else if (c>=L'a' && c<=L'f') value=value*16+unsigned(c-L'a'+10);
        else if (c>=L'A' && c<=L'F') value=value*16+unsigned(c-L'A'+10);
        else return {};
    }
    const unsigned count=text.size()==5 ? 256 : 16;
    return std::pair{value*count,count};
}

void surface(HDC dc, const RECT& r, int corner, COLORREF bg, COLORREF line) {
    const auto brush=SelectObject(dc,GetStockObject(DC_BRUSH)), pen=SelectObject(dc,GetStockObject(DC_PEN));
    SetDCBrushColor(dc,bg); SetDCPenColor(dc,line);
    RoundRect(dc,r.left,r.top,r.right,r.bottom,corner,corner);
    SelectObject(dc,pen); SelectObject(dc,brush);
}
void label(HDC dc, RECT r, const wchar_t* text, COLORREF ink) {
    SetTextColor(dc,ink);
    DrawTextW(dc,text,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
}
std::wstring wideKey(COLORREF color) {
    const auto key=customAccentKey(color);
    return {key.begin(),key.end()};
}

struct Picker {
    HWND h;
    DialogSkin& skin;
    const bool dark;
    std::optional<COLORREF> current, result;
    UiColors tones{};
    int family=0;
    bool dropped=false;

    std::vector<COLORREF> matches;
    int listedFamily=-1;
    std::optional<std::pair<unsigned,unsigned>> listedRange;
    HWND shades() const { return GetDlgItem(h,shadeListId); }
    void populate(std::optional<std::pair<unsigned,unsigned>> range={}) {
        if (listedFamily==family && listedRange==range && !matches.empty()) {
            const auto it=std::find(matches.begin(),matches.end(),current.value_or(swatches[family].color));
            if (it!=matches.end()) SendMessageW(shades(),LB_SETCURSEL,it-matches.begin(),0);
            return;
        }
        listedFamily=family; listedRange=range;
        matches.clear();
        if (range) {
            for (auto i=range->first;i<range->first+range->second;++i)
                matches.push_back(RGB((i>>16)&255,(i>>8)&255,i&255));
        } else matches=colorFamilies()[family];
        const auto list=shades();
        const bool visible=(GetWindowLongPtrW(list,GWL_STYLE)&WS_VISIBLE)!=0;
        if (visible) SendMessageW(list,WM_SETREDRAW,FALSE,0);
        SendMessageW(list,LB_RESETCONTENT,0,0);
        SendMessageW(list,LB_INITSTORAGE,matches.size(),matches.size()*8*sizeof(wchar_t));
        int selected=0;
        size_t i=0;
        for (;i<matches.size();++i) {
            const auto text=wideKey(matches[i]);
            if (SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(text.c_str()))<0) break;
            if (matches[i]==current.value_or(swatches[family].color)) selected=int(i);
        }
        matches.resize(i);
        if (!matches.empty()) SendMessageW(list,LB_SETCURSEL,std::min(selected,int(i)-1),0);
        if (visible) { SendMessageW(list,WM_SETREDRAW,TRUE,0); InvalidateRect(list,nullptr,FALSE); }
    }
    void showShades(bool open,bool focus=false) {
        if (open && !dropped) {
            wchar_t text[16]{};
            GetDlgItemTextW(h,entryId,text,16);
            populate(prefixRange(text));
        }
        // Restore focus before hiding a focused list to avoid losing the keyboard target.
        if (!open && GetFocus()==shades()) SetFocus(GetDlgItem(h,entryId));
        dropped=open;
        ShowWindow(GetDlgItem(h,statusId),open ? SW_HIDE : SW_SHOWNA);
        ShowWindow(GetDlgItem(h,previewId),open ? SW_HIDE : SW_SHOWNA);
        ShowWindow(shades(),open ? SW_SHOWNA : SW_HIDE);
        if (open && focus) SetFocus(shades());
        InvalidateRect(h,nullptr,FALSE);
    }
    void chooseFamily(int index) {
        family=index;
        dropped=true;
        populate();
        showShades(true,true);
        for (int i=0;i<int(swatches.size());++i) InvalidateRect(GetDlgItem(h,firstSwatch+i),nullptr,FALSE);
    }
    void chooseShade(LRESULT i) {
        if (!dropped || i<0 || size_t(i)>=matches.size()) return;
        const auto chosen=matches[size_t(i)];
        showShades(false);
        setEntry(chosen);
    }

    void setEntry(COLORREF color) { SetDlgItemTextW(h,entryId,wideKey(color).c_str()); }
    void update() {
        const auto edit=GetDlgItem(h,entryId);
        wchar_t input[64]{};
        const int length=GetWindowTextLengthW(edit);
        current=length>=int(std::size(input)) ? std::nullopt : parseAccentColor(
            std::wstring_view(input,GetWindowTextW(edit,input,int(std::size(input)))));
        if (current) {
            tones=customUiColors(dark,*current);
            const auto code=wideKey(*current)+L"   ·   RGB("+std::to_wstring(GetRValue(*current))+L", "+
                            std::to_wstring(GetGValue(*current))+L", "+std::to_wstring(GetBValue(*current))+L")";
            SetDlgItemTextW(h,statusId,code.c_str());
        } else SetDlgItemTextW(h,statusId,L"请输入有效的 HEX 或 0–255 的 RGB 值。");
        if (dropped) populate(prefixRange(input));
        EnableWindow(GetDlgItem(h,IDOK),current.has_value());
        InvalidateRect(GetDlgItem(h,previewId),nullptr,FALSE);
        for (size_t i=0;i<swatches.size();++i) InvalidateRect(GetDlgItem(h,firstSwatch+int(i)),nullptr,FALSE);
    }
    void apply() {
        if (!current) return;
        result=current;
        DestroyWindow(h);
    }
    bool draw(const DRAWITEMSTRUCT& item) const {
        const auto index=static_cast<int>(item.CtlID)-firstSwatch;
        const bool swatch=item.CtlType==ODT_BUTTON && index>=0 && index<int(swatches.size());
        const bool preview=item.CtlType==ODT_STATIC && item.CtlID==previewId;
        const bool shade=item.CtlType==ODT_LISTBOX && item.CtlID==shadeListId;
        if (!swatch && !preview && !shade) return false;
#if defined(__MINGW32__)
        const auto dc=item.hDC;
#else
        const auto dc=item.hdc;
#endif
        const auto r=item.rcItem;
        const auto& neutral=uiColors(dark);
        const auto saved=SaveDC(dc);
        SetDCBrushColor(dc,neutral.bg);
        FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        if (auto font=SendMessageW(item.hwndItem,WM_GETFONT,0,0)) SelectObject(dc,reinterpret_cast<HFONT>(font));
        SetBkMode(dc,TRANSPARENT);
        const auto px=[&](int value) { return skin.px(value); };
        if (shade) {
            SetDCBrushColor(dc,item.itemState&ODS_SELECTED ? neutral.selected : neutral.card);
            FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            if (item.itemID<matches.size()) {
                const auto color=matches[item.itemID];
                const auto code=wideKey(color);
                surface(dc,{r.left+px(10),r.top+px(3),r.right-px(96),r.bottom-px(3)},px(4),color,neutral.strongBorder);
                label(dc,{r.right-px(94),r.top,r.right-px(4),r.bottom},code.c_str(),neutral.ink);
                if (item.itemState&ODS_FOCUS) { auto focus=r; InflateRect(&focus,-2,-1); DrawFocusRect(dc,&focus); }
            }
        } else if (swatch) {
            const auto& s=swatches[size_t(index)];
            surface(dc,r,px(10),s.color,neutral.strongBorder);
            auto inner=r;
            if (index==family) {
                InflateRect(&inner,-px(2),-px(2));
                surface(dc,inner,px(8),s.color,s.ink);
            }
            if (item.itemState & (ODS_FOCUS | ODS_SELECTED)) {
                inner=r; InflateRect(&inner,-px(4),-px(4));
                DrawFocusRect(dc,&inner);
            }
            label(dc,r,s.name,s.ink);
        } else if (current) {
            const RECT raw{r.left,r.top,r.left+px(35),r.bottom};
            const RECT button{r.left+px(46),r.top,r.left+px(161),r.bottom};
            const RECT selection{r.left+px(172),r.top,r.right,r.bottom};
            surface(dc,raw,px(9),*current,neutral.strongBorder);
            surface(dc,button,px(13),tones.primary,tones.primary);
            label(dc,button,L"主按钮",white);
            surface(dc,selection,px(13),tones.selected,tones.selected);
            label(dc,selection,L"选中标签",tones.accentText);
        } else {
            surface(dc,r,px(10),neutral.card,neutral.border);
            label(dc,r,L"输入有效颜色后可预览",neutral.muted);
        }
        if (saved) RestoreDC(dc,saved);
        return true;
    }
};

LRESULT CALLBACK pickerDrawProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data) {
    const auto& state=*reinterpret_cast<Picker*>(data);
    if (m==WM_DRAWITEM && l && state.draw(*reinterpret_cast<const DRAWITEMSTRUCT*>(l))) return TRUE;
    if (m==WM_NCDESTROY) RemoveWindowSubclass(h,pickerDrawProc,id);
    return DefSubclassProc(h,m,w,l);
}

LRESULT CALLBACK pickerProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    const auto state=reinterpret_cast<Picker*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (m==WM_CLOSE) { DestroyWindow(h); return 0; }
    if (state && m==WM_COMMAND) {
        const int cmd=LOWORD(w);
        if (cmd==entryId && HIWORD(w)==EN_CHANGE) { state->update(); return 0; }
        // The list handles a verified mouse release or Enter, not a separate double-click notification.
        if (HIWORD(w)==BN_CLICKED) {
            if (cmd==IDOK) { state->apply(); return 0; }
            if (cmd==IDCANCEL) { DestroyWindow(h); return 0; }
            if (cmd==dropdownId) { state->showShades(!state->dropped,true); return 0; }
            const auto index=cmd-firstSwatch;
            if (index>=0 && index<int(swatches.size())) { state->chooseFamily(index); return 0; }
        }
    }
    return DefWindowProcW(h,m,w,l);
}
LRESULT CALLBACK shadeMouse(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data) {
    auto& p=*reinterpret_cast<Picker*>(data);
    if (GetDlgCtrlID(h)==entryId && m==WM_LBUTTONDOWN) p.showShades(true);
    if (GetDlgCtrlID(h)==shadeListId && m==WM_LBUTTONUP) {
        const POINT point{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        RECT area{}, row{};
        const auto hit=SendMessageW(h,LB_ITEMFROMPOINT,0,l);
        const bool inside=GetClientRect(h,&area) && PtInRect(&area,point) && !HIWORD(hit) &&
                          SendMessageW(h,LB_GETITEMRECT,LOWORD(hit),reinterpret_cast<LPARAM>(&row))!=LB_ERR && PtInRect(&row,point);
        const auto result=DefSubclassProc(h,m,w,l);
        if (inside) p.chooseShade(LOWORD(hit));
        return result;
    }
    if (m==WM_NCDESTROY) RemoveWindowSubclass(h,shadeMouse,id);
    return DefSubclassProc(h,m,w,l);
}
} // namespace

std::optional<COLORREF> showAccentPicker(HWND owner,int dpi,bool dark) {
    const auto inst=GetModuleHandleW(nullptr);
    static const auto registered=[inst] {
        WNDCLASSW wc{}; wc.hInstance=inst; wc.lpszClassName=pickerClass;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.lpfnWndProc=pickerProc;
        return RegisterClassW(&wc);
    }();
    if (!registered) return {};
    DialogSkin skin(fitDialogDpi(owner,dpi,width,height),dark,L"自定义强调色 · 调色板",L"先选色系，再点颜色值挑选色阶。");
    const auto h=createSkinnedPopup(owner,inst,pickerClass,L"自定义强调色 · 调色板",skin.px(width),skin.px(height));
    if (!h) return {};
    skin.attach(h);
    Picker picker{h,skin,dark,{}, {}, {}};
    SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&picker));
    // Take only the picker-owned paint items; standard buttons and the rest of the skin still use DialogSkin.
    if (!SetWindowSubclass(h,pickerDrawProc,2,reinterpret_cast<DWORD_PTR>(&picker))) {
        DestroyWindow(h);
        return {};
    }
    for (int i=0;i<int(swatches.size());++i)
        skin.button(swatches[size_t(i)].name,firstSwatch+i,20+74*(i%4),71+36*(i/4),67,30);
    skin.label(L"颜色值 · 输入 #RRGG 浏览精细色阶",20,146,288,21);
    const auto entry=skin.edit(entryId,22,170,246,25);
    skin.button(L"▾",dropdownId,274,168,34,29);
    skin.label(L"",20,212,288,20,statusId);
    skin.control(L"STATIC",L"强调色预览",SS_OWNERDRAW,20,246,288,35,previewId);
    auto shades=skin.control(L"LISTBOX",L"",LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOTIFY|
                      LBS_NOINTEGRALHEIGHT|WS_VSCROLL|WS_TABSTOP,22,203,284,106,shadeListId);
    if (shades) {
        SendMessageW(shades,LB_SETITEMHEIGHT,0,skin.px(24));
        ShowWindow(shades,SW_HIDE);
    }
    skin.button(L"取消",IDCANCEL,139,317,74,33);
    const auto apply=skin.button(L"应用",IDOK,221,317,87,33,true);
    if (!entry || !apply || !shades ||
        !SetWindowSubclass(entry,shadeMouse,3,reinterpret_cast<DWORD_PTR>(&picker)) ||
        !SetWindowSubclass(shades,shadeMouse,3,reinterpret_cast<DWORD_PTR>(&picker))) { DestroyWindow(h); return {}; }
    const auto initial=uiCustomAccent().value_or(uiColors(false,uiAccentPalette()).primary);
    picker.family=colorFamily(initial);
    picker.setEntry(initial);
    SendMessageW(entry,EM_SETSEL,0,-1);
    runEmbeddedModal(h,entry,[&](const MSG& msg) {
        if (msg.hwnd!=h && !IsChild(h,msg.hwnd)) return false;
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_ESCAPE && picker.dropped) {
            picker.showShades(false); return true;
        }
        if (msg.message!=WM_KEYDOWN) return false;
        if (msg.hwnd==entry && msg.wParam==VK_DOWN) { picker.showShades(true,true); return true; }
        if (msg.wParam!=VK_RETURN) return false;
        if (msg.hwnd==shades) { picker.chooseShade(SendMessageW(shades,LB_GETCURSEL,0,0)); return true; }
        if (msg.hwnd==entry) { picker.showShades(false); picker.apply(); return true; }
        // BS_OWNERDRAW controls are not default dialog buttons; make Enter work on any focused button.
        if (GetParent(msg.hwnd)==h) {
            const int id=GetDlgCtrlID(msg.hwnd);
            if (id==IDOK || id==IDCANCEL || id==6550 || id==dropdownId || (id>=firstSwatch && id<firstSwatch+int(swatches.size()))) {
                SendMessageW(h,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),reinterpret_cast<LPARAM>(msg.hwnd));
                return true;
            }
        }
        return false;
    });
    return picker.result;
}
#if 0 // 0.1.5 的逐部件配色，保留供对照；新版仅提供基础强调色。
namespace {
constexpr wchar_t roleClass[]=L"EdgeTasksColorRoles";
constexpr int roleListId=7201, roleHexId=7202, roleStatusId=7203, resetRoleId=7204, resetAllId=7205;
constexpr int roleLabelId=7206;

struct RoleEditor {
    HWND h;
    DialogSkin& skin;
    UiColors chrome, base;
    UiColorOverrides draft;
    std::optional<UiColorOverrides> result;
    int row=0;
    bool changing=false, valid=true;

    HWND list() const { return GetDlgItem(h,roleListId); }
    HWND edit() const { return GetDlgItem(h,roleHexId); }
    COLORREF color(size_t i) const { return draft[i].value_or(base.*uiColorRoles[i].member); }
    void update() const {
        const auto colors=resolveUiColors(base,draft);
        const wchar_t* status=!valid ? L"请输入六位 HEX（例如 #1A638A）。" :
            hasLowUiColorContrast(base,colors) ? L"部分颜色对比度较低，可能影响阅读。" :
            draft[row] ? L"自定义 · 应用后生效" : L"沿用当前基础配色";
        SetDlgItemTextW(h,roleStatusId,status);
        EnableWindow(GetDlgItem(h,IDOK),valid);
        EnableWindow(GetDlgItem(h,resetRoleId),!valid || draft[row].has_value());
        EnableWindow(GetDlgItem(h,resetAllId),!valid || std::any_of(draft.begin(),draft.end(),[](auto c) { return c.has_value(); }));
        InvalidateRect(list(),nullptr,FALSE);
    }
    void select(int index) {
        if (index<0 || size_t(index)>=draft.size()) return;
        row=index;
        const auto text=wideKey(color(row));
        SetDlgItemTextW(h,roleLabelId,(std::wstring(uiColorRoles[row].label)+L" · HEX").c_str());
        changing=true;
        SetWindowTextW(edit(),text.c_str());
        SendMessageW(edit(),EM_SETSEL,0,-1);
        changing=false;
        valid=true;
        update();
    }
    void readEntry() {
        if (changing) return;
        wchar_t text[64]{};
        auto widget=edit();
        const auto value=GetWindowTextLengthW(widget)<int(std::size(text)) ?
            parseUiRoleHex(std::wstring_view(text,GetWindowTextW(widget,text,int(std::size(text))))) : std::nullopt;
        valid=value.has_value();
        if (value && *value!=color(row)) draft[row]=value;
        update();
    }
    bool draw(const DRAWITEMSTRUCT& item) const {
        if (item.CtlType!=ODT_LISTBOX || item.CtlID!=roleListId) return false;
#if defined(__MINGW32__)
        auto dc=item.hDC;
#else
        auto dc=item.hdc;
#endif
        const auto r=item.rcItem;
        const auto saved=SaveDC(dc);
        const auto px=[&](int p) { return skin.px(p); };
        const bool selected=(item.itemState & ODS_SELECTED)!=0;
        SetDCBrushColor(dc,selected ? chrome.selected : chrome.card);
        FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        if (item.itemID<draft.size()) {
            const auto i=item.itemID;
            const auto code=wideKey(color(i));
            auto swatch=RECT{r.left+px(9),r.top+px(5),r.left+px(32),r.bottom-px(5)};
            surface(dc,swatch,px(5),color(i),chrome.strongBorder);
            if (auto font=SendMessageW(item.hwndItem,WM_GETFONT,0,0)) SelectObject(dc,reinterpret_cast<HFONT>(font));
            SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,chrome.ink);
            auto name=RECT{r.left+px(40),r.top,r.right-px(85),r.bottom};
            DrawTextW(dc,uiColorRoles[i].label,-1,&name,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
            auto hex=RECT{r.right-px(82),r.top,r.right-px(9),r.bottom};
            SetTextColor(dc,draft[i] ? chrome.accentText : chrome.muted);
            DrawTextW(dc,code.c_str(),-1,&hex,DT_RIGHT|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
            if (item.itemState & ODS_FOCUS) {
                auto focus=r; InflateRect(&focus,-px(2),-1); DrawFocusRect(dc,&focus);
            }
        }
        if (saved) RestoreDC(dc,saved);
        return true;
    }
    void apply() {
        if (!valid) return;
        result=draft;
        DestroyWindow(h);
    }
};

LRESULT CALLBACK roleDrawProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data) {
    auto& editor=*reinterpret_cast<RoleEditor*>(data);
    if (m==WM_DRAWITEM && l && editor.draw(*reinterpret_cast<const DRAWITEMSTRUCT*>(l))) return TRUE;
    if (m==WM_NCDESTROY) RemoveWindowSubclass(h,roleDrawProc,id);
    return DefSubclassProc(h,m,w,l);
}

LRESULT CALLBACK roleProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    if (m==WM_CLOSE) { DestroyWindow(h); return 0; }
    const auto editor=reinterpret_cast<RoleEditor*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (editor && m==WM_COMMAND) {
        const int cmd=LOWORD(w);
        if (cmd==roleHexId && HIWORD(w)==EN_CHANGE) { editor->readEntry(); return 0; }
        if (cmd==roleListId && HIWORD(w)==LBN_SELCHANGE) {
            const auto list=editor->list();
            if (editor->valid) editor->select(int(SendMessageW(list,LB_GETCURSEL,0,0)));
            else {
                SendMessageW(list,LB_SETCURSEL,editor->row,0);
                SetFocus(editor->edit());
            }
            return 0;
        }
        if (HIWORD(w)==BN_CLICKED) switch (cmd) {
        case IDOK: editor->apply(); return 0;
        case IDCANCEL: DestroyWindow(h); return 0;
        case resetRoleId: editor->draft[editor->row].reset(); editor->select(editor->row); return 0;
        case resetAllId: editor->draft={}; editor->select(editor->row); return 0;
        }
    }
    return DefWindowProcW(h,m,w,l);
}
} // namespace

std::optional<UiColorOverrides> showColorRoleEditor(HWND owner,int dpi,bool dark) {
    const auto inst=GetModuleHandleW(nullptr);
    static const auto registered=[inst] {
        WNDCLASSW wc{}; wc.hInstance=inst; wc.lpszClassName=roleClass;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.lpfnWndProc=roleProc;
        return RegisterClassW(&wc);
    }();
    if (!registered) return {};
    constexpr int w=328, hDip=391;
    const auto title=dark ? L"自定义配色 · 深色" : L"自定义配色 · 浅色";
    // Keep the recovery/reset controls legible even after a low-contrast palette was applied.
    DialogSkin skin(fitDialogDpi(owner,dpi,w,hDip),dark,title,L"选择一行，在下方编辑或复制色码。",true);
    const auto h=createSkinnedPopup(owner,inst,roleClass,title,skin.px(w),skin.px(hDip));
    if (!h) return {};
    skin.attach(h);
    RoleEditor editor{h,skin,uiColors(dark,AccentPalette::Green),uiBaseColors(dark),uiColorOverrides(dark),{}};
    SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&editor));
    if (!SetWindowSubclass(h,roleDrawProc,2,reinterpret_cast<DWORD_PTR>(&editor))) {
        DestroyWindow(h); return {};
    }
    const auto list=skin.control(L"LISTBOX",L"",LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|
                                 WS_TABSTOP|WS_VSCROLL,20,71,288,202,roleListId);
    skin.label(L"",20,280,288,20,roleLabelId);
    const auto edit=skin.edit(roleHexId,22,302,171,23);
    skin.button(L"恢复本项",resetRoleId,204,298,104,30);
    skin.label(L"",20,330,288,21,roleStatusId);
    skin.button(L"恢复全部",resetAllId,20,353,91,28);
    skin.button(L"取消",IDCANCEL,146,353,74,28);
    const auto apply=skin.button(L"应用",IDOK,228,353,80,28,true);
    if (!list || !edit || !apply) { DestroyWindow(h); return {}; }
    SendMessageW(list,LB_SETITEMHEIGHT,0,skin.px(25));
    for (const auto& role:uiColorRoles) {
        if (SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(role.label))<0) {
            DestroyWindow(h); return {};
        }
    }
    SendMessageW(list,LB_SETCURSEL,0,0);
    editor.select(0);
    runEmbeddedModal(h,list,[&](const MSG& msg) {
        if (msg.message!=WM_KEYDOWN || msg.wParam!=VK_RETURN || GetParent(msg.hwnd)!=h) return false;
        if (msg.hwnd==list) { SetFocus(edit); SendMessageW(edit,EM_SETSEL,0,-1); }
        else if (msg.hwnd==edit) editor.apply();
        else {
            const auto id=GetDlgCtrlID(msg.hwnd);
            if (id!=IDOK && id!=IDCANCEL && id!=resetRoleId && id!=resetAllId && id!=6550) return false;
            SendMessageW(h,WM_COMMAND,MAKEWPARAM(id,BN_CLICKED),reinterpret_cast<LPARAM>(msg.hwnd));
        }
        return true;
    });
    return editor.result;
}
#endif
} // namespace et
