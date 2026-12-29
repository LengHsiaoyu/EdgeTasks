#include "ui/et_skin.hpp"
#include "ui/et_app.hpp"
#include "test_util.hpp"
#include <set>
#include <cmath>
#include <filesystem>

using namespace et;

static double luminance(COLORREF color) {
    const auto linear=[](int byte) {
        const double s=byte/255.0;
        return s<=.04045 ? s/12.92 : std::pow((s+.055)/1.055,2.4);
    };
    return .2126*linear(GetRValue(color))+.7152*linear(GetGValue(color))+.0722*linear(GetBValue(color));
}
static double contrast(COLORREF a,COLORREF b) {
    const auto x=luminance(a)+.05, y=luminance(b)+.05;
    return x>y ? x/y : y/x;
}
static void test_custom_color_entry() {
    CHECK_EQ(parseAccentColor(L" \t#cD10e2 \u3000"),std::optional<COLORREF>(RGB(205,16,226)));
    CHECK_EQ(parseAccentColor(L"#Ab0"),std::optional<COLORREF>(RGB(170,187,0)));
    CHECK_EQ(parseAccentColor(L"Cd10E2"),std::optional<COLORREF>(RGB(205,16,226)));
    CHECK_EQ(parseAccentColor(L"RGB(0, 17, 255)"),std::optional<COLORREF>(RGB(0,17,255)));
    CHECK_EQ(parseAccentColor(L"7，23，0"),std::optional<COLORREF>(RGB(7,23,0)));
    for (auto bad:{L"",L"#gggggg",L"#abcd",L"#01020304",L"rgb(256,0,0)",L"-1,0,0",L"rgb(10,0,0",L"0,0,0,0"})
        CHECK(!parseAccentColor(bad));
}
static void test_custom_accent_key() {
    CHECK_EQ(customAccentKey(RGB(205,16,226)),"#CD10E2");
    setUiAccentPreference("#0102aF");
    CHECK_EQ(uiCustomAccent(),std::optional<COLORREF>(RGB(1,2,175)));
    CHECK_EQ(uiColors(false).primary,customUiColors(false,RGB(1,2,175)).primary);
    setUiAccentPreference("blue");
    CHECK(!uiCustomAccent());
    CHECK_EQ(uiAccentPalette(),AccentPalette::Blue);
    setUiAccentPreference("#10a");
    CHECK(!uiCustomAccent());
    CHECK_EQ(uiAccentPalette(),AccentPalette::Green);
}
static void test_role_overrides_are_exact_and_mode_specific() {
    setUiAccentPreference("blue");
    const auto light=uiColors(false);
    const auto dark=uiColors(true);
    const auto textColors=parseUiColorOverrides("primaryInk=#000000;stripInk=#112233;stripMuted=#445566");
    CHECK_EQ(uiColorOverridesKey(textColors),"primaryInk=#000000;stripInk=#112233;stripMuted=#445566");
    CHECK(hasLowUiColorContrast(light,resolveUiColors(light,textColors)));
    setUiColorOverrides(false,parseUiColorOverrides("bg=#0102aF;ink=#ABCDEF;unknown=#998877"));
    CHECK_EQ(uiColors(false).bg,RGB(1,2,175));
    CHECK_EQ(uiColors(false).ink,RGB(171,205,239));
    CHECK_EQ(uiColors(false).primary,light.primary);
    CHECK_EQ(uiColors(true).bg,dark.bg);
    setUiAccentPreference("#010203");
    CHECK_EQ(uiColors(false).bg,RGB(1,2,175));
    CHECK_EQ(uiColors(false).primary,customUiColors(false,RGB(1,2,3)).primary);
    setUiColorOverrides(true,parseUiColorOverrides("bg=#202122"));
    CHECK_EQ(uiColors(true).bg,RGB(32,33,34));
    CHECK_EQ(uiColors(false).bg,RGB(1,2,175));
    setUiColorOverrides(false,{});
    CHECK_EQ(uiColors(false).bg,light.bg);
    CHECK_EQ(uiColors(true).bg,RGB(32,33,34));
    setUiColorOverrides(true,{});
    setUiAccentPalette(AccentPalette::Green);
}

static void test_custom_tones_preserve_neutrals_and_contrast() {
    for (bool dark:{false,true}) {
        const auto base=uiColors(dark,AccentPalette::Green);
        const auto white=RGB(255,255,255);
        for (int r=0;r<=255;r+=17) for (int g=0;g<=255;g+=17) for (int b=0;b<=255;b+=17) {
            const auto colors=customUiColors(dark,RGB(r,g,b));
            CHECK(colors.bg==base.bg && colors.card==base.card && colors.stripBg==base.stripBg && colors.warning==base.warning);
            CHECK(colors.ink==base.ink && colors.muted==base.muted && colors.strongBorder==base.strongBorder &&
                  colors.border==base.border && colors.soft==base.soft && colors.hover==base.hover);
            CHECK(contrast(colors.primary,white)>=4.5 && contrast(colors.primaryHover,white)>=4.5 && contrast(colors.stripBadge,white)>=4.5);
            CHECK(contrast(colors.primary,colors.card)>=3 && contrast(colors.primaryHover,colors.card)>=3);
            CHECK(contrast(colors.accentText,colors.card)>=4.5 && contrast(colors.accentText,colors.bg)>=4.5 &&
                  contrast(colors.accentText,colors.selected)>=4.5 && contrast(colors.ink,colors.selected)>=4.5);
            CHECK(colors.primary!=colors.primaryHover);
        }
    }
}

namespace {
constexpr int entry=7101, preview=7103, firstSwatch=7120;
constexpr COLORREF previous=RGB(1,2,3);
struct Driver { HWND owner{}; int run{}, ticks{}; bool called=false; int phase=0; } drive;

// Ask the real owner-draw control to paint into an offscreen surface. Interior pixels avoid rounding/glyphs.
COLORREF sampleDrawItem(HWND h,UINT id,UINT type,UINT row,int x,int y) {
    const auto widget=GetDlgItem(h,id);
    auto dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    auto& header=info.bmiHeader;
    header.biSize=sizeof(header); header.biWidth=300; header.biHeight=-36;
    header.biPlanes=1; header.biBitCount=32; header.biCompression=BI_RGB;
    void* bits=nullptr;
    auto bitmap=dc ? CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0) : nullptr;
    if (!widget || !bitmap) {
        CHECK(false);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
        return CLR_INVALID;
    }
    auto old=SelectObject(dc,bitmap);
    DRAWITEMSTRUCT item{};
    item.CtlType=type; item.CtlID=id; item.itemID=row; item.hwndItem=widget; item.rcItem={0,0,288,36};
#if defined(__MINGW32__)
    item.hDC=dc;
#else
    item.hdc=dc;
#endif
    SendMessageW(h,WM_DRAWITEM,id,reinterpret_cast<LPARAM>(&item));
    const auto pixel=GetPixel(dc,x,y);
    SelectObject(dc,old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return pixel;
}
COLORREF sampleRawPreview(HWND h) { return sampleDrawItem(h,preview,ODT_STATIC,0,8,8); }

void CALLBACK drivePicker(HWND,UINT,UINT_PTR timer,DWORD) {
    if (++drive.ticks>100) { KillTimer(nullptr,timer); PostQuitMessage(1); return; }
    auto h=FindWindowExW(drive.owner,nullptr,L"EdgeTasksAccentPicker",nullptr);
    if (!h) return;
    if (drive.phase==1) {
        drive.phase=2;
        CHECK((GetWindowLongPtrW(GetDlgItem(h,7104),GWL_STYLE)&WS_VISIBLE)==0);
        PostMessageW(GetDlgItem(h,entry),WM_KEYDOWN,VK_ESCAPE,0);
        return;
    }
    if (drive.called) return;
    drive.called=true;
    CHECK(activeEmbeddedModal(drive.owner)==h && IsWindowEnabled(h));
    CHECK(GetAncestor(h,GA_PARENT)==drive.owner);
    CHECK(!IsWindowVisible(h) && GetFocus()==nullptr);
    for (int i=0;i<8;++i) CHECK(GetDlgItem(h,firstSwatch+i));
    CHECK(!GetDlgItem(h,firstSwatch+8));
    CHECK_EQ(sampleRawPreview(h),previous);
    auto edit=GetDlgItem(h,entry);
    CHECK(edit!=nullptr);
    const auto shades=GetDlgItem(h,7104);
    CHECK(shades!=nullptr);
    SendMessageW(edit,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(8,8));
    CHECK((GetWindowLongPtrW(shades,GWL_STYLE)&WS_VISIBLE)!=0);
    CHECK(SendMessageW(shades,LB_GETCOUNT,0,0)>100);
    if (drive.run==0) {
        std::set<COLORREF> seen;
        for (int f=0;f<8;++f) {
            SendMessageW(h,WM_COMMAND,MAKEWPARAM(firstSwatch+f,BN_CLICKED),0);
            const auto count=SendMessageW(shades,LB_GETCOUNT,0,0);
            CHECK(count>100);
            for (LRESULT i=0;i<count;++i) {
                wchar_t hex[16]{};
                SendMessageW(shades,LB_GETTEXT,i,reinterpret_cast<LPARAM>(hex));
                if (const auto color=parseAccentColor(hex)) seen.insert(*color);
            }
        }
        CHECK_EQ(seen.size(),4344u);
        CHECK(seen.contains(RGB(0,0,0)) && seen.contains(RGB(255,255,255)));
    }
    SendMessageW(h,WM_COMMAND,MAKEWPARAM(firstSwatch,BN_CLICKED),0);
    wchar_t code[16]{};
    SendMessageW(shades,LB_GETTEXT,0,reinterpret_cast<LPARAM>(code));
    const auto expected=parseAccentColor(code);
    CHECK(expected && sampleDrawItem(h,7104,ODT_LISTBOX,0,20,12)==*expected);
    SendMessageW(shades,WM_LBUTTONUP,0,MAKELPARAM(15,-10));
    CHECK((GetWindowLongPtrW(shades,GWL_STYLE)&WS_VISIBLE)!=0);
    SetWindowTextW(edit,L"#12AB");
    CHECK_EQ(SendMessageW(shades,LB_GETCOUNT,0,0),256);
    wchar_t last[16]{};
    SendMessageW(shades,LB_GETTEXT,255,reinterpret_cast<LPARAM>(last));
    CHECK_EQ(std::wstring_view(last),L"#12ABFF");
    SetWindowTextW(edit,L"#12ABF0");
    SendMessageW(h,WM_COMMAND,MAKEWPARAM(firstSwatch,BN_CLICKED),0);
    SendMessageW(shades,LB_GETTEXT,0,reinterpret_cast<LPARAM>(code));
    const auto first=parseAccentColor(code);
    SendMessageW(shades,LB_SETTOPINDEX,0,0);
    SendMessageW(shades,WM_LBUTTONUP,0,MAKELPARAM(15,10));
    CHECK((GetWindowLongPtrW(shades,GWL_STYLE)&WS_VISIBLE)==0);
    CHECK(first && sampleRawPreview(h)==*first);
    SetWindowTextW(edit,L"rgb(256,0,0)");
    CHECK(!IsWindowEnabled(GetDlgItem(h,IDOK)));
    SendMessageW(h,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),0);
    CHECK(IsWindow(h));
    SetWindowTextW(edit,L"rgb(244, 100, 40)");
    CHECK(IsWindowEnabled(GetDlgItem(h,IDOK)));
    CHECK_EQ(sampleRawPreview(h),RGB(244,100,40));
    CHECK_EQ(uiCustomAccent(),std::optional<COLORREF>(previous));
    if (drive.run==0) {
        SendMessageW(h,WM_COMMAND,MAKEWPARAM(7105,BN_CLICKED),0);
        CHECK((GetWindowLongPtrW(shades,GWL_STYLE)&WS_VISIBLE)!=0);
        drive.phase=1;
        PostMessageW(shades,WM_KEYDOWN,VK_ESCAPE,0);
    } else PostMessageW(edit,WM_KEYDOWN,VK_RETURN,0);
}


}

static DWORD WINAPI checkPicker(void*) {
    // The host is never shown, and WS_DISABLED prevents the modal's focus request from activating it.
    // This still exercises real child controls through queued key messages, with no desktop focus.
    const auto inst=GetModuleHandleW(nullptr);
    WNDCLASSW hostClass{};
    hostClass.hInstance=inst; hostClass.lpszClassName=L"EdgeTasksAccentTestHost"; hostClass.lpfnWndProc=DefWindowProcW;
    const auto registered=RegisterClassW(&hostClass);
    CHECK(registered!=0);
    const auto h=registered ? CreateWindowExW(WS_EX_NOACTIVATE,hostClass.lpszClassName,L"accent-test",WS_POPUP|WS_DISABLED,50,50,350,480,
                                               nullptr,nullptr,inst,nullptr) : nullptr;
    CHECK(h!=nullptr);
    if (h) {
        setUiAccentPreference("#010203");
        for (int run=0;run<2;++run) {
            drive={h,run,0,false};
            const auto timer=SetTimer(nullptr,0,10,drivePicker);
            CHECK(timer!=0);
            if (!timer) break;
            const auto result=showAccentPicker(h,96,run==1);
            KillTimer(nullptr,timer);
            CHECK(drive.called && (run!=0 || drive.phase==2));
            CHECK_EQ(result,run==0 ? std::nullopt : std::optional<COLORREF>(RGB(244,100,40)));
            CHECK(!activeEmbeddedModal(h));
            CHECK_EQ(uiCustomAccent(),std::optional<COLORREF>(previous));
        }
        setUiAccentPalette(AccentPalette::Green);
    }
    if (h) CHECK(DestroyWindow(h));
    return 0;
}

static void test_embedded_color_picker() {
    auto thread=CreateThread(nullptr,0,checkPicker,nullptr,0,nullptr);
    CHECK(thread!=nullptr);
    if (!thread) return;
    const auto wait=WaitForSingleObject(thread,5000);
    if (wait!=WAIT_OBJECT_0) {
        std::fprintf(stderr,"Picker test worker did not exit (wait=%lu).\n",static_cast<unsigned long>(wait));
        ExitProcess(1);
    }
    CloseHandle(thread);
}

static void test_only_base_accent_reloads() {
    App app;
    app.snap.prefs={{"ui.accent","#553311"},{"ui.colors.light","bg=#012345;ink=#FEDCBA"},
                    {"ui.colors.dark","bg=#101112;stripBg=#13579B"}};
    app.loadAppearancePrefs();
    CHECK_EQ(uiCustomAccent(),std::optional<COLORREF>(RGB(85,51,17)));
    CHECK_EQ(uiColors(false).bg,uiBaseColors(false).bg);
    CHECK_EQ(uiColors(true).bg,uiBaseColors(true).bg);
    auto next=app.snap;
    next.prefs.back().second="bg=#FFFFFF";
    app.applyCommitted(next);
    CHECK_EQ(uiColors(true).bg,uiBaseColors(true).bg);
    app.snap=DbSnapshot{};
    app.loadAppearancePrefs();
}

int main() {
    RUN(test_custom_color_entry);
    RUN(test_custom_accent_key);
    RUN(test_role_overrides_are_exact_and_mode_specific);
    RUN(test_custom_tones_preserve_neutrals_and_contrast);
    RUN(test_embedded_color_picker);
    RUN(test_only_base_accent_reloads);
    return report("win_accent");
}
