#include "et_app.hpp"
#include "../domain/et_rules.hpp"
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <memory>

#pragma comment(lib, "comctl32.lib")

// mingw 的 DRAWITEMSTRUCT 字段名与 MSVC 不同
#ifdef __MINGW32__
#define DI_HDC hDC
#else
#define DI_HDC hdc
#endif
// mingw windowsx.h 缺少列表命中测试宏
#ifndef LBHT_NOWHERE
#define LBHT_NOWHERE 0x0001
#endif
#ifndef GET_HITTESTCODE
#define GET_HITTESTCODE(lp) ((WORD)HIWORD(lp))
#endif
#ifndef GET_INDEX
#define GET_INDEX(lp) ((WORD)LOWORD(lp))
#endif

namespace et {

App* App::self = nullptr;

LRESULT CALLBACK App::PanelProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return self ? self->onPanel(h, m, w, l) : DefWindowProcW(h, m, w, l);
}
LRESULT CALLBACK App::StripProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return self ? self->onStrip(h, m, w, l) : DefWindowProcW(h, m, w, l);
}

// ---- 调色 (design/overview.png) ----
static const COLORREF kBg      = RGB(247, 249, 250);
static const COLORREF kCard    = RGB(255, 255, 255);
static const COLORREF kTeal    = RGB(15, 118, 110);
static const COLORREF kTealBg  = RGB(236, 249, 246);
static const COLORREF kOrange  = RGB(194, 65, 12);
static const COLORREF kInk     = RGB(30, 41, 59);
static const COLORREF kGray    = RGB(100, 116, 139);
static const COLORREF kLight   = RGB(148, 163, 184);
static const COLORREF kLine    = RGB(226, 232, 240);
static const COLORREF kDoneBg  = RGB(241, 245, 249);

#define IDI_APPICON 101

static int D(int dip) { return App::self ? dip2px(dip, App::self->dpi) : dip; }

static void setBkTransparent(HDC dc) { SetBkMode(dc, TRANSPARENT); }

static void drawEllipsis(HDC dc, const std::wstring& s, RECT rc, UINT flags = DT_END_ELLIPSIS | DT_SINGLELINE | DT_NOPREFIX) {
    DrawTextW(dc, s.c_str(), (int)s.size(), &rc, flags);
}

static void roundRectF(HDC dc, RECT rc, int r, HBRUSH fill, HPEN pen) {
    HBRUSH of = (HBRUSH)SelectObject(dc, fill);
    HPEN op = (HPEN)SelectObject(dc, pen);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, r, r);
    SelectObject(dc, of); SelectObject(dc, op);
}

static void drawCheckbox(HDC dc, RECT box, int state) {  // 0未选 1已选 2半选
    if (state == 0) {
        roundRectF(dc, box, D(6), GetStockBrush(WHITE_BRUSH), CreatePen(PS_SOLID, 1, kLight));
    } else {
        roundRectF(dc, box, D(6), CreateSolidBrush(kTeal), CreatePen(PS_SOLID, 1, kTeal));
        int w = box.right - box.left, h = box.bottom - box.top;
        int cx = box.left + w / 2, cy = box.top + h / 2;
        HPEN pen = CreatePen(PS_SOLID, D(2), RGB(255, 255, 255));
        HPEN op = (HPEN)SelectObject(dc, pen);
        SetBkColor(dc, kTeal);
        if (state == 1) {   // 对勾
            POINT pts[3] = {{cx - w / 5, cy}, {cx - w / 12, cy + h / 6}, {cx + w / 4, cy - h / 5}};
            Polyline(dc, pts, 3);
        } else {            // 半选横线
            MoveToEx(dc, cx - w / 4, cy, nullptr);
            LineTo(dc, cx + w / 4, cy);
        }
        SelectObject(dc, op);
        DeleteObject(pen);
    }
}

// ================= 初始化 =================

static void makeFont(HFONT* f, int dipHeight, int weight, const wchar_t* face = L"Microsoft YaHei UI") {
    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(dipHeight, App::self->dpi, 96);
    lf.lfWeight = weight;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, face);
    *f = CreateFontIndirectW(&lf);
}

void App::ensureFonts() {
    if (fTitle) { DeleteObject(fTitle); DeleteObject(fBody); DeleteObject(fMeta); DeleteObject(fGlyph); }
    makeFont(&fTitle, 15, FW_BOLD);
    makeFont(&fBody, 14, FW_NORMAL);
    makeFont(&fMeta, 12, FW_NORMAL);
    makeFont(&fGlyph, 16, FW_NORMAL);
}

bool App::init(HINSTANCE hi, const std::wstring& cmdLine) {
    self = this;
    inst = hi;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&icc);
    taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    // 数据目录
    DataRoot root = resolveDataRoot(cmdLine);
    if (!root.ok) {
        MessageBoxW(nullptr, u8to16(root.error).c_str(), L"拾边清单 — 无法启动",
                    MB_OK | MB_ICONERROR);
        return false;
    }
    if (!instance.acquire(root.pathW)) {
        return false;   // 已唤回第一实例
    }
    auto om = store.open(root.pathU8, ids);
    if (!om.ok()) {
        MessageBoxW(nullptr, (L"无法打开数据库：\n" + u8to16(om.error().message)).c_str(),
                    L"拾边清单 — 无法启动", MB_OK | MB_ICONERROR);
        instance.release();
        return false;
    }
    snap = *store.loadSnapshot();
    activeListId = resolveActiveList(snap, snap.pref("activeListId"));
    privacy = snap.pref("privacy") == "1";
    {
        std::string r = snap.pref("strip.ratio");
        if (!r.empty()) stripRatio = std::min(1.0, std::max(0.0, atof(r.c_str())));
        std::string side = snap.pref("window.side");
        stripTopmost = snap.pref("strip.topmost") != "0";
        std::string w = snap.pref("window.widthDip"), h = snap.pref("window.heightDip");
        if (!w.empty()) panelWDip = atoi(w.c_str());
        if (!h.empty()) panelHDip = atoi(h.c_str());
        (void)side;
    }
    ensureFonts();

    // 面板窗口类
    WNDCLASSW wc{};
    wc.lpfnWndProc = PanelProc; wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"EdgeTasksPanel";
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(IDI_APPICON));
    RegisterClassW(&wc);
    wc.lpfnWndProc = StripProc;
    wc.lpszClassName = L"EdgeTasksStrip";
    RegisterClassW(&wc);

    panel = CreateWindowExW(0, L"EdgeTasksPanel", L"拾边清单",
                            WS_POPUP | WS_CLIPCHILDREN,
                            0, 0, D(360), D(520), nullptr, nullptr, hi, nullptr);
    listBox = CreateWindowExW(0, L"LISTBOX", L"",
                              WS_CHILD | WS_VISIBLE | WS_VSCROLL |
                              LBS_OWNERDRAWVARIABLE | LBS_NOINTEGRALHEIGHT | LBS_NOTIFY | LBS_HASSTRINGS,
                              0, 0, 10, 10, panel, (HMENU)100, hi, nullptr);
    SetWindowSubclass(listBox, ListProc, 1, 0);
    searchBox = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | ES_AUTOHSCROLL | WS_TABSTOP,
        0, 0, 10, 10, panel, (HMENU)101, hi, nullptr);
    SendMessageW(searchBox, WM_SETFONT, (WPARAM)fBody, TRUE);
    ShowWindow(searchBox, SW_HIDE);
    // 悬停读全名 (规格 6.2)
    tip = CreateWindowExW(0, TOOLTIPS_CLASS, nullptr,
                          WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                          CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                          panel, nullptr, hi, nullptr);
    if (tip) {
        SetWindowPos(tip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        TOOLINFO ti{};
        ti.cbSize = sizeof(ti);
        ti.uFlags = TTF_SUBCLASS | TTF_IDISHWND;
        ti.hwnd = listBox;
        ti.uId = (UINT_PTR)listBox;
        ti.lpszText = (LPWSTR)L"";
        SendMessageW(tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        SendMessageW(tip, TTM_SETMAXTIPWIDTH, 0, D(320));
    }
    strip = CreateWindowExW(WS_EX_TOOLWINDOW, L"EdgeTasksStrip", L"拾边清单小条",
                            WS_POPUP, 0, 0, D(168), D(48), nullptr, nullptr, hi, nullptr);
    if (stripTopmost) SetWindowPos(strip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    // 圆角
    {
        HRGN rg = CreateRoundRectRgn(0, 0, D(360) + 1, D(520) + 1, D(14), D(14));
        SetWindowRgn(panel, rg, FALSE);   // 区域归窗口所有
    }
    {
        HRGN rg = CreateRoundRectRgn(0, 0, D(168) + 1, D(48) + 1, D(10), D(10));
        SetWindowRgn(strip, rg, FALSE);
    }

    // 托盘
    HICON ico = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                  GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    trayOk = tray.registerIcon(panel, ico, L"拾边清单 — 单击唤回");

    positionPanel();
    positionStrip();
    rebuildRows();
    // 数据库串行工作线程 (规格 §5): 此后 Store 仅在 worker 线程访问
    db.start(&store, &ids, panel);
    ShowWindow(panel, SW_SHOWNORMAL);
    UpdateWindow(panel);
    SetFocus(listBox);
    return true;
}

void App::postFire(DbCmd fn) { db.post(std::move(fn)); }

void App::applyCommitted(const DbSnapshot& s) {
    snap = s;
    activeListId = resolveActiveList(snap, snap.pref("activeListId"));
    privacy = snap.pref("privacy") == "1";
    rebuildRows();
}

bool App::waitReq(uint64_t reqId, DWORD ms, DbDone& out) {
    // 泵消息直到 reqId 的结果到达 (drainResults 会拦截等待中的 id)
    DWORD deadline = GetTickCount() + ms;
    waitingId_ = reqId; waitingHit_ = false;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) { waitingId_ = 0; PostQuitMessage((int)m.wParam); return false; }
            if (m.message == WM_APP_DB) { drainResults(); continue; }
            if (m.hwnd == panel && (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN)) {
                // 表单等待期间屏蔽面板快捷键, 防重入
                continue;
            }
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (waitingHit_) { out = std::move(waitDone_); waitingHit_ = false; waitingId_ = 0; return true; }
        if ((LONG)(GetTickCount() - deadline) >= 0) { waitingId_ = 0; return false; }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 15, QS_ALLINPUT);
    }
}

void App::drainResults() {
    DbDone d;
    while (db.drainOne(d)) {
        if (d.reqId == waitingId_) { dbLog("drain HIT waiting req=%llu", (unsigned long long)d.reqId); waitDone_ = std::move(d); waitingHit_ = true; continue; }
        dbLog("drain apply req=%llu ok=%d", (unsigned long long)d.reqId, (int)d.out.snap.ok());
        uiRevision = d.revision;
        if (!d.out.snap.ok()) {
            const Error& e = d.out.snap.error();
            if (e.code == kNeedConfirm) {
                wchar_t q[160];
                if (d.out.note == "complete")
                    swprintf(q, 160, L"该任务还有 %hs 个未完成步骤，将一并完成。继续？", e.message.c_str());
                else
                    swprintf(q, 160, L"重开将同时重开 %hs 个已完成步骤。继续？", e.message.c_str());
                if (MessageBoxW(panel, q, L"拾边清单", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                    std::string tid = e.field; int64_t exp = d.revision;
                    bool target = (d.out.note == "complete");
                    postFire([tid, target, exp, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
                        (void)exp;
                        Services svc(st, *ids, *clk);
                        std::vector<TaskRow> group;
                        if (auto pre = st.loadSnapshot(); pre.ok()) {
                            if (const TaskRow* t = pre->findTask(tid)) {
                                std::string rootId = t->isRoot() ? t->id : *t->parentId;
                                for (auto& x : pre->tasks)
                                    if (x.id == rootId || (x.parentId && *x.parentId == rootId && !x.removed()))
                                        group.push_back(x);
                            }
                        }
                        int impact = 0; std::string note = target ? "complete" : "reopen";
                        auto r = svc.setCompleted(tid, target, true, impact);
                        CmdOutcome out(std::move(r), note);
                        out.group = std::move(group);
                        return out;
                    });
                }
            } else {
                showError(e);
            }
            continue;
        }
        applyCommitted(*d.out.snap);
        if (d.out.snap.ok() && (d.out.note == "complete" || d.out.note == "reopen")
            && !d.out.group.empty()) {
            dbLog("undo cache set n=%d", (int)d.out.group.size());
            undoGroup = d.out.group;          // 5 秒精确撤销窗口 (规格 7.1)
            undoDeadline = GetTickCount() + 5000;
        }
    }
}

int App::runMessageLoop() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_APP_REOPEN) { expand(); continue; }
        if (msg.message == WM_APP_DB) { drainResults(); continue; }
        // 快捷键统一处理: 焦点可能在面板本身或列表框子窗口
        if ((msg.hwnd == panel || msg.hwnd == listBox || msg.hwnd == searchBox) &&
            (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN)) {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
            if (msg.wParam == 'N' && ctrl && shift) { newList(); continue; }
            if (msg.wParam == 'N' && ctrl) { newTask(std::nullopt); continue; }
            if (msg.wParam == 'Z' && ctrl) { undoToggle(); continue; }
            if (msg.wParam == 'F' && ctrl) {
                searchActive = true;
                ShowWindow(searchBox, SW_SHOW); SetWindowTextW(searchBox, L"");
                setSearchText(L""); SetFocus(searchBox);
                InvalidateRect(panel, nullptr, TRUE);
                continue;
            }
            if (msg.wParam == VK_F2 && !ctrl) { renameActiveList(); continue; }
            if (msg.wParam == VK_ESCAPE) {
                if (searchActive) {   // Esc 先退出搜索浮层, 再收起 (规格 6.4)
                    searchActive = false; ShowWindow(searchBox, SW_HIDE);
                    setSearchText(L""); InvalidateRect(panel, nullptr, TRUE);
                    SetFocus(listBox);
                    continue;
                }
                if (!collapsed) { collapse(); continue; }
            }
            if (msg.hwnd == listBox && alt) {
                if (msg.wParam == VK_UP) { nudge(-1); continue; }
                if (msg.wParam == VK_DOWN) { nudge(+1); continue; }
            }
            if (msg.hwnd == listBox && msg.message == WM_KEYDOWN) {
                int cur = (int)SendMessageW(listBox, LB_GETCURSEL, 0, 0);
                if (msg.wParam == VK_SPACE && cur >= 0) { toggleRowAt(cur); continue; }
                if (msg.wParam == VK_RETURN && cur >= 0) { editTaskAt(cur); continue; }
                if (msg.wParam == VK_DELETE && cur >= 0) { deleteRowAt(cur); continue; }
            }
        }
        if (!IsDialogMessageW(panel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return (int)msg.wParam;
}

void App::shutdown() {
    // 退出协议 (规格 §5): 停止新写入 -> 等队列完成 -> 关库 -> 清托盘
    DWORD deadline = GetTickCount() + 3000;
    while (!db.idle() && (LONG)(GetTickCount() - deadline) < 0) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
        drainResults();
        Sleep(5);
    }
    db.stop();
    // worker 已 join, 主线程独占 Store: 落盘窗口偏好
    writePrefsDirect();
    store.close();
    tray.unregister();
    instance.release();
    if (fTitle) { DeleteObject(fTitle); DeleteObject(fBody); DeleteObject(fMeta); DeleteObject(fGlyph); fTitle = nullptr; }
    CoUninitialize();
}

// ================= 数据刷新 =================

std::vector<const TaskRow*> App::allTaskPtrs() const {
    std::vector<const TaskRow*> v;
    v.reserve(snap.tasks.size());
    for (auto& t : snap.tasks) v.push_back(&t);
    return v;
}

void App::rebuildRows() {
    int topIdx = (int)SendMessageW(listBox, LB_GETTOPINDEX, 0, 0);
    rows.clear();
#ifdef ET_DEBUG
    std::vector<int> dbgIdx; dbgIdx.resize(64, -999);
#endif
    const ListRow* list = activeList();
    if (list) {
        auto all = allTaskPtrs();
        for (auto* r : orderedPendingRoots(*list, all)) {
            bool rootHit = searchHit(r->title);
            std::vector<const TaskRow*> st;
            for (auto* c : childrenOf(r->id, all))
                if (!c->removed()) st.push_back(c);
            bool anyStep = false;
            for (auto* c : st) if (searchHit(c->title)) anyStep = true;
            if (!rootHit && !anyStep) continue;   // 搜索过滤 (临时, 小条不受影响)
            rows.push_back({0, r->id});
            for (auto* c : st)
                if (rootHit || searchHit(c->title)) rows.push_back({1, c->id});
        }
        if (showDone) {
            for (auto* r : orderedDoneRoots(*list, all))
                if (searchHit(r->title)) rows.push_back({2, r->id});
        }
    }
    SendMessageW(listBox, LB_RESETCONTENT, 0, 0);
#ifdef ET_DEBUG
    dbgIdx.resize(rows.size(), -999);
#endif
    for (size_t i = 0; i < rows.size(); i++) {
        int idx = (int)SendMessageW(listBox, LB_INSERTSTRING, (WPARAM)-1, (LPARAM)L"");
        SendMessageW(listBox, LB_SETITEMDATA, idx, (LPARAM)i);
        SendMessageW(listBox, LB_SETITEMHEIGHT, idx, (LPARAM)rowHeightPx(rows[i]));
#ifdef ET_DEBUG
        dbgIdx[i] = idx;
        { std::FILE* df = std::fopen((store.path() + ".rebuild.log").c_str(), "a");
          wchar_t clsBuf[64] = {0}; GetClassNameW(listBox, clsBuf, 64);
          RECT lr{}; GetWindowRect(listBox, &lr);
          std::string clsA; for (wchar_t c : std::wstring(clsBuf)) clsA += (char)c;
          if (df) { std::fprintf(df, "  i=%zu idx=%d cntAfter=%lld cls=%s rect=%dx%d\n", i, idx,
              (long long)SendMessageW(listBox, LB_GETCOUNT, 0, 0), clsA.c_str(),
              lr.right - lr.left, lr.bottom - lr.top); std::fclose(df); } }
#endif
    }
    if (selRow >= (int)rows.size()) selRow = -1;
    SendMessageW(listBox, LB_SETTOPINDEX, topIdx < (int)rows.size() ? topIdx : 0, 0);
    InvalidateRect(listBox, nullptr, TRUE);
    InvalidateRect(panel, nullptr, FALSE);
    InvalidateRect(strip, nullptr, FALSE);
#ifdef ET_DEBUG
    { std::FILE* df = std::fopen((store.path() + ".rebuild.log").c_str(), "a");
      if (df) { std::fprintf(df, "activeListId=%s list=%p snapTasks=%zu rows=%zu lbCount=%lld lbHandle=%p isWin=%d\n",
          activeListId.c_str(), (void*)activeList(), snap.tasks.size(), rows.size(),
          (long long)SendMessageW(listBox, LB_GETCOUNT, 0, 0), (void*)listBox, (int)IsWindow(listBox));
        if (!dbgIdx.empty()) std::fprintf(df, "   insert0=%d\n", dbgIdx[0]);
        std::fclose(df); } }
#endif
}

void App::refresh() {
    // UI 只读本地已提交快照; 需要重载时通过 worker 命令取回
    activeListId = resolveActiveList(snap, snap.pref("activeListId"));
    privacy = snap.pref("privacy") == "1";
    rebuildRows();
}

bool App::apply(const Result<DbSnapshot>& r, const char* what) {
    // 保留给同步路径 (init); worker 结果走 drainResults
    if (r.ok()) { applyCommitted(*r); return true; }
    if (r.error().code != kNeedConfirm) showError(r.error());
    (void)what;
    return false;
}

void App::showError(const Error& e) {
    MessageBoxW(panel, u8to16(e.message).c_str(), L"拾边清单", MB_OK | MB_ICONWARNING);
}

// ================= 布局与绘制 =================

void App::positionPanel() {
    RECT work = workAreaFor(panel);
    int w = D(panelWDip), h = D(panelHDip);
    int x = work.right - w - D(panelXDip);
    int y = work.top + D(panelYDip);
    // 限制在工作区内
    if (y + h > work.bottom) y = work.bottom - h;
    if (y < work.top) y = work.top;
    SetWindowPos(panel, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    HRGN rg = CreateRoundRectRgn(0, 0, w + 1, h + 1, D(14), D(14));
    SetWindowRgn(panel, rg, TRUE);
}

void App::positionStrip() {
    RECT work = workAreaFor(strip);
    int w = D(168), h = D(48);
    int x = work.right - w;
    int y = work.top + (int)lround(stripRatio * std::max<long>(1, work.bottom - work.top - h));
    SetWindowPos(strip, stripTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 x, y, w, h, SWP_NOACTIVATE);
    HRGN rg = CreateRoundRectRgn(0, 0, w + 1, h + 1, D(10), D(10));
    SetWindowRgn(strip, rg, TRUE);
}

void App::saveWindowPrefs() {
    // 非退出路径: 作为 worker 命令异步落盘
    double ratio = stripRatio; int wd = panelWDip, hd = panelHDip;
    bool top = stripTopmost, priv = privacy;
    postFire([ratio, wd, hd, top, priv](Store& st, int64_t) -> CmdOutcome {
        char buf[32]; std::snprintf(buf, sizeof buf, "%.4f", ratio);
        st.setPref("strip.ratio", buf);
        st.setPref("window.widthDip", std::to_string(wd));
        st.setPref("window.heightDip", std::to_string(hd));
        st.setPref("strip.topmost", top ? "1" : "0");
        st.setPref("privacy", priv ? "1" : "0");
        st.setPref("window.side", "right");
        return CmdOutcome(st.loadSnapshot());
    });
}

void App::writePrefsDirect() {
    // 仅在 worker join 后调用 (退出路径)
    char buf[32]; std::snprintf(buf, sizeof buf, "%.4f", stripRatio);
    store.setPref("strip.ratio", buf);
    store.setPref("window.widthDip", std::to_string(panelWDip));
    store.setPref("window.heightDip", std::to_string(panelHDip));
    store.setPref("strip.topmost", stripTopmost ? "1" : "0");
    store.setPref("privacy", privacy ? "1" : "0");
    store.setPref("window.side", "right");
}

static void fillRectC(HDC dc, RECT rc, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &rc, b);
    DeleteObject(b);
}

void App::drawPanel(HDC dc, const RECT& cl) {
    zones.clear();
    setBkTransparent(dc);
    fillRectC(dc, cl, kBg);
    // 外框
    {
        HPEN p = CreatePen(PS_SOLID, 1, RGB(203, 213, 225));
        HPEN op = (HPEN)SelectObject(dc, p);
        HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockBrush(NULL_BRUSH));
        RoundRect(dc, cl.left, cl.top, cl.right, cl.bottom, D(14), D(14));
        SelectObject(dc, op); SelectObject(dc, ob);
        DeleteObject(p);
    }
    int W = cl.right - cl.left;
    int y = D(8);

    // ---- 头部 ----
    {
        HBRUSH b = CreateSolidBrush(kTeal);
        RECT logo{ D(14), y + D(3), D(14) + D(20), y + D(3) + D(20) };
        RoundRect(dc, logo.left, logo.top, logo.right, logo.bottom, D(6), D(6));
        DeleteObject(b);
        HPEN p = CreatePen(PS_SOLID, D(2), RGB(255, 255, 255));
        HPEN op = (HPEN)SelectObject(dc, p);
        POINT pts[3] = { {logo.left + D(4), logo.top + D(10)},
                         {logo.left + D(8), logo.top + D(14)},
                         {logo.left + D(16), logo.top + D(5)} };
        Polyline(dc, pts, 3);
        SelectObject(dc, op); DeleteObject(p);
        SelectObject(dc, fTitle);
        SetTextColor(dc, kInk);
        RECT tr{ logo.right + D(8), y, W - D(96), y + D(26) };
        drawEllipsis(dc, L"拾边清单", tr);
        // 右侧字形按钮
        struct G { const wchar_t* t; int id; };
        G gs[] = { {L"⋯", Z_MENU}, {L"—", Z_MIN}, {L"✕", Z_CLOSE} };
        int gx = W - D(14);
        for (int i = 2; i >= 0; i--) {
            RECT zr{ gx - D(28), y, gx, y + D(28) };
            zones.push_back({zr, gs[i].id});
            SelectObject(dc, fGlyph);
            SetTextColor(dc, i == 2 ? RGB(220, 38, 38) : kGray);
            RECT t = zr; InflateRect(&t, -D(4), -D(2));
            DrawTextW(dc, gs[i].t, -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            gx -= D(30);
        }
        y += D(34);
    }

    // ---- 清单标签栏 ----
    {
        RECT bar{ D(10), y, W - D(10), y + D(34) };
        fillRectC(dc, bar, RGB(241, 245, 249));
        int avail = bar.right - D(64) - bar.left;   // 预留 … 与 +
        int cx = bar.left + D(4);
        SelectObject(dc, fBody);
        std::vector<const ListRow*> sorted;
        for (auto& l : snap.lists) if (l.active()) sorted.push_back(&l);
        std::stable_sort(sorted.begin(), sorted.end(), [](const ListRow* a, const ListRow* b) {
            return a->position < b->position; });
        // 选中项优先占位, 其余按顺序填充剩余宽度 (规格 1.1: 溢出有入口)
        std::vector<int> widths(sorted.size(), 0);
        int used = 0;
        for (size_t i = 0; i < sorted.size(); i++) {
            if (sorted[i]->id != activeListId) continue;
            std::wstring n = u8to16(sorted[i]->name);
            SIZE sz; GetTextExtentPoint32W(dc, n.c_str(), (int)n.size(), &sz);
            widths[i] = (int)std::min<long>(sz.cx + D(20), avail);
            used = widths[i];
        }
        for (size_t i = 0; i < sorted.size(); i++) {
            if (widths[i] > 0) continue;
            std::wstring n = u8to16(sorted[i]->name);
            SIZE sz; GetTextExtentPoint32W(dc, n.c_str(), (int)n.size(), &sz);
            int wd = sz.cx + D(20);
            if (used + wd <= avail) { widths[i] = wd; used += wd; }
        }
        for (size_t i = 0; i < sorted.size(); i++) {
            bool sel = sorted[i]->id == activeListId;
            if (widths[i] <= 0) continue;
            RECT chip{ cx, bar.top + D(3), cx + widths[i], bar.bottom - D(3) };
            if (sel) {
                fillRectC(dc, chip, kCard);
                HPEN p = CreatePen(PS_SOLID, 1, kTeal);
                HPEN op = (HPEN)SelectObject(dc, p);
                HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockBrush(NULL_BRUSH));
                RoundRect(dc, chip.left, chip.top, chip.right, chip.bottom, D(12), D(12));
                SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(p);
                SetTextColor(dc, kTeal);
            } else {
                SetTextColor(dc, kInk);
            }
            RECT t = chip;
            DrawTextW(dc, u8to16(sorted[i]->name).c_str(), -1, &t,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            cx += widths[i] + D(4);
        }
        RECT more{ bar.right - D(60), bar.top + D(3), bar.right - D(32), bar.bottom - D(3) };
        zones.push_back({more, Z_MORE});
        SetTextColor(dc, kGray);
        DrawTextW(dc, L"…", -1, &more, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        RECT plus{ bar.right - D(30), bar.top + D(3), bar.right - D(2), bar.bottom - D(3) };
        zones.push_back({plus, Z_ADDLIST});
        SetTextColor(dc, kTeal);
        DrawTextW(dc, L"＋", -1, &plus, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        y += D(42);
    }

    // ---- 待办计数 + 排序标签 ----
    {
        int pending = 0, doneCnt = 0;
        const ListRow* list = activeList();
        if (list) {
            auto all = allTaskPtrs();
            pending = (int)orderedPendingRoots(*list, all).size();
            doneCnt = (int)orderedDoneRoots(*list, all).size();
        }
        SelectObject(dc, fBody);
        SetTextColor(dc, kInk);
        wchar_t buf[64];
        swprintf(buf, 64, L"待办 %d", pending);
        RECT lr{ D(16), y, W / 2, y + D(22) };
        DrawTextW(dc, buf, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        RECT rr{ W - D(110), y, W - D(16), y + D(22) };
        SetTextColor(dc, kGray);
        DrawTextW(dc, list ? u8to16(sortModeLabel(list->sortMode)).c_str() : L"", -1, &rr,
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (!searchActive) zones.push_back({rr, Z_SORT});
        y += D(26);
        HPEN p = CreatePen(PS_SOLID, 1, kLine);
        HPEN op = (HPEN)SelectObject(dc, p);
        MoveToEx(dc, D(14), y, nullptr); LineTo(dc, W - D(14), y);
        SelectObject(dc, op); DeleteObject(p);
        y += D(4);
    }

    // ---- 底部栏 ----
    {
        int bh = D(56);
        int by = cl.bottom - bh;
        int pending = 0, doneCnt = 0;
        const ListRow* list = activeList();
        if (list) {
            auto all = allTaskPtrs();
            doneCnt = (int)orderedDoneRoots(*list, all).size();
        }
        (void)pending;
        RECT dr{ D(16), by + D(10), D(16) + D(120), by + bh - D(10) };
        zones.push_back({dr, Z_DONE});
        SelectObject(dc, fBody);
        SetTextColor(dc, showDone ? kTeal : kGray);
        wchar_t buf[64];
        swprintf(buf, 64, L"已完成 %d%s", doneCnt, showDone ? L" ▴" : L" ▾");
        DrawTextW(dc, buf, -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        // 新建任务圆形按钮
        int d = D(44);
        RECT add{ W - D(16) - d, by + (bh - d) / 2, W - D(16), by + (bh + d) / 2 };
        zones.push_back({add, Z_ADDTASK});
        HBRUSH b = CreateSolidBrush(kTeal);
        HBRUSH ob = (HBRUSH)SelectObject(dc, b);
        HPEN p = CreatePen(PS_SOLID, 1, kTeal);
        HPEN op = (HPEN)SelectObject(dc, p);
        Ellipse(dc, add.left, add.top, add.right, add.bottom);
        SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(b); DeleteObject(p);
        SetTextColor(dc, RGB(255, 255, 255));
        SelectObject(dc, fGlyph);
        RECT t = add;
        DrawTextW(dc, L"＋", -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        // 列表区域 (搜索激活时首行让位给输入框)
        RECT listRc{ D(2), y, W - D(2), by - D(2) };
        if (searchActive) {
            MoveWindow(searchBox, D(8), y + D(2), W - D(16), D(26), TRUE);
            listRc.top += D(32);
        }
        MoveWindow(listBox, listRc.left, listRc.top,
                   listRc.right - listRc.left, listRc.bottom - listRc.top, TRUE);
    }
}

void App::hitZoneClick(int id) {
    switch (id) {
    case Z_MIN: collapse(); break;
    case Z_CLOSE:
        if (trayOk || collapsed) { collapse(); }
        else { collapse(); }
        break;
    case Z_MENU: { POINT pt{0, 0}; GetCursorPos(&pt); showMainMenu(pt); } break;
    case Z_ADDLIST: newList(); break;
    case Z_MORE: { POINT pt{0, 0}; GetCursorPos(&pt); showListMenu(pt); } break;
    case Z_ADDTASK: newTask(std::nullopt); break;
    case Z_DONE: showDone = !showDone; rebuildRows(); break;
    case Z_SORT: { POINT pt{0, 0}; GetCursorPos(&pt); sortMenu(pt); } break;
    }
}

// ---- 行绘制 ----

int App::rowHeightPx(const Row& r) const {
    return r.kind == 0 ? D(56) : D(30);
}

void App::drawRow(LPDRAWITEMSTRUCT dis) {
    if (dis->itemID < 0 || dis->itemID >= (int)rows.size()) return;
    HDC dc = dis->DI_HDC;
    const Row& row = rows[(size_t)dis->itemID];
    const TaskRow* t = snap.findTask(row.id);
    if (!t) return;
    RECT rc = dis->rcItem;
    int W = rc.right - rc.left;
    bool hot = (dis->itemState & ODS_SELECTED) != 0;
    setBkTransparent(dc);
    fillRectC(dc, rc, hot ? kTealBg : kCard);

    int cbSize = D(22);
    RECT cb{ rc.right - D(14) - cbSize, rc.top + (rc.bottom - rc.top - cbSize) / 2,
             rc.right - D(14), rc.top + (rc.bottom - rc.top + cbSize) / 2 };

    if (row.kind == 0) {
        // 主任务: 标题 + 元信息行
        SelectObject(dc, fTitle);
        SetTextColor(dc, kInk);
        RECT tr{ rc.left + D(16), rc.top + D(6), cb.left - D(10), rc.top + D(26) };
        drawEllipsis(dc, u8to16(t->title), tr);
        SelectObject(dc, fMeta);
        int mx = rc.left + D(16);
        auto all = allTaskPtrs();
        auto steps = childrenOf(t->id, all);
        auto ed = effectiveDue(*t, steps);
        if (ed) {
            bool fromStep = !t->dueAt || *ed < *t->dueAt;
            SetTextColor(dc, kOrange);
            std::wstring dt = formatDue(*ed) + (fromStep ? L"·下一步" : L"");
            RECT dr{ mx, rc.top + D(30), cb.left - D(10), rc.bottom - D(4) };
            DrawTextW(dc, dt.c_str(), -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            SIZE sz; GetTextExtentPoint32W(dc, dt.c_str(), (int)dt.size(), &sz);
            mx += sz.cx + D(12);
        }
        if (t->priority == 2) {
            SetTextColor(dc, kOrange);
            RECT pr{ mx, rc.top + D(30), mx + D(64), rc.bottom - D(4) };
            DrawTextW(dc, L"高优先级", -1, &pr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            mx += D(64);
        } else if (t->priority == 0) {
            SetTextColor(dc, kGray);
            RECT pr{ mx, rc.top + D(30), mx + D(64), rc.bottom - D(4) };
            DrawTextW(dc, L"低优先级", -1, &pr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            mx += D(64);
        }
        auto pg = computeProgress(steps);
        if (pg.valid()) {
            wchar_t buf[32];
            swprintf(buf, 32, L"%d / %d", pg.done, pg.total);
            SetTextColor(dc, kGray);
            RECT gr{ cb.left - D(70), rc.top + D(30), cb.left - D(10), rc.bottom - D(4) };
            DrawTextW(dc, buf, -1, &gr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        int state = t->done() ? 1 : (pg.valid() && pg.done > 0 ? 2 : 0);
        drawCheckbox(dc, cb, state);
    } else if (row.kind == 1) {
        // 步骤
        int indent = D(34);
        HPEN p = CreatePen(PS_SOLID, 1, RGB(203, 213, 225));
        HPEN op = (HPEN)SelectObject(dc, p);
        MoveToEx(dc, indent - D(12), rc.top, nullptr);
        LineTo(dc, indent - D(12), rc.bottom - D(10));
        MoveToEx(dc, indent - D(12), rc.bottom - D(10), nullptr);
        LineTo(dc, indent - D(4), rc.bottom - D(10));
        SelectObject(dc, op); DeleteObject(p);
        SelectObject(dc, fBody);
        SetTextColor(dc, t->done() ? kLight : kInk);
        RECT tr{ indent, rc.top + D(4), cb.left - D(10), rc.bottom - D(2) };
        drawEllipsis(dc, u8to16(t->title), tr);
        int cb2 = D(18);
        RECT c2{ cb.right - cb2, rc.top + (rc.bottom - rc.top - cb2) / 2, cb.right, rc.top + (rc.bottom - rc.top + cb2) / 2 };
        drawCheckbox(dc, c2, t->done() ? 1 : 0);
    } else {
        // 完成根
        fillRectC(dc, rc, kDoneBg);
        SelectObject(dc, fBody);
        SetTextColor(dc, kLight);
        RECT tr{ rc.left + D(16), rc.top + D(4), cb.left - D(10), rc.bottom - D(2) };
        std::wstring s = u8to16(t->title);
        SIZE sz; GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
        RECT lt{ tr.left, (rc.top + rc.bottom) / 2, tr.left + sz.cx, (rc.top + rc.bottom) / 2 + 1 };
        DrawTextW(dc, s.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        HPEN p = CreatePen(PS_SOLID, 1, kLight);
        HPEN op = (HPEN)SelectObject(dc, p);
        MoveToEx(dc, lt.left, (lt.top + lt.bottom) / 2, nullptr);
        LineTo(dc, lt.right, (lt.top + lt.bottom) / 2);
        SelectObject(dc, op); DeleteObject(p);
        drawCheckbox(dc, cb, 1);
    }
}

// ================= 交互 =================

void App::collapse() {
    collapsed = true;
    // 小条顶边锚定: 记录面板顶边比例
    RECT work = workAreaFor(strip), pr;
    GetWindowRect(panel, &pr);
    int h = D(48);
    stripRatio = std::min(1.0, std::max(0.0,
        (double)(pr.top - work.top) / std::max<long>(1, work.bottom - work.top - h)));
    positionStrip();
    ShowWindow(panel, SW_HIDE);
    ShowWindow(strip, SW_SHOWNOACTIVATE);
    InvalidateRect(strip, nullptr, TRUE);
    saveWindowPrefs();
}

void App::expand() {
    collapsed = false;
    refresh();
    positionPanel();
    ShowWindow(strip, SW_HIDE);
    ShowWindow(panel, SW_SHOWNOACTIVATE);
    SetForegroundWindow(panel);
    SetFocus(listBox);
    InvalidateRect(panel, nullptr, TRUE);
}

void App::toggleRowAt(int idx) {
    if (idx < 0 || idx >= (int)rows.size()) return;
    const Row& row = rows[(size_t)idx];
    const TaskRow* t = snap.findTask(row.id);
    if (!t) return;
    bool target = !t->done();
    std::string tid = t->id;
    // 提交给 worker: 需要确认时返回 kNeedConfirm, drainResults 弹确认框后重放
    postFire([tid, target, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        // 写前整组快照 (撤销用: 根+全部未删步骤)
        std::vector<TaskRow> group;
        if (auto pre = st.loadSnapshot(); pre.ok()) {
            if (const TaskRow* t = pre->findTask(tid)) {
                std::string rootId = t->isRoot() ? t->id : *t->parentId;
                for (auto& x : pre->tasks)
                    if (x.id == rootId || (x.parentId && *x.parentId == rootId && !x.removed()))
                        group.push_back(x);
            }
        }
        int impact = 0;
        auto r = svc.setCompleted(tid, target, false, impact);
        if (!r.ok() && r.error().code == kNeedConfirm) {
            Error e = r.error();
            e.field = tid;   // 携带 taskId 供确认后重放
            return CmdOutcome(Result<DbSnapshot>(e), target ? "complete" : "reopen");
        }
        CmdOutcome out(std::move(r), target ? "complete" : "reopen");
        out.group = std::move(group);
        return out;
    });
}

std::wstring App::submitWrite(const FormTarget& target, const Services::TaskForm& form) {
    struct Payload {
        FormTarget t; Services::TaskForm f;
        IdGenerator* ids; IClock* clk;
    };
    auto sp = std::make_shared<Payload>();
    sp->t = target; sp->f = form; sp->ids = &ids; sp->clk = &clock;
    uint64_t req = db.post([sp](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *sp->ids, *sp->clk);
        if (sp->t.edit) {
            auto r = svc.editTask(sp->t.taskId, sp->f);
            return CmdOutcome(std::move(r));
        }
        std::string nid;
        auto r = svc.addTask(sp->t.listId, sp->t.parentId, sp->f, nid);
        return CmdOutcome(std::move(r), nid);
    });
    dbLog("submitWrite posted req=%llu", (unsigned long long)req);
    DbDone d;
    if (!waitReq(req, 10000, d)) { dbLog("submitWrite TIMEOUT req=%llu", (unsigned long long)req); return L"保存超时，请检查磁盘/占用后重试"; }
    uiRevision = d.revision;
    if (d.out.snap.ok()) { applyCommitted(*d.out.snap); return std::wstring(); }
    return u8to16(d.out.snap.error().message);
}

std::wstring App::submitListWrite(const FormTarget& target, const std::wstring& nameW) {
    struct P { FormTarget t; std::string name8; IdGenerator* ids; IClock* clk; };
    auto sp = std::make_shared<P>();
    sp->t = target; sp->name8 = u16to8(nameW); sp->ids = &ids; sp->clk = &clock;
    uint64_t req = db.post([sp](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *sp->ids, *sp->clk);
        if (sp->t.listOp == FormTarget::CreateList) {
            auto r = svc.createList(sp->name8);
            return CmdOutcome(std::move(r));
        }
        if (sp->t.listOp == FormTarget::RenameList) {
            auto r = svc.renameList(sp->t.listIdForOp, sp->name8);
            return CmdOutcome(std::move(r));
        }
        return CmdOutcome(st.loadSnapshot());
    });
    DbDone d;
    if (!waitReq(req, 10000, d)) return L"操作超时";
    uiRevision = d.revision;
    if (d.out.snap.ok()) { applyCommitted(*d.out.snap); return std::wstring(); }
    return u8to16(d.out.snap.error().message);
}

void App::editTaskAt(int idx) {
    if (idx < 0 || idx >= (int)rows.size()) return;
    const TaskRow* t = snap.findTask(rows[(size_t)idx].id);
    if (!t) return;
    Services::TaskForm init{ t->title, t->notes, t->priority, t->dueAt, t->remindBeforeMin };
    bool isRoot = t->isRoot();
    FormTarget ft; ft.edit = true; ft.taskId = t->id; ft.listId = t->listId; ft.allowAddStep = isRoot;
    auto out = showTaskForm(this, panel, dpi, L"编辑任务", &init, ft);
    if (out.addStep) {
        Services::TaskForm sf;
        FormTarget st2; st2.edit = false; st2.listId = t->listId; st2.parentId = t->id;
        showTaskForm(this, panel, dpi, L"添加子任务", &sf, st2);
    }
}

void App::newTask(std::optional<std::string> parentId) {
    Services::TaskForm f;
    FormTarget ft; ft.edit = false; ft.listId = activeListId; ft.parentId = parentId;
    showTaskForm(this, panel, dpi, parentId ? L"添加子任务" : L"新建任务", &f, ft);
}

void App::newList() {
    std::wstring name; std::wstring err;
    FormTarget ft; ft.listOp = FormTarget::CreateList;
    showPrompt(this, panel, dpi, L"新建清单", L"清单名称 (1-30 字)", name, err, ft);
    if (!err.empty()) MessageBoxW(panel, err.c_str(), L"拾边清单", MB_OK | MB_ICONWARNING);
}

void App::renameActiveList() {
    const ListRow* l = activeList();
    if (!l) return;
    std::wstring name = u8to16(l->name);
    std::wstring err;
    FormTarget ft; ft.listOp = FormTarget::RenameList; ft.listIdForOp = l->id;
    showPrompt(this, panel, dpi, L"重命名清单", L"新名称 (1-30 字)", name, err, ft);
    if (!err.empty()) MessageBoxW(panel, err.c_str(), L"拾边清单", MB_OK | MB_ICONWARNING);
}

void App::selectListAsync(std::string listId) {
    postFire([listId, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        return CmdOutcome(svc.selectList(listId));
    });
}

void App::showListMenu(POINT pt) {
    HMENU menu = CreatePopupMenu();
    std::vector<std::string> ids2;
    for (auto& l : snap.lists) {
        if (!l.active()) continue;
        ids2.push_back(l.id);
    }
    std::stable_sort(ids2.begin(), ids2.end(), [&](const std::string& a, const std::string& b) {
        const ListRow* la = snap.findList(a), *lb = snap.findList(b);
        return la->position < lb->position; });
    int cmd = 0;
    for (auto& id : ids2) {
        const ListRow* l = snap.findList(id);
        std::wstring n = u8to16(l->name);
        InsertMenuW(menu, cmd, MF_BYPOSITION | MF_STRING |
                      ((id == activeListId) ? MF_CHECKED : 0), 1000 + cmd, n.c_str());
        cmd++;
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 2001, L"新建清单…");
    AppendMenuW(menu, MF_STRING, 2002, L"管理清单…");
    AppendMenuW(menu, MF_STRING, 2003, L"回收站…");
    SetForegroundWindow(panel);
    int sel = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY,
                                  pt.x, pt.y, 0, panel, nullptr);
    DestroyMenu(menu);
    if (sel >= 1000 && sel - 1000 < (int)ids2.size())
        selectListAsync(ids2[(size_t)(sel - 1000)]);
    else if (sel == 2001) newList();
    else if (sel == 2002) manageLists();
    else if (sel == 2003) trashDialog();
}

void App::showMainMenu(POINT pt) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 3001, L"重命名当前清单…");
    AppendMenuW(menu, MF_STRING, 3002, privacy ? L"隐私模式: 开" : L"隐私模式: 关");
    AppendMenuW(menu, MF_STRING, 3003, L"重置窗口位置");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 3005, L"回收站…");
    AppendMenuW(menu, MF_STRING, 3006, L"管理清单…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 3004, L"完全退出");
    SetForegroundWindow(panel);
    int sel = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY,
                                  pt.x, pt.y, 0, panel, nullptr);
    DestroyMenu(menu);
    switch (sel) {
    case 3001: renameActiveList(); break;
    case 3002: {
        privacy = !privacy;
        saveWindowPrefs();
        InvalidateRect(strip, nullptr, TRUE);
    } break;
    case 3003: {
        panelXDip = 12; panelYDip = 48; stripRatio = 0.09;
        positionPanel(); positionStrip(); saveWindowPrefs();
    } break;
    case 3005: trashDialog(); break;
    case 3006: manageLists(); break;
    case 3004: doExit(true); break;
    }
}

void App::doExit(bool) {
    exiting = true;
    DestroyWindow(panel);   // shutdown() 负责排空与落盘
}

void App::onTray(LPARAM lp) {
    UINT ev = (UINT)LOWORD(lp);
    switch (ev) {
    case WM_LBUTTONUP:
        if (collapsed) expand();
        else collapse();
        break;
    case WM_RBUTTONUP: {
        POINT pt; GetCursorPos(&pt);
        showMainMenu(pt);
    } break;
    }
}

// ================= 窗口过程 =================

LRESULT App::onPanel(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_APP_DB:
        drainResults();
        return 0;
    case WM_COMMAND:
        if (LOWORD(w) == 101 && HIWORD(w) == EN_CHANGE) {
            dbLog("search EN_CHANGE");
            std::wstring v((size_t)GetWindowTextLengthW(searchBox), L'\0');
            GetWindowTextW(searchBox, v.data(), (int)v.size() + 1);
            setSearchText(v);
            return 0;
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT cl; GetClientRect(h, &cl);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, cl.right, cl.bottom);
        HBITMAP ob = (HBITMAP)SelectObject(mem, bmp);
        drawPanel(mem, cl);
        BitBlt(dc, 0, 0, cl.right, cl.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, ob); DeleteObject(bmp); DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        for (auto& z : zones)
            if (PtInRect(&z.px, pt)) { hitZoneClick(z.id); return 0; }
        return 0;
    }
    case WM_NCHITTEST: {
        LRESULT r = DefWindowProcW(h, m, w, l);
        if (r != HTCLIENT) return r;
        POINT pt{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(h, &pt);
        if (pt.y < D(40)) {
            for (auto& z : zones)
                if (z.id >= Z_MENU && PtInRect(&z.px, pt)) return HTCLIENT;
            return HTCAPTION;
        }
        return HTCLIENT;
    }
    case WM_MEASUREITEM: {
        LPMEASUREITEMSTRUCT ms = (LPMEASUREITEMSTRUCT)l;
        if (ms->itemID >= 0 && ms->itemID < (int)rows.size())
            ms->itemHeight = rowHeightPx(rows[(size_t)ms->itemID]);
        return TRUE;
    }
    case WM_DRAWITEM:
        drawRow((LPDRAWITEMSTRUCT)l);
        return TRUE;
    case WM_CTLCOLORLISTBOX:
        SetBkColor((HDC)w, kCard);
        return (LRESULT)GetStockBrush(WHITE_BRUSH);
    case WM_CLOSE:
        collapse();   // × 隐藏到托盘/小条, 不退出 (规格 6.1)
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_DPICHANGED: {
        dpi = HIWORD(w);
        ensureFonts();
        RECT* sug = (RECT*)l;
        panelWDip = px2dip(sug->right - sug->left, dpi);
        panelHDip = px2dip(sug->bottom - sug->top, dpi);
        positionPanel();
        positionStrip();
        SendMessageW(listBox, LB_RESETCONTENT, 0, 0);
        rebuildRows();
        return 0;
    }
    case Tray::kMsg:
        onTray(l);
        return 0;
    case WM_APP_REOPEN:
        expand();
        return 0;
    default:
        if (taskbarCreatedMsg && m == taskbarCreatedMsg) {
            // Explorer 重启后重新注册 (规格 6.1)
            HICON ico = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                          GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
            tray.unregister();
            trayOk = tray.registerIcon(panel, ico, L"拾边清单 — 单击唤回");
            if (!trayOk && collapsed) expand();
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }
}

LRESULT App::onStrip(HWND h, UINT m, WPARAM w, LPARAM l) {
    static bool dragging = false, moved = false;
    static POINT lastPt{};
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT cl; GetClientRect(h, &cl);
        setBkTransparent(dc);
        fillRectC(dc, cl, kCard);
        {
            HPEN p = CreatePen(PS_SOLID, 1, RGB(203, 213, 225));
            HPEN op = (HPEN)SelectObject(dc, p);
            HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockBrush(NULL_BRUSH));
            RoundRect(dc, cl.left, cl.top, cl.right, cl.bottom, D(10), D(10));
            SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(p);
        }
        // 橙色左条
        fillRectC(dc, RECT{ cl.left + D(6), cl.top + D(8), cl.left + D(10), cl.bottom - D(8) }, kOrange);
        auto m2 = buildStrip(snap, activeListId, privacy);
        SelectObject(dc, fBody);
        SetTextColor(dc, kInk);
        RECT tr{ cl.left + D(16), cl.top + D(6), cl.right - D(24), cl.top + D(24) };
        RECT mr{ cl.left + D(16), cl.top + D(24), cl.right - D(24), cl.bottom - D(4) };
        if (m2.state == StripModel::State::HasTask) {
            drawEllipsis(dc, privacy ? L"待办任务" : u8to16(m2.title), tr);
            std::wstring second;
            if (m2.dueAt) second += formatDue(*m2.dueAt);
            if (m2.dueFromStep && m2.dueAt) second += L"·下一步";
            if (m2.progress.valid()) {
                if (!second.empty()) second += L"  ";
                wchar_t pb[32];
                swprintf(pb, 32, L"%d / %d", m2.progress.done, m2.progress.total);
                second += pb;
            }
            SetTextColor(dc, m2.dueAt ? kOrange : kGray);
            drawEllipsis(dc, second, mr);
        } else if (m2.otherPendingCount > 0) {
            drawEllipsis(dc, L"本清单已清空", tr);
            wchar_t buf[64];
            swprintf(buf, 64, L"其他清单还有 %d 项", m2.otherPendingCount);
            SetTextColor(dc, kGray);
            drawEllipsis(dc, buf, mr);
        } else {
            drawEllipsis(dc, L"本清单已清空", tr);
            SetTextColor(dc, kGray);
            drawEllipsis(dc, L"全部完成", mr);
        }
        SetTextColor(dc, kLight);
        RECT ch{ cl.right - D(22), cl.top, cl.right - D(4), cl.bottom };
        DrawTextW(dc, L"‹", -1, &ch, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN:
        dragging = true; moved = false; lastPt = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        SetCapture(h);
        return 0;
    case WM_MOUSEMOVE: {
        if (!dragging) return 0;
        POINT cur{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        if (!moved && abs(cur.x - lastPt.x) + abs(cur.y - lastPt.y) < D(6)) return 0;
        moved = true;
        RECT wr; GetWindowRect(h, &wr);
        POINT dp{ cur.x - lastPt.x, cur.y - lastPt.y };
        SetWindowPos(h, nullptr, wr.left + dp.x, wr.top + dp.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (!dragging) return 0;
        dragging = false;
        ReleaseCapture();
        if (!moved) { expand(); return 0; }
        // 越过阈值: 只保存高度比例 (规格 6.1)
        RECT work = workAreaFor(h), wr;
        GetWindowRect(h, &wr);
        int sh = wr.bottom - wr.top;
        stripRatio = std::min(1.0, std::max(0.0,
            (double)(wr.top - work.top) / std::max<long>(1, work.bottom - work.top - sh)));
        positionStrip();
        saveWindowPrefs();
        return 0;
    }
    case WM_RBUTTONUP: {
        POINT pt; GetCursorPos(&pt);
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, 4001, L"展开清单");
        AppendMenuW(menu, MF_STRING, 4002, stripTopmost ? L"小条置顶: 开" : L"小条置顶: 关");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, 4004, L"完全退出");
        int sel = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, h, nullptr);
        DestroyMenu(menu);
        if (sel == 4001) expand();
        else if (sel == 4002) { stripTopmost = !stripTopmost; positionStrip(); saveWindowPrefs(); }
        else if (sel == 4004) doExit(true);
        return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_RETURN || w == VK_SPACE) { expand(); return 0; }
        return 0;
    case Tray::kMsg: onTray(l); return 0;
    default:
        if (taskbarCreatedMsg && m == taskbarCreatedMsg) return 0;
        return DefWindowProcW(h, m, w, l);
    }
}

LRESULT CALLBACK App::ListProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_CONTEXTMENU) {   // 行右键: 编辑/子任务/移动/删除
        POINT sp{ (SHORT)LOWORD(l), (SHORT)HIWORD(l) };
        if (l == -1 || (LONG)l == -1) GetCursorPos(&sp);
        POINT cp = sp; ScreenToClient(h, &cp);
        int idx = (int)SendMessageW(h, LB_ITEMFROMPOINT, 0, MAKELPARAM(GET_X_LPARAM(cp.x), GET_Y_LPARAM(cp.y)));
        if (idx >= 0 && HIWORD(idx) == 0) { self->taskMenuAt(LOWORD(idx), sp); return 0; }
        return 0;
    }
    App* a = App::self;
    switch (m) {
    case WM_NOTIFY: {
        LPNMHDR nh = (LPNMHDR)l;
        if (nh->code == TTN_NEEDTEXTW) {
            LPNMTTDISPINFOW di = (LPNMTTDISPINFOW)l;
            static std::wstring buf;
            POINT pt; GetCursorPos(&pt); ScreenToClient(h, &pt);
            DWORD hit = (DWORD)SendMessageW(h, LB_ITEMFROMPOINT, 0, MAKELPARAM(pt.x, pt.y));
            int idx = GET_INDEX(hit);
            const TaskRow* t = (idx >= 0 && idx < (int)a->rows.size())
                                  ? a->snap.findTask(a->rows[(size_t)idx].id) : nullptr;
            buf = (t && !a->privacy) ? u8to16(t->title) : (a->privacy ? L"隐私模式" : L"");
            di->lpszText = buf.data();
            return 0;
        }
        return DefSubclassProc(h, m, w, l);
    }
    case WM_LBUTTONDOWN: {
        DWORD hit = (DWORD)SendMessageW(h, LB_ITEMFROMPOINT, 0, MAKELPARAM(GET_X_LPARAM(l), GET_Y_LPARAM(l)));
        int idx = GET_INDEX(hit);
        if (GET_HITTESTCODE(hit) == LBHT_NOWHERE) return DefSubclassProc(h, m, w, l);
        RECT rc; SendMessageW(h, LB_GETITEMRECT, idx, (LPARAM)&rc);
        RECT cl; GetClientRect(h, &cl);
        int cbx = cl.right - D(48);
        if (GET_X_LPARAM(l) >= cbx) { a->toggleRowAt(idx); return 0; }
        return DefSubclassProc(h, m, w, l);
    }
    case WM_LBUTTONDBLCLK: {
        DWORD hit = (DWORD)SendMessageW(h, LB_ITEMFROMPOINT, 0, MAKELPARAM(GET_X_LPARAM(l), GET_Y_LPARAM(l)));
        int idx = GET_INDEX(hit);
        a->editTaskAt(idx);
        return 0;
    }
    case WM_MOUSEMOVE: {
        // 悬停显示全名 (tooltip 简化: 标题两行截断, 悬停读全名)
        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, h, 0 };
        TrackMouseEvent(&tme);
        return DefSubclassProc(h, m, w, l);
    }
    default:
        return DefSubclassProc(h, m, w, l);
    }
}

}  // namespace et
