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
    for (size_t i = a; i < b; i++) if (s[i] < L'0' || s[i] > L'9') return false;
    return a < b;
}

bool parseDueText(const std::wstring& raw, int64_t& outMs, std::wstring& err) {
    std::wstring s = raw;
    while (!s.empty() && iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    if (s.empty()) return true;   // 空 = 无期限 (调用方处理 nullopt)
    // 归一全角冒号
    for (auto& c : s) if (c == L'：') c = L':';
    int Y = 0, Mo = 0, Dd = 0, hh = -1, mm = 0;
    bool hasDate = false, hasTime = false;
    SYSTEMTIME now; GetLocalTime(&now);
    size_t sp = s.find(L' ');
    std::wstring dpart = sp == std::wstring::npos ? s : s.substr(0, sp);
    std::wstring tpart = sp == std::wstring::npos ? L"" : s.substr(sp + 1);
    if (dpart == L"今天" || dpart == L"今日") { hasDate = true; Y = now.wYear; Mo = now.wMonth; Dd = now.wDay; }
    else if (dpart == L"明天" || dpart == L"明日") {
        hasDate = true;
        SYSTEMTIME t = now; WORD day = 1;
        // 简单加一天
        FILETIME ft; SystemTimeToFileTime(&t, &ft);
        ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
        u.QuadPart += 864000000000ULL;
        ft.dwLowDateTime = (DWORD)u.LowPart; ft.dwHighDateTime = (DWORD)u.HighPart;
        FileTimeToSystemTime(&ft, &t);
        Y = t.wYear; Mo = t.wMonth; Dd = t.wDay; (void)day;
    }
    else if (dpart.size() == 10 && dpart[4] == L'-' && dpart[7] == L'-' &&
             isDigits(dpart, 0, 4) && isDigits(dpart, 5, 7) && isDigits(dpart, 8, 10)) {
        hasDate = true;
        Y = _wtoi(dpart.substr(0, 4).c_str());
        Mo = twoDigit(dpart.c_str() + 5);
        Dd = twoDigit(dpart.c_str() + 8);
    } else if (dpart.size() == 5 && dpart[2] == L'-' &&
               isDigits(dpart, 0, 2) && isDigits(dpart, 3, 5)) {
        hasDate = true; Y = now.wYear;
        Mo = twoDigit(dpart.c_str()); Dd = twoDigit(dpart.c_str() + 3);
    } else if (tpart.empty() && (isDigits(dpart, 0, dpart.size()))) {
        // 纯数字: HH:MM 已含冒号的情况在下面处理; 这里视为非法
        err = L"无法识别的日期。可用: 今天 / 明天 / 2026-01-05 / 01-05 18:00 / 18:00";
        return false;
    } else {
        err = L"无法识别的日期。可用: 今天 / 明天 / 2026-01-05 / 01-05 18:00 / 18:00";
        return false;
    }
    if (!tpart.empty()) {
        size_t colon = tpart.find(L':');
        if (colon == std::wstring::npos && tpart.size() == 5 && tpart[2] == L'-') colon = 2;
        if (colon == std::wstring::npos || colon > 2 || !isDigits(tpart, 0, colon) ||
            !isDigits(tpart, colon + 1, colon + 3) || tpart.size() != colon + 3) {
            err = L"时间格式应为 HH:MM";
            return false;
        }
        hasTime = true;
        hh = twoDigit(tpart.c_str());
        mm = twoDigit(tpart.c_str() + colon + 1);
    } else if (!hasDate) {
        // 整串可能是 HH:MM
        size_t colon = s.find(L':');
        if (colon != std::wstring::npos && isDigits(s, 0, colon) &&
            isDigits(s, colon + 1, colon + 3) && s.size() == colon + 3) {
            hasDate = true; hasTime = true;
            Y = now.wYear; Mo = now.wMonth; Dd = now.wDay;
            hh = twoDigit(s.c_str()); mm = twoDigit(s.c_str() + colon + 1);
        } else {
            err = L"无法识别的日期。可用: 今天 / 明天 / 2026-01-05 / 01-05 18:00 / 18:00";
            return false;
        }
    }
    if (hh < 0) hh = 0;
    if (Mo < 1 || Mo > 12 || Dd < 1 || Dd > 31 || hh > 23 || mm > 59) {
        err = L"日期字段越界";
        return false;
    }
    SYSTEMTIME st{};
    st.wYear = (WORD)Y; st.wMonth = (WORD)Mo; st.wDay = (WORD)Dd;
    st.wHour = (WORD)hh; st.wMinute = (WORD)mm;
    std::string e8;
    if (!localDateTimeToUtcMs(st, hasTime, outMs, e8)) {
        err = u8to16(e8);
        return false;
    }
    return true;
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

static void modalLoop(App* app, Modal& md) {
    HWND prev = GetActiveWindow();
    HWND owner = app ? app->panel : nullptr;
    if (owner) EnableWindow(owner, FALSE);
    g_modal = &md;
    MSG msg;
    while (!md.closed) {
        int r = GetMessageW(&msg, nullptr, 0, 0);
        if (r == 0 || r == -1) break;
        if (msg.message == WM_QUIT) { md.closed = true; PostQuitMessage((int)msg.wParam); break; }
        if (!IsDialogMessageW(md.hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    g_modal = nullptr;
    if (owner) EnableWindow(owner, TRUE);
    if (prev && prev != md.hwnd) SetActiveWindow(prev);
}

static void makeFontFor(int dpi, LOGFONTW& lf, int dip, int weight) {
    lf = LOGFONTW{};
    lf.lfHeight = -MulDiv(dip, dpi, 96);
    lf.lfWeight = weight;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Microsoft YaHei UI");
}

// ---- IME 组字守卫: 候选确认期间 Enter 不提交 (规格 6.3) ----
struct EditGuard { bool composing = false; };
static LRESULT CALLBACK ImeGuardProc(HWND h, UINT m, WPARAM w, LPARAM l,
                                     UINT_PTR, DWORD_PTR) {
    EditGuard* g = (EditGuard*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!g) { g = new EditGuard(); SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)g); }
    if (m == WM_IME_STARTCOMPOSITION) g->composing = true;
    if (m == WM_IME_ENDCOMPOSITION) g->composing = false;
    if (m == WM_KEYDOWN && w == VK_RETURN) {
        if (g->composing) return DefWindowProcW(h, m, w, l);
        // 交给父窗口处理 Enter
        SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM((WORD)(uintptr_t)GetDlgCtrlID(h), BN_CLICKED), (LPARAM)h);
        return 0;
    }
    if (m == WM_DESTROY) { delete g; SetWindowLongPtrW(h, GWLP_USERDATA, 0); }
    return DefSubclassProc(h, m, w, l);
}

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
    HFONT font = nullptr;
    bool submitting = false;
};
static TaskFormState* g_tf = nullptr;

static LRESULT CALLBACK TaskFormProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    TaskFormState* st = g_tf;
    if (!st) return DefWindowProcW(h, m, w, l);
    auto dpi = st->app->dpi;
    switch (m) {
    case WM_CLOSE:
        if (g_modal) { g_modal->result = false; g_modal->closed = true; }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (st->font) DeleteObject(st->font);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDC_SAVE: {
            if (st->submitting) return 0;
            dbLog("IDC_SAVE enter submitting=%d", (int)st->submitting);
            auto get = [&](int id) {
                std::wstring v((size_t)GetWindowTextLengthW(GetDlgItem(h, id)), L'\0');
                GetWindowTextW(GetDlgItem(h, id), v.data(), (int)v.size() + 1);
                return v;
            };
            std::wstring title = get(IDC_TITLE);
            std::wstring due = get(IDC_DUE);
            std::wstring notes = get(IDC_NOTES);
            Services::TaskForm f;
            f.title = u16to8(title);
            f.notes = nfc(u16to8(notes));  // 备注允许换行, 仅 NFC
            int sel = (int)SendMessageW(GetDlgItem(h, IDC_PRI), CB_GETCURSEL, 0, 0);
            f.priority = sel <= 0 ? 1 : (sel == 1 ? 2 : 0);   // 0普通 1高 2低
            int64_t ms = 0; std::wstring err;
            if (!due.empty()) {
                if (!parseDueText(due, ms, err)) {
                    dbLog("IDC_SAVE due-parse-fail due=[%s]", u16to8(due).c_str());
                    SetWindowTextW(GetDlgItem(h, IDC_ERR), err.c_str());
                    return 0;
                }
                f.dueAt = ms;
            }
            // 即时校验 (worker 内还有最终校验)
            dbLog("IDC_SAVE title=[%s] due=[%s] notes_len=%d", f.title.c_str(), u16to8(due).c_str(), (int)f.notes.size());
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
            if (!serr.empty()) { SetWindowTextW(GetDlgItem(h, IDC_ERR), serr.c_str()); return 0; }
            st->out->values = f;
            st->out->saved = true;
            st->out->addStep = false;
            if (g_modal) { g_modal->result = true; g_modal->closed = true; }
            DestroyWindow(h);
        } return 0;
        case IDC_STEP:
            st->out->addStep = true;
            // 不关窗: 由调用方处理 (编辑根时)
            st->out->saved = false;
            if (g_modal) { g_modal->result = true; g_modal->closed = true; }
            DestroyWindow(h);
            return 0;
        case IDC_CANCEL:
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

    bool isRoot = !target.parentId.has_value();
    int W = 360, HH = isRoot ? 330 : 300;
    Modal md;
    TaskFormState st{ app, &out, target, {}, nullptr, false };
    g_tf = &st;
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
    SendMessageW(cPri, CB_ADDSTRING, 0, (LPARAM)L"普通");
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

    if (init) {
        SetWindowTextW(eTitle, u8to16(init->title).c_str());
        SetWindowTextW(eNotes, u8to16(init->notes).c_str());
        if (init->dueAt) SetWindowTextW(eDue, formatDue(*init->dueAt).c_str());
        int sel = init->priority == 2 ? 1 : init->priority == 0 ? 2 : 0;
        SendMessageW(cPri, CB_SETCURSEL, sel, 0);
    }
    ShowWindow(h, SW_SHOW);
    SetFocus(eTitle);
    modalLoop(App::self, md);
    g_tf = nullptr;
    if (out.saved && !out.addStep) return out;
    if (out.addStep) { out.saved = false; return out; }  // 调用方检查 addStep
    out.saved = false;
    return out;
}

// ================= 单行输入 =================

struct PromptState {
    std::wstring* inout;
    std::wstring* err;
    App* app;
    FormTarget target;
    bool submitting = false;
};
static PromptState* g_ps = nullptr;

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
                *st->err = u8to16(r.error().message);
                if (g_modal) g_modal->closed = true;
                DestroyWindow(h);
                return 0;
            }
            // 提交 worker 等待; 失败保留输入
            st->submitting = true;
            EnableWindow(GetDlgItem(h, IDC_PROMPT_OK), FALSE);
            std::wstring serr = st->app ? st->app->submitListWrite(st->target, u8to16(r.value())) : L"内部错误";
            EnableWindow(GetDlgItem(h, IDC_PROMPT_OK), TRUE);
            st->submitting = false;
            if (!serr.empty()) { *st->err = serr; if (g_modal) g_modal->closed = true; DestroyWindow(h); return 0; }
            *st->inout = u8to16(r.value());
            if (g_modal) { g_modal->result = true; g_modal->closed = true; }
            DestroyWindow(h);
            return 0;
        }
        if (LOWORD(w) == IDC_PROMPT_CANCEL) {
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
    PromptState st{ &inout, &errOut, app, target, false };
    g_ps = &st;
    int W = 320, HH = 120;
    RECT rc{ 0, 0, MulDiv(W, dpi, 96), MulDiv(HH, dpi, 96) };
    AdjustWindowRect(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE);
    RECT pr; GetWindowRect(parent, &pr);
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, wc.lpszClassName, caption,
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                             pr.left + 20, pr.top + 80, rc.right - rc.left, rc.bottom - rc.top,
                             parent, nullptr, wc.hInstance, nullptr);
    md.hwnd = h;
    mkStatic(h, dpi, label, 16, 12, W - 32, 18, 0);
    HWND e = mkEdit(h, dpi, 16, 34, W - 32, 24, IDC_PROMPT_EDIT);
    SetWindowTextW(e, inout.c_str());
    mkButton(h, dpi, L"取消", W - 180, HH - 46, 80, 30, IDC_PROMPT_CANCEL);
    mkButton(h, dpi, L"确定", W - 92, HH - 46, 76, 30, IDC_PROMPT_OK, true);
    ShowWindow(h, SW_SHOW);
    SendMessageW(e, EM_SETSEL, 0, -1);
    SetFocus(e);
    modalLoop(App::self, md);
    g_ps = nullptr;
    return md.result;
}

}  // namespace et
