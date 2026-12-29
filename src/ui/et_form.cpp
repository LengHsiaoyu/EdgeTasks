#include "et_app.hpp"
#include "../platform/et_platform.hpp"
#include "../domain/et_unicode.hpp"
#include "../domain/et_rules.hpp"
#include <commctrl.h>
#include <windowsx.h>
#include <cstdio>
#include <cwctype>

namespace et {

// ================= 日期解析与格式化 =================

static int twoDigit(const wchar_t* p) { return (p[0] - L'0') * 10 + (p[1] - L'0'); }
static bool isDigits(const std::wstring& s, size_t a, size_t b) {
    if (a >= b || b > s.size()) return false;
    for (size_t i = a; i < b; i++) if (s[i] < L'0' || s[i] > L'9') return false;
    return true;
}

bool parseDueText(const std::wstring& raw, std::optional<int64_t>& outMs, std::wstring& err) {
    outMs.reset();
    err.clear();
    std::string utf8 = u16to8(raw);
    if (!raw.empty() && utf8.empty()) { err = L"期限文本编码无效"; return false; }
    std::wstring s = u8to16(trimUnicode(utf8));
    if (s.empty()) return true;
    // 归一全角冒号
    for (auto& c : s) if (c == L'：') c = L':';
    int Y = 0, Mo = 0, Dd = 0, hh = 0, mm = 0;
    SYSTEMTIME now; GetLocalTime(&now);
    size_t sp = s.find_first_of(L" \t\u3000");
    bool timeOnly = sp == std::wstring::npos && s.find(L':') != std::wstring::npos;
    std::wstring dpart = timeOnly ? L"今天" : s.substr(0, sp);
    std::wstring tpart = timeOnly ? s : sp == std::wstring::npos ? L"" :
        u8to16(trimUnicode(u16to8(s.substr(sp + 1))));
    if (dpart == L"今天" || dpart == L"今日") { Y = now.wYear; Mo = now.wMonth; Dd = now.wDay; }
    else if (dpart == L"明天" || dpart == L"明日") {
        SYSTEMTIME t = now;
        // 简单加一天
        FILETIME ft; SystemTimeToFileTime(&t, &ft);
        ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
        u.QuadPart += 864000000000ULL;
        ft.dwLowDateTime = (DWORD)u.LowPart; ft.dwHighDateTime = (DWORD)u.HighPart;
        FileTimeToSystemTime(&ft, &t);
        Y = t.wYear; Mo = t.wMonth; Dd = t.wDay;
    }
    else if (dpart.size() == 10 && dpart[4] == L'-' && dpart[7] == L'-' &&
             isDigits(dpart, 0, 4) && isDigits(dpart, 5, 7) && isDigits(dpart, 8, 10)) {
        Y = _wtoi(dpart.substr(0, 4).c_str());
        Mo = twoDigit(dpart.c_str() + 5);
        Dd = twoDigit(dpart.c_str() + 8);
    } else if (dpart.size() == 5 && dpart[2] == L'-' &&
               isDigits(dpart, 0, 2) && isDigits(dpart, 3, 5)) {
        Y = now.wYear;
        Mo = twoDigit(dpart.c_str()); Dd = twoDigit(dpart.c_str() + 3);
    } else {
        // 旧逻辑在这里提前拒绝 HH:MM，底部的 time-only 分支不可达。
        err = L"无法识别的日期。可用: 今天 / 明天 / 2026-01-05 / 01-05 18:00 / 18:00";
        return false;
    }
    bool hasTime = !tpart.empty();
    if (hasTime) {
        if (tpart.size() != 5 || (tpart[2] != L':' && tpart[2] != L'-') ||
            !isDigits(tpart, 0, 2) || !isDigits(tpart, 3, 5)) {
            err = L"时间格式应为 HH:MM";
            return false;
        }
        hh = twoDigit(tpart.c_str());
        mm = twoDigit(tpart.c_str() + 3);
    }
    if (Mo < 1 || Mo > 12 || Dd < 1 || Dd > 31 || hh > 23 || mm > 59) {
        err = L"日期字段越界";
        return false;
    }
    SYSTEMTIME st{};
    st.wYear = (WORD)Y; st.wMonth = (WORD)Mo; st.wDay = (WORD)Dd;
    st.wHour = (WORD)hh; st.wMinute = (WORD)mm;
    std::string e8;
    int64_t ms = 0;
    if (!localDateTimeToUtcMs(st, hasTime, ms, e8) || !isValidTime(ms)) {
        err = e8.empty() ? L"时间超出范围" : u8to16(e8);
        return false;
    }
    outMs = ms;
    return true;
}

std::wstring formatDueForEdit(int64_t ms) {
    SYSTEMTIME lt;
    if (!utcMsToLocalSystemTime(ms, lt)) return L"";
    wchar_t buf[32];
    swprintf(buf, 32, L"%04d-%02d-%02d %02d:%02d", lt.wYear, lt.wMonth, lt.wDay, lt.wHour, lt.wMinute);
    return buf;
}

std::wstring formatDue(int64_t ms) {
    SYSTEMTIME lt;
    if (!utcMsToLocalSystemTime(ms, lt)) return L"";
    SYSTEMTIME now; GetLocalTime(&now);
    auto toDays = [](const SYSTEMTIME& t) {
        FILETIME ft; SystemTimeToFileTime(&t, &ft);
        ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
        return (long long)(u.QuadPart / 864000000000ULL);
    };
    long long d = toDays(lt) - toDays(now);
    wchar_t buf[64];
    if (d == 0) swprintf(buf, 64, L"今天 %02d:%02d", lt.wHour, lt.wMinute);
    else if (d == 1) swprintf(buf, 64, L"明天 %02d:%02d", lt.wHour, lt.wMinute);
    else if (d == -1) swprintf(buf, 64, L"昨天 %02d:%02d", lt.wHour, lt.wMinute);
    else if (lt.wYear == now.wYear) swprintf(buf, 64, L"%d月%d日 %02d:%02d", lt.wMonth, lt.wDay, lt.wHour, lt.wMinute);
    else swprintf(buf, 64, L"%d年%d月%d日", lt.wYear, lt.wMonth, lt.wDay);
    return buf;
}

// ================= 模态窗口基础设施 =================

struct Modal {
    HWND hwnd = nullptr;
    bool closed = false;
    bool result = false;
};
static Modal* g_modal = nullptr;

static void modalLoop(Modal& md, HWND initialFocus) {
#if 0  // 旧顶层窗口通过禁用 owner 实现模态；子窗口不能禁用共同的根窗口。
    // app->panel 不是所有表单的直属父窗口（例如管理清单中新建）。
    const bool restoreOwner = owner && IsWindowEnabled(owner);
    if (restoreOwner) EnableWindow(owner, FALSE);
    Modal* previousModal = g_modal;
    g_modal = &md;
    MSG msg;
    while (!md.closed) {
        int r = GetMessageW(&msg, nullptr, 0, 0);
        if (r == -1) break;
        if (r == 0) { PostQuitMessage((int)msg.wParam); break; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && (msg.hwnd == md.hwnd || IsChild(md.hwnd, msg.hwnd))) {
            SendMessageW(md.hwnd, WM_CLOSE, 0, 0);
            continue;
        }
        if (!IsDialogMessageW(md.hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (IsWindow(md.hwnd)) DestroyWindow(md.hwnd);
    g_modal = previousModal;
    if (restoreOwner && IsWindow(owner)) { EnableWindow(owner, TRUE); SetActiveWindow(owner); }
#endif
    Modal* previousModal = g_modal;
    g_modal = &md;
    runEmbeddedModal(md.hwnd, initialFocus);
    g_modal = previousModal;
}

#if 0  // 旧原生表单字体；现由 DialogSkin 统一持有。
static void makeFontFor(int dpi, LOGFONTW& lf, int dip, int weight) {
    lf = LOGFONTW{};
    lf.lfHeight = -MulDiv(dip, dpi, 96);
    lf.lfWeight = weight;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Microsoft YaHei UI");
}

#endif

// ---- IME 组字守卫: 候选确认期间 Enter 不提交 (规格 6.3) ----
struct EditGuard { bool composing = false; };
static LRESULT CALLBACK ImeGuardProc(HWND h, UINT m, WPARAM w, LPARAM l,
                                     UINT_PTR, DWORD_PTR) {
    EditGuard* g = (EditGuard*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!g) { g = new EditGuard(); SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)g); }
    if (m == WM_IME_STARTCOMPOSITION) g->composing = true;
    if (m == WM_IME_ENDCOMPOSITION) g->composing = false;
    if (m == WM_GETDLGCODE && l && reinterpret_cast<MSG*>(l)->wParam == VK_RETURN)
        return DefSubclassProc(h,m,w,l) | DLGC_WANTMESSAGE;
    if (m == WM_KEYDOWN && w == VK_RETURN) {
        // DefWindowProcW 会绕过 EDIT 控件自己的输入法处理。
        if (g->composing) return DefSubclassProc(h, m, w, l);
        // 交给父窗口处理 Enter
        SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM((WORD)(uintptr_t)GetDlgCtrlID(h), BN_CLICKED), (LPARAM)h);
        return 0;
    }
    if (m == WM_NCDESTROY) { delete g; SetWindowLongPtrW(h, GWLP_USERDATA, 0); }
    return DefSubclassProc(h, m, w, l);
}

#if 0  // 旧原生控件构造保留供对照。
static HWND mkStatic(HWND parent, int dpi, const wchar_t* text, int x, int y, int w, int h,
                     int id, bool bold = false) {
    HWND s = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
                             MulDiv(x, dpi, 96), MulDiv(y, dpi, 96), MulDiv(w, dpi, 96), MulDiv(h, dpi, 96),
                             parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    LOGFONTW lf; makeFontFor(dpi, lf, 12, bold ? FW_BOLD : FW_NORMAL);
    SendMessageW(s, WM_SETFONT, (WPARAM)CreateFontIndirectW(&lf), TRUE);
    return s;
}

static HWND mkEdit(HWND parent, int dpi, int x, int y, int w, int h, int id, DWORD extra = 0) {
    HWND e = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                             WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | extra | WS_TABSTOP,
                             MulDiv(x, dpi, 96), MulDiv(y, dpi, 96),
                             MulDiv(w, dpi, 96), MulDiv(h, dpi, 96),
                             parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    LOGFONTW lf; makeFontFor(dpi, lf, 13, FW_NORMAL);
    SendMessageW(e, WM_SETFONT, (WPARAM)CreateFontIndirectW(&lf), TRUE);
    SetWindowSubclass(e, ImeGuardProc, 1, 0);
    return e;
}

static HWND mkButton(HWND parent, int dpi, const wchar_t* text, int x, int y, int w, int h,
                     int id, bool def = false) {
    HWND b = CreateWindowExW(0, L"BUTTON", text,
                             WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP | (def ? BS_DEFPUSHBUTTON : 0),
                             MulDiv(x, dpi, 96), MulDiv(y, dpi, 96),
                             MulDiv(w, dpi, 96), MulDiv(h, dpi, 96),
                             parent, (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    LOGFONTW lf; makeFontFor(dpi, lf, 13, FW_NORMAL);
    SendMessageW(b, WM_SETFONT, (WPARAM)CreateFontIndirectW(&lf), TRUE);
    return b;
}

#endif

// ================= 任务表单 =================

enum {
    IDC_TITLE = 501, IDC_DUE, IDC_PRI, IDC_NOTES, IDC_SAVE, IDC_CANCEL, IDC_STEP, IDC_ERR,
    IDC_PROMPT_EDIT = 601, IDC_PROMPT_OK, IDC_PROMPT_CANCEL,
};

struct TaskFormState {
    App* app;
    FormOutcome* out;
    FormTarget target;
    std::wstring err;
    // HFONT font = nullptr; 现由 DialogSkin 持有。
    bool submitting = false;
    // std::optional<int64_t> originalDue; 未触碰日历时直接保留 due 原值。
    std::optional<int> originalReminder;
    std::optional<int64_t> due;
    DialogSkin* skin = nullptr;
    int priority = 1;
};
static constexpr int priorityFirst = 540;
static void markPriority(HWND h, const TaskFormState& state) {
    for (int i = 0; i < 3; ++i) state.skin->markPrimary(GetDlgItem(h,priorityFirst+i),i == state.priority);
}
static TaskFormState* g_tf = nullptr;

static LRESULT CALLBACK TaskFormProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    TaskFormState* st = g_tf;
    if (!st) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_CLOSE:
        if (st->submitting) return 0;
        if (g_modal) { g_modal->result = false; g_modal->closed = true; }
        DestroyWindow(h);
        return 0;
    case WM_COMMAND:
        if (LOWORD(w) >= priorityFirst && LOWORD(w) < priorityFirst+3 && HIWORD(w) == BN_CLICKED) {
            if (!st->submitting) { st->priority = LOWORD(w)-priorityFirst; markPriority(h,*st); }
            return 0;
        }
        switch (LOWORD(w)) {
        case IDC_DUE: {
            if (HIWORD(w) != BN_CLICKED || st->submitting) return 0;
            auto field = GetDlgItem(h, IDC_DUE);
            if (showDueCalendar(h, field, st->app->dpi, st->app->darkTheme, st->due)) {
                auto text = st->due ? formatDueForEdit(*st->due) + L"  ▾" : L"选择日期和时间  ▾";
                SetWindowTextW(field, text.c_str());
            }
            SetFocus(field);
            return 0;
        }
        case IDC_SAVE: {
            if (st->submitting) return 0;
            dbLog("IDC_SAVE enter submitting=%d", (int)st->submitting);
            auto get = [&](int id) {
                std::wstring v((size_t)GetWindowTextLengthW(GetDlgItem(h, id)), L'\0');
                GetWindowTextW(GetDlgItem(h, id), v.data(), (int)v.size() + 1);
                return v;
            };
            std::wstring title = get(IDC_TITLE);
            // std::wstring due = get(IDC_DUE); 期限按钮持有已验证的 UTC 时间。
            std::wstring notes = get(IDC_NOTES);
            Services::TaskForm f;
            f.title = u16to8(title);
            f.notes = u16to8(notes);  // Worker 会校验并 NFC 规范化，不提前吞掉错误。
            if (!notes.empty() && f.notes.empty()) {
                SetWindowTextW(GetDlgItem(h, IDC_ERR), L"备注编码无效");
                SetFocus(GetDlgItem(h, IDC_NOTES));
                return 0;
            }
            // int sel = (int)SendMessageW(GetDlgItem(h, IDC_PRI), CB_GETCURSEL, 0, 0);
            f.priority = st->priority;
            f.dueAt = st->due;  // 旧版保存时 parseDueText(due, ...)，现在由日历确认时校验。
            if (f.dueAt) f.remindBeforeMin = st->originalReminder;
            // 即时校验 (worker 内还有最终校验)
            // dbLog(... title, due ...) 曾写入用户输入；诊断不记录任务正文。
            auto tr = validateTaskTitle(f.title);
            if (!tr.ok()) { dbLog("IDC_SAVE title-invalid"); SetWindowTextW(GetDlgItem(h, IDC_ERR), u8to16(tr.error().message).c_str()); return 0; }
            if (!f.notes.empty()) {
                auto nr = validateNotes(f.notes);
                if (!nr.ok()) { SetWindowTextW(GetDlgItem(h, IDC_ERR), u8to16(nr.error().message).c_str()); return 0; }
            }
            // 提交到 worker 并等待; 失败保留输入 (规格 §5)
            st->submitting = true;
            EnableWindow(GetDlgItem(h, IDC_SAVE), FALSE);
            std::wstring serr = st->app ? st->app->submitWrite(st->target, f) : L"内部错误";
            EnableWindow(GetDlgItem(h, IDC_SAVE), TRUE);
            st->submitting = false;
            if (!serr.empty()) {
                SetWindowTextW(GetDlgItem(h, IDC_ERR), serr.c_str());
                SetFocus(GetDlgItem(h, IDC_TITLE));
                return 0;
            }
            st->out->values = f;
            st->out->saved = true;
            st->out->addStep = false;
            if (g_modal) { g_modal->result = true; g_modal->closed = true; }
            DestroyWindow(h);
        } return 0;
        case IDC_STEP:
            if (st->submitting) return 0;
            st->out->addStep = true;
            // 不关窗: 由调用方处理 (编辑根时)
            st->out->saved = false;
            if (g_modal) { g_modal->result = true; g_modal->closed = true; }
            DestroyWindow(h);
            return 0;
        case IDC_CANCEL:
            if (st->submitting) return 0;
            if (g_modal) { g_modal->result = false; g_modal->closed = true; }
            DestroyWindow(h);
            return 0;
        default:
            // Enter 从标题/期限框触发保存 (ImeGuard 转发 BN_CLICKED, id=控件ID)
            if (HIWORD(w) == BN_CLICKED && (LOWORD(w) == IDC_TITLE || LOWORD(w) == IDC_DUE))
                SendMessageW(h, WM_COMMAND, MAKEWPARAM(IDC_SAVE, BN_CLICKED), l);
            return 0;
        }
    }
    return DefWindowProcW(h, m, w, l);
}

FormOutcome showTaskForm(App* app, HWND parent, int dpi, const wchar_t* caption,
                         const Services::TaskForm* init, const FormTarget& target) {
    FormOutcome out;
    static bool reg = false;
    WNDCLASSW wc{};
    wc.lpfnWndProc = TaskFormProc; wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"EdgeTasksForm";
    if (!reg) { RegisterClassW(&wc); reg = true; }

    // 旧版 W=360，根/子任务窗口高 330/300。
    constexpr int W = 336, HH = 352;
    Modal md;
    TaskFormState st{app, &out, target};
    DialogSkin skin(fitDialogDpi(parent,dpi,W,HH), app->darkTheme, caption, L"填写标题，按需设置期限和备注。");
    g_tf = &st;
#if 0  // 旧系统标题栏和控件坐标，保留用于对照。
    RECT rc{ 0, 0, MulDiv(W, dpi, 96), MulDiv(HH, dpi, 96) };
    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    RECT work = workAreaFor(parent);
    RECT pr; GetWindowRect(parent, &pr);
    int x = pr.left + ((pr.right - pr.left) - (rc.right - rc.left)) / 2;
    int y = pr.top + 60;
    if (x < work.left) x = work.left + 8;
    if (y + (rc.bottom - rc.top) > work.bottom) y = work.bottom - (rc.bottom - rc.top) - 8;

    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, wc.lpszClassName, caption,
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                             x, y, rc.right - rc.left, rc.bottom - rc.top,
                             parent, nullptr, wc.hInstance, nullptr);
    md.hwnd = h;
    if (!h) { g_tf = nullptr; return out; }
    st.font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

    mkStatic(h, dpi, L"标题", 16, 12, 60, 18, 0, true);
    HWND eTitle = mkEdit(h, dpi, 16, 32, W - 32, 24, IDC_TITLE);
    mkStatic(h, dpi, L"期限 (今天 / 明天 / 2026-01-05 18:00 / 18:00)", 16, 64, W - 32, 16, 0);
    HWND eDue = mkEdit(h, dpi, 16, 82, 180, 24, IDC_DUE);
    HWND cPri = CreateWindowExW(0, L"COMBOBOX", L"",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                MulDiv(204, dpi, 96), MulDiv(82, dpi, 96),
                                MulDiv(140, dpi, 96), MulDiv(200, dpi, 96),
                                h, (HMENU)IDC_PRI, wc.hInstance, nullptr);
    {
        LOGFONTW lf; makeFontFor(dpi, lf, 13, FW_NORMAL);
        st.font = CreateFontIndirectW(&lf);
        SendMessageW(cPri, WM_SETFONT, (WPARAM)st.font, TRUE);
    }
    // SendMessageW(cPri, CB_ADDSTRING, 0, (LPARAM)L"普通");  // 旧称；优先级数值不变。
    SendMessageW(cPri, CB_ADDSTRING, 0, (LPARAM)L"中");
    SendMessageW(cPri, CB_ADDSTRING, 0, (LPARAM)L"高优先级");
    SendMessageW(cPri, CB_ADDSTRING, 0, (LPARAM)L"低优先级");
    SendMessageW(cPri, CB_SETCURSEL, 0, 0);
    mkStatic(h, dpi, L"备注", 16, 114, 60, 18, 0, true);
    HWND eNotes = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL |
                                  ES_MULTILINE | ES_AUTOVSCROLL,
                                  MulDiv(16, dpi, 96), MulDiv(134, dpi, 96),
                                  MulDiv(W - 32, dpi, 96), MulDiv(80, dpi, 96),
                                  h, (HMENU)IDC_NOTES, wc.hInstance, nullptr);
    {
        LOGFONTW lf; makeFontFor(dpi, lf, 13, FW_NORMAL);
        SendMessageW(eNotes, WM_SETFONT, (WPARAM)CreateFontIndirectW(&lf), TRUE);
    }
    HWND eErr = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                MulDiv(16, dpi, 96), MulDiv(220, dpi, 96),
                                MulDiv(W - 32, dpi, 96), MulDiv(18, dpi, 96),
                                h, (HMENU)IDC_ERR, wc.hInstance, nullptr);
    {
        LOGFONTW lf; makeFontFor(dpi, lf, 11, FW_NORMAL);
        HFONT f = CreateFontIndirectW(&lf);
        SendMessageW(eErr, WM_SETFONT, (WPARAM)f, TRUE);
    }
    int by = HH - 46;
    if (target.allowAddStep) mkButton(h, dpi, L"＋ 添加子任务", 16, by, 130, 30, IDC_STEP);
    mkButton(h, dpi, L"取消", W - 180, by, 80, 30, IDC_CANCEL);
    mkButton(h, dpi, L"保存", W - 92, by, 76, 30, IDC_SAVE, true);
#endif
    HWND h = createSkinnedPopup(parent, wc.hInstance, wc.lpszClassName, caption, skin.px(W), skin.px(HH));
    md.hwnd = h;
    if (!h) { g_tf = nullptr; return out; }
    skin.attach(h);
    st.skin = &skin;
    skin.label(L"任务标题",20,79,180,22);
    HWND eTitle = skin.edit(IDC_TITLE,22,103,292,25);
    if (eTitle) SetWindowSubclass(eTitle,ImeGuardProc,1,0);
    skin.label(L"期限（可选）",20,143,170,22);
    auto eDue = skin.button(L"选择日期和时间  ▾",IDC_DUE,20,166,182,34);
    skin.label(L"优先级",212,143,100,22);
    // 旧 CBS_DROPDOWNLIST 替换为三个同主题的选择按钮。
    skin.button(L"低",priorityFirst,212,166,32,34);
    skin.button(L"中",priorityFirst+1,248,166,32,34);
    skin.button(L"高",priorityFirst+2,284,166,32,34);
    skin.label(L"备注（可选）",20,215,180,20);
    HWND eNotes = skin.edit(IDC_NOTES,22,240,292,42,true);
    skin.label(L"",20,284,296,23,IDC_ERR);
    if (target.allowAddStep) skin.button(L"＋ 添加子任务",IDC_STEP,20,306,114,32);
    skin.button(L"取消",IDC_CANCEL,174,306,60,32);
    skin.button(L"保存任务",IDC_SAVE,242,306,74,32,true);

    if (init) {
        SetWindowTextW(eTitle, u8to16(init->title).c_str());
        SetWindowTextW(eNotes, u8to16(init->notes).c_str());
        st.due = init->dueAt;
        st.originalReminder = init->remindBeforeMin;
        if (st.due) SetWindowTextW(eDue, (formatDueForEdit(*st.due) + L"  ▾").c_str());
        st.priority = init->priority;
    }
    markPriority(h,st);
    modalLoop(md, eTitle);
    g_tf = nullptr;
    if (out.saved && !out.addStep) return out;
    if (out.addStep) { out.saved = false; return out; }  // 调用方检查 addStep
    out.saved = false;
    return out;
}

// ================= 单行输入 =================

struct PromptState {
    std::wstring* inout;
    App* app;
    FormTarget target;
    bool submitting = false;
};
static PromptState* g_ps = nullptr;
static constexpr int IDC_PROMPT_ERR = 604;

static LRESULT CALLBACK PromptProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    PromptState* st = g_ps;
    if (!st) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_CLOSE:
        if (!st->submitting && g_modal) g_modal->closed = true;
        if (!st->submitting) DestroyWindow(h);
        return 0;
    case WM_COMMAND:
        if (LOWORD(w) == IDC_PROMPT_OK || (HIWORD(w) == BN_CLICKED && LOWORD(w) == IDC_PROMPT_EDIT)) {
            if (st->submitting) return 0;
            std::wstring v((size_t)GetWindowTextLengthW(GetDlgItem(h, IDC_PROMPT_EDIT)), L'\0');
            GetWindowTextW(GetDlgItem(h, IDC_PROMPT_EDIT), v.data(), (int)v.size() + 1);
            std::string s = u16to8(v);
            auto r = validateListName(s);
            if (!r.ok()) {
                // DestroyWindow(h) 会丢失用户输入；在原对话框就地显示错误。
                SetWindowTextW(GetDlgItem(h, IDC_PROMPT_ERR), u8to16(r.error().message).c_str());
                SetFocus(GetDlgItem(h, IDC_PROMPT_EDIT));
                return 0;
            }
            // 提交 worker 等待; 失败保留输入
            st->submitting = true;
            EnableWindow(GetDlgItem(h, IDC_PROMPT_OK), FALSE);
            std::wstring serr = st->app ? st->app->submitListWrite(st->target, u8to16(r.value())) : L"内部错误";
            EnableWindow(GetDlgItem(h, IDC_PROMPT_OK), TRUE);
            st->submitting = false;
            if (!serr.empty()) {
                SetWindowTextW(GetDlgItem(h, IDC_PROMPT_ERR), serr.c_str());
                SetFocus(GetDlgItem(h, IDC_PROMPT_EDIT));
                return 0;
            }
            *st->inout = u8to16(r.value());
            if (g_modal) { g_modal->result = true; g_modal->closed = true; }
            DestroyWindow(h);
            return 0;
        }
        if (LOWORD(w) == IDC_PROMPT_CANCEL) {
            if (st->submitting) return 0;
            if (g_modal) g_modal->closed = true;
            DestroyWindow(h);
            return 0;
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

bool showPrompt(App* app, HWND parent, int dpi, const wchar_t* caption, const wchar_t* label,
                std::wstring& inout, std::wstring& errOut, const FormTarget& target) {
    static bool reg = false;
    WNDCLASSW wc{};
    wc.lpfnWndProc = PromptProc; wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"EdgeTasksPrompt";
    if (!reg) { RegisterClassW(&wc); reg = true; }
    Modal md;
    errOut.clear();
    PromptState st{ &inout, app, target, false };
    g_ps = &st;
    DialogSkin skin(fitDialogDpi(parent,dpi,350,218), app->darkTheme, caption, L"用一个好辨认的名字归类任务。");
#if 0  // 保留旧原生表单布局。
    int W = 320, HH = 156;  // 旧高度 120 无行内错误空间。
    RECT rc{ 0, 0, MulDiv(W, dpi, 96), MulDiv(HH, dpi, 96) };
    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    RECT pr; GetWindowRect(parent, &pr);
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, wc.lpszClassName, caption,
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                             pr.left + 20, pr.top + 80, rc.right - rc.left, rc.bottom - rc.top,
                             parent, nullptr, wc.hInstance, nullptr);
    md.hwnd = h;
    if (!h) { g_ps = nullptr; errOut = L"无法打开清单编辑窗口"; return false; }
    mkStatic(h, dpi, label, 16, 12, W - 32, 18, 0);
    HWND e = mkEdit(h, dpi, 16, 34, W - 32, 24, IDC_PROMPT_EDIT);
    SetWindowTextW(e, inout.c_str());
    mkStatic(h, dpi, L"", 16, 64, W - 32, 38, IDC_PROMPT_ERR);
    mkButton(h, dpi, L"取消", W - 180, HH - 46, 80, 30, IDC_PROMPT_CANCEL);
    mkButton(h, dpi, L"确定", W - 92, HH - 46, 76, 30, IDC_PROMPT_OK, true);
#endif
    HWND h = createSkinnedPopup(parent,wc.hInstance,wc.lpszClassName,caption,skin.px(350),skin.px(218));
    md.hwnd = h;
    if (!h) { g_ps = nullptr; errOut = L"无法打开清单编辑窗口"; return false; }
    skin.attach(h);
    skin.label(label,20,80,310,20);
    HWND e = skin.edit(IDC_PROMPT_EDIT,22,110,306,26);
    if (e) SetWindowSubclass(e,ImeGuardProc,1,0);
    SetWindowTextW(e,inout.c_str());
    skin.label(L"",20,144,310,24,IDC_PROMPT_ERR);
    skin.button(L"取消",IDC_PROMPT_CANCEL,166,174,72,32);
    skin.button(target.listOp == FormTarget::CreateList ? L"创建清单" : L"保存名称",IDC_PROMPT_OK,246,174,84,32,true);
    SendMessageW(e, EM_SETSEL, 0, -1);
    modalLoop(md, e);
    g_ps = nullptr;
    return md.result;
}

}  // namespace et
