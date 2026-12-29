#include "et_app.hpp"
#include <algorithm>
#include <chrono>
#include <commctrl.h>
#include <cwchar>
#include <windowsx.h>

namespace et {
std::wstring calendarDueText(const SYSTEMTIME& date, std::wstring_view time) {
    wchar_t dateText[20]{};
    swprintf(dateText,20,L"%04u-%02u-%02u",unsigned(date.wYear),unsigned(date.wMonth),unsigned(date.wDay));
    return std::wstring(dateText) + (time.empty() ? L"" : L" " + std::wstring(time));
}

namespace {
using namespace std::chrono;
constexpr int Prev=1, Next=2, Today=3, Clear=4, Cancel=5, Save=6, Time=7, ErrorLine=8, Date=9, Day=100;
constexpr int Width=292, Height=384;
constexpr auto FirstMonth=year(1969)/January, LastMonth=year(9999)/December;
constexpr auto TimeHint=L"时间留空时为 00:00。";

static year_month_day dateOf(const SYSTEMTIME& s) {
    return year(s.wYear)/month(s.wMonth)/day(s.wDay);
}

static SYSTEMTIME systemDate(year_month_day date) {
    SYSTEMTIME s{};
    s.wYear=WORD(int(date.year())); s.wMonth=WORD(unsigned(date.month())); s.wDay=WORD(unsigned(date.day()));
    return s;
}

static std::wstring_view trimField(std::wstring_view text) {
    constexpr auto space=L" \t\r\n\u00a0\u3000";
    auto first=text.find_first_not_of(space);
    return first==text.npos ? std::wstring_view{} : text.substr(first,text.find_last_not_of(space)-first+1);
}

static int decimal(std::wstring_view text) {
    int n=0;
    for (auto ch : text) {
        if (ch<L'0' || ch>L'9') return -1;
        n=n*10+(ch-L'0');
    }
    return n;
}

static std::optional<year_month_day> readDate(std::wstring_view text) {
    text=trimField(text);
    if (text.size()!=10 || text[4]!=L'-' || text[7]!=L'-') return {};
    const auto date=year(decimal(text.substr(0,4)))/decimal(text.substr(5,2))/decimal(text.substr(8));
    return date.ok() && date.year()/date.month()>=FirstMonth ? std::optional(date) : std::nullopt;
}

struct TimeParts {
    int hour=0, minute=0;
    std::wstring text() const {
        wchar_t out[8]{};
        swprintf(out,8,L"%02d:%02d",hour,minute);
        return out;
    }
};

static std::optional<TimeParts> readTime(std::wstring_view text) {
    text=trimField(text);
    if (text.empty()) return TimeParts{};
    if (text.size()!=5 || (text[2]!=L':' && text[2]!=L'：' && text[2]!=L'-')) return {};
    const auto h=decimal(text.substr(0,2)), m=decimal(text.substr(3));
    return h>=0 && h<24 && m>=0 && m<60 ? std::optional(TimeParts{h,m}) : std::nullopt;
}

enum class WheelArea { Month, Hour, Minute };

struct Calendar {
    explicit Calendar(DialogSkin& s, std::optional<int64_t> due) : skin(s), original(due) {
        SYSTEMTIME t{}; GetLocalTime(&t); today=dateOf(t);
        originalDate=today;
        if (due && utcMsToLocalSystemTime(*due,t)) {
            originalDate=dateOf(t);
            originalTime=TimeParts{t.wHour,t.wMinute}.text();
        }
        shown=originalDate.year()/originalDate.month();
    }
    DialogSkin& skin;
    HWND window{}, heading{}, time{};
    year_month_day today, originalDate;
    year_month shown;
    std::optional<int64_t> original, value;
    std::wstring originalTime;
    bool applied=false;
    int first=0, days=0, wheelRemainder=0;
    WheelArea wheelArea=WheelArea::Month;

    std::wstring field(int id) const {
        const auto control=GetDlgItem(window,id);
        std::wstring text(GetWindowTextLengthW(control)+1,L'\0');
        text.resize(GetWindowTextW(control,text.data(),int(text.size())));
        return text;
    }
    void update(std::optional<year_month_day> selected) {
        auto firstDay=shown/day(1);
        first=(weekday(sys_days(firstDay)).c_encoding()+6)%7;
        days=int(unsigned((shown/last).day()));
        auto label=std::to_wstring(int(shown.year()))+L" 年 "+std::to_wstring(unsigned(shown.month()))+L" 月";
        SetWindowTextW(heading,label.c_str());
        EnableWindow(GetDlgItem(window,Prev),shown>FirstMonth);
        EnableWindow(GetDlgItem(window,Next),shown<LastMonth);
        for (int i=0;i<42;++i) {
            auto b=GetDlgItem(window,Day+i);
            int d=i-first+1;
            bool valid=d>=1 && d<=days;
            if (valid) SetWindowTextW(b,std::to_wstring(d).c_str());
            skin.markPrimary(b,valid && selected && (shown/day(d))==*selected);
            ShowWindow(b,valid ? SW_SHOWNA : SW_HIDE);
        }
    }
    void setDate(year_month_day date) {
        // EN_CHANGE also moves the displayed month to the edited date and refreshes the highlight.
        SetDlgItemTextW(window,Date,calendarDueText(systemDate(date),{}).c_str());
    }
    void browse(int amount) {
        const auto next=std::clamp(shown+months(amount),FirstMonth,LastMonth);
        if (next==shown) return;
        // Browsing never overwrites the selection or an unfinished manual edit.
        shown=next;
        update(readDate(field(Date)));
    }
    void wheel(WPARAM w, LPARAM l) {
        POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        RECT popup{}, edit{};
        GetWindowRect(window,&popup);
        GetWindowRect(time,&edit);
        if (!PtInRect(&popup,p)) { wheelRemainder=0; return; }
        const auto area=!PtInRect(&edit,p) ? WheelArea::Month :
                        p.x<edit.left+(edit.right-edit.left)/2 ? WheelArea::Hour : WheelArea::Minute;
        if (wheelArea!=area) { wheelArea=area; wheelRemainder=0; }
        wheelRemainder+=GET_WHEEL_DELTA_WPARAM(w);
        const int steps=wheelRemainder/WHEEL_DELTA;
        wheelRemainder%=WHEEL_DELTA;
        if (!steps) return;
        if (area==WheelArea::Month) { browse(-steps); return; }
        if (auto parts=readTime(field(Time))) {
            const int limit=area==WheelArea::Hour ? 24 : 60;
            auto& part=area==WheelArea::Hour ? parts->hour : parts->minute;
            part=((part+steps)%limit+limit)%limit;
            SetWindowTextW(time,parts->text().c_str());
        }
    }
    void commit() {
        const auto date=readDate(field(Date));
        if (!date) {
            SetDlgItemTextW(window,ErrorLine,L"请输入有效日期（YYYY-MM-DD）。");
            return;
        }
        const auto raw=field(Time);
        const auto parts=readTime(raw);
        if (!parts) {
            SetDlgItemTextW(window,ErrorLine,L"请输入有效时间（HH:MM）或留空。");
            return;
        }
        const auto timeText=trimField(raw).empty() ? std::wstring{} : parts->text();
        if (original && *date==originalDate && timeText==originalTime && !originalTime.empty()) {
            value=original;
        } else {
            std::wstring error;
            if (!parseDueText(calendarDueText(systemDate(*date),timeText),value,error)) {
                SetDlgItemTextW(window,ErrorLine,error.c_str()); return;
            }
        }
        applied=true; DestroyWindow(window);
    }
};
LRESULT CALLBACK calendarProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    auto* s=reinterpret_cast<Calendar*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (m==WM_CLOSE) { DestroyWindow(h); return 0; }
    if (s && m==WM_MOUSEWHEEL) { s->wheel(w,l); return 0; }
    if (s && m==WM_COMMAND) {
        const int cmd=LOWORD(w);
        if (HIWORD(w)==EN_CHANGE && (cmd==Date || cmd==Time)) {
            SetDlgItemTextW(h,ErrorLine,TimeHint);
            if (cmd==Date) {
                const auto date=readDate(s->field(Date));
                if (date) s->shown=date->year()/date->month();
                s->update(date);
            }
            return 0;
        }
        if (HIWORD(w)!=BN_CLICKED) return 0;
        switch (cmd) {
        case Prev: s->browse(-1); return 0;
        case Next: s->browse(1); return 0;
        case Today: s->setDate(s->today); return 0;
        case Clear: s->value.reset(); s->applied=true; DestroyWindow(h); return 0;
        case Cancel: DestroyWindow(h); return 0;
        case Save: s->commit(); return 0;
        default: {
            const int d=cmd-Day-s->first+1;
            if (cmd>=Day && cmd<Day+42 && d>=1 && d<=s->days) s->setDate(s->shown/day(d));
            return 0;
        }
        }
    }
    return DefWindowProcW(h,m,w,l);
}
}

bool showDueCalendar(HWND owner, HWND /*field*/, int dpi, bool dark, std::optional<int64_t>& due) {
    auto inst=GetModuleHandleW(nullptr);
    const wchar_t* cls=L"EdgeTasksCalendar";
    static const auto registered=[&] {
        WNDCLASSW c{}; c.lpfnWndProc=calendarProc; c.hInstance=inst; c.lpszClassName=cls;
        c.hCursor=LoadCursorW(nullptr,IDC_ARROW); return RegisterClassW(&c);
    }();
    if (!registered) return false;
    DialogSkin skin(fitDialogDpi(owner,dpi,Width,Height),dark,L"选择期限",L"滚轮翻月；时间左调时，右调分。");
    Calendar s(skin,due);
    // 原日历使用 324×439 浮窗；这里改为可在主面板内显示的紧凑布局。
    auto h=createSkinnedPopup(owner,inst,cls,L"选择期限",skin.px(Width),skin.px(Height));
    if (!h) return false;
    s.window=h; SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&s));
    skin.attach(h);
    skin.button(L"‹",Prev,18,66,30,26);
    s.heading=skin.control(L"STATIC",L"",SS_CENTER,55,71,182,20);
    skin.button(L"›",Next,244,66,30,26);
    const wchar_t* week[]={L"一",L"二",L"三",L"四",L"五",L"六",L"日"};
    for (int i=0;i<7;++i) skin.control(L"STATIC",week[i],SS_CENTER,18+i*37,98,34,18);
    for (int i=0;i<42;++i) skin.button(L"",Day+i,18+(i%7)*37,119+(i/7)*26,34,24);
    skin.label(L"日期",18,285,30,22);
    auto date=skin.edit(Date,54,283,99,24);
    skin.label(L"时间",165,285,30,22);
    s.time=skin.control(L"EDIT",L"",WS_TABSTOP|ES_CENTER|ES_AUTOHSCROLL,202,283,72,24,Time);
    SendMessageW(s.time,EM_SETCUEBANNER,FALSE,(LPARAM)L"HH:MM");
    SetWindowTextW(s.time,s.originalTime.empty() ? L"00:00" : s.originalTime.c_str());
    skin.label(TimeHint,18,312,256,35,ErrorLine);
    skin.button(L"今天",Today,18,350,55,26);
    skin.button(L"清除",Clear,78,350,55,26);
    auto cancel=skin.button(L"取消",Cancel,158,350,54,26);
    skin.button(L"应用",Save,218,350,56,26,true);
    s.setDate(s.originalDate);
    runEmbeddedModal(h,cancel,[&](const MSG& msg) {
        if (msg.hwnd!=h && !IsChild(h,msg.hwnd)) return false;
        // Windows can target the focused edit, so route queued wheel input by pointer position.
        if (msg.message==WM_MOUSEWHEEL) { s.wheel(msg.wParam,msg.lParam); return true; }
        if (msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN && (msg.hwnd==date || msg.hwnd==s.time)) {
            s.commit(); return true;
        }
        return false;
    });
    if (s.applied) due=s.value;
    return s.applied;
}
}
