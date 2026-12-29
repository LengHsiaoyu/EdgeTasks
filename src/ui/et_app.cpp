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
#include <initializer_list>
#include <memory>
#include <utility>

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

// ---- 原浅色色值保留供对照 ----
#if 0
// static const COLORREF kBg = RGB(247, 249, 250);
static const COLORREF kBg      = RGB(245, 248, 247);
static const COLORREF kCard    = RGB(255, 255, 255);
// static const COLORREF kTeal = RGB(15, 118, 110);
static const COLORREF kTeal    = RGB(17, 90, 73);
static const COLORREF kTealBg  = RGB(222, 241, 234);
static const COLORREF kOrange  = RGB(155, 66, 20);
static const COLORREF kInk     = RGB(25, 40, 37);
static const COLORREF kGray    = RGB(81, 103, 97);
static const COLORREF kLight   = RGB(131, 154, 146);
static const COLORREF kLine    = RGB(219, 229, 224);
static const COLORREF kDoneBg  = RGB(237, 243, 241);
static const COLORREF kHover   = RGB(230, 238, 235);
#endif
static const UiColors& panelColors() { return uiColors(App::self && App::self->darkTheme); }
#define kBg (panelColors().bg)
#define kCard (panelColors().card)
#define kTeal (panelColors().primary)
#define kTealBg (panelColors().selected)
#define kOrange (panelColors().warning)
#define kInk (panelColors().ink)
#define kGray (panelColors().muted)
#define kLight (panelColors().strongBorder)
#define kLine (panelColors().border)
#define kDoneBg (panelColors().soft)
#define kHover (panelColors().hover)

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

static void shape(HDC dc, RECT rc, int radius, COLORREF fill, COLORREF edge) {
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, edge);
    if (brush && pen) roundRectF(dc, rc, radius, brush, pen);
    if (brush) DeleteObject(brush);
    if (pen) DeleteObject(pen);
}

static void drawCheckbox(HDC dc, RECT box, int state) {  // 0未选 1已选 2半选
    if (state == 0) {
        // roundRectF(..., CreatePen(..., kLight)): 旧代码每次重绘泄漏画笔。
        shape(dc, box, D(8), kCard, kLight);
    } else {
        // roundRectF(..., CreateSolidBrush(kTeal), CreatePen(...)): 旧代码未释放 GDI 对象。
        shape(dc, box, D(8), kTeal, kTeal);
        int w = box.right - box.left, h = box.bottom - box.top;
        int cx = box.left + w / 2, cy = box.top + h / 2;
        HPEN pen = CreatePen(PS_SOLID, D(2), panelColors().primaryInk);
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

static void makeFont(HFONT* f, int dpi, int dipHeight, int weight, const wchar_t* face = L"Microsoft YaHei UI") {
    LOGFONTW lf{};
    // lf.lfHeight = -MulDiv(dipHeight, App::self->dpi, 96);
    lf.lfHeight = -MulDiv(dipHeight, dpi, 96);
    lf.lfWeight = weight;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, face);
    *f = CreateFontIndirectW(&lf);
}

void App::ensureFonts() {
    // 旧字号为 15/14/12/16；新层级单独给当前清单 22 DIP 标题。
    releaseFonts();
    makeFont(&fTitle, dpi, 15, FW_SEMIBOLD);
    makeFont(&fBody, dpi, 14, FW_NORMAL);
    makeFont(&fMeta, dpi, 12, FW_NORMAL);
    makeFont(&fGlyph, dpi, 16, FW_NORMAL);
    makeFont(&fHeading, dpi, 22, FW_BOLD);
    if (searchBox) SendMessageW(searchBox, WM_SETFONT, (WPARAM)fBody, TRUE);
}

void App::releaseFonts() {
    // if (fTitle) { DeleteObject(fTitle); DeleteObject(fBody); DeleteObject(fMeta); DeleteObject(fGlyph); }
    for (auto* font : {&fTitle, &fBody, &fMeta, &fGlyph, &fHeading}) {
        if (*font) DeleteObject(*font);
        *font = nullptr;
    }
}

void App::refreshUiScale() {
    if (monitorDpi==dpi) return;
    dpi=monitorDpi;
    ensureFonts();
    zones.clear();
    panelHover={-1,-1};
    if (tip) SendMessageW(tip,TTM_SETMAXTIPWIDTH,0,D(320));
    if (panel) positionPanel();
    if (strip) positionStrip();
    if (listBox) rebuildRows();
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
    closeMode = parseCloseMode(snap.pref("close.mode"));
    loadAppearancePrefs();
    {
        std::string r = snap.pref("strip.ratio");
        if (!r.empty()) stripRatio = std::min(1.0, std::max(0.0, atof(r.c_str())));
        std::string side = snap.pref("window.side");
        stripTopmost = snap.pref("strip.topmost") != "0";
        std::string w = snap.pref("window.widthDip"), h = snap.pref("window.heightDip");
        if (!w.empty()) panelWDip = atoi(w.c_str());
        if (!h.empty()) panelHDip = atoi(h.c_str());
        const auto loadDimension=[&](const char* key,int& field,int min,int max) {
            auto v=snap.pref(key);
            if (!v.empty()) field=std::clamp(atoi(v.c_str()),min,max);
        };
        loadDimension("window.rightDip",panelXDip,0,5000);
        loadDimension("window.topDip",panelYDip,0,5000);
        loadDimension("strip.widthDip",stripWDip,148,10000);
        loadDimension("strip.heightDip",stripHDip,48,10000);
        (void)side;
    }
    monitorDpi = dpiFor(nullptr);
    // loadZoomPreference();  // 界面改为拖动尺寸，字号跟随系统 DPI。
    dpi=monitorDpi;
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
                              WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPSIBLINGS |
                              LBS_OWNERDRAWVARIABLE | LBS_NOINTEGRALHEIGHT | LBS_NOTIFY | LBS_HASSTRINGS,
                              0, 0, 10, 10, panel, (HMENU)100, hi, nullptr);
    SetWindowSubclass(listBox, ListProc, 1, 0);
    searchBox = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | ES_AUTOHSCROLL | WS_TABSTOP | WS_CLIPSIBLINGS,
        0, 0, 10, 10, panel, (HMENU)101, hi, nullptr);
    SendMessageW(searchBox, WM_SETFONT, (WPARAM)fBody, TRUE);
    SendMessageW(searchBox, EM_SETCUEBANNER, FALSE, (LPARAM)L"搜索当前清单的任务标题");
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
        // ti.lpszText = (LPWSTR)L""; 旧代码从不触发动态标题回调。
        ti.lpszText = LPSTR_TEXTCALLBACKW;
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
    // db.start(&store, &ids, panel);  // 旧版不做回收站定期维护。
    db.start(&store, &ids, panel, &clock);
    ShowWindow(panel, SW_SHOWNORMAL);
    UpdateWindow(panel);
    SetFocus(listBox);
    return true;
}

void App::postFire(DbCmd fn) { db.post(std::move(fn)); }

static void redrawAppearance(HWND panel, HWND strip);

void App::applyCommitted(const DbSnapshot& s) {
    // 旧逐项配色不再通过数据库快照应用。
    snap = s;
    auto previous = std::exchange(activeListId, resolveActiveList(snap, snap.pref("activeListId")));
    privacy = snap.pref("privacy") == "1";
    if (previous != activeListId && searchActive) setSearchActive(false);
    if (listBox && IsWindow(listBox)) rebuildRows();
    else if (panel) InvalidateRect(panel, nullptr, FALSE);
}

bool App::waitReq(uint64_t reqId, DWORD ms, DbDone& out) {
    // 泵消息直到 reqId 的结果到达 (drainResults 会拦截等待中的 id)
    ULONGLONG deadline = GetTickCount64() + ms;
    waitingId_ = reqId; waitingHit_ = false;
    for (;;) {
        // WM_APP_DB 只是唤醒提示；丢失时仍要读取完成队列。
        drainResults();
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
        if (ms != INFINITE && GetTickCount64() >= deadline) { waitingId_ = 0; return false; }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 15, QS_ALLINPUT);
    }
}

void App::drainResults() {
    if (draining_) return;  // MessageBox 的嵌套消息循环可能再次分发 WM_APP_DB。
    struct DrainGuard { bool& flag; ~DrainGuard() { flag = false; } } guard{draining_};
    draining_ = true;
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
                if (!exiting && showThemedChoice(panel,dpi,darkTheme,L"确认批量修改",q,L"继续") == 1)
                    db.postToggle(e.field, d.out.note == "complete", clock, d.revision);
            } else if (e.code != "undo.empty") {
                showError(e);
            }
            continue;
        }
        applyCommitted(*d.out.snap);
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
            // 文本控件保留原生撤销，不应撤销任务勾选。
            if (msg.wParam == 'Z' && ctrl && msg.hwnd != searchBox) { undoToggle(); continue; }
            if (msg.wParam == 'F' && ctrl) { setSearchActive(true); continue; }
            if (msg.wParam == VK_TAB && ctrl) { cycleLists(shift ? -1 : 1); continue; }
            if (msg.wParam == 'L' && ctrl && !alt) { showListDropdown(); continue; }
            if (msg.wParam == VK_F2 && !ctrl && msg.hwnd != searchBox) {
                int cur = (int)SendMessageW(listBox, LB_GETCURSEL, 0, 0);
                if (msg.hwnd == listBox && cur >= 0) editTaskAt(cur);
                else renameActiveList();
                continue;
            }
            if (msg.wParam == VK_ESCAPE) {
                if (searchActive) {   // Esc 先退出搜索浮层, 再收起 (规格 6.4)
                    setSearchActive(false);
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
                if (!ctrl && !alt && (msg.wParam == VK_LEFT || msg.wParam == VK_RIGHT) &&
                    toggleStepsAt(cur, msg.wParam == VK_RIGHT)) continue;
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
    releaseFonts();
    CoUninitialize();
}

// ================= 数据刷新 =================

std::vector<const TaskRow*> App::allTaskPtrs() const {
    std::vector<const TaskRow*> v;
    v.reserve(snap.tasks.size());
    for (auto& t : snap.tasks) v.push_back(&t);
    return v;
}

static void refreshRowHover(App& app, HWND listBox);

void App::rebuildRows() {
    rowHover = {};
    if (!pressedRowId.empty()) {
        pressedRowId.clear();
        if (listBox && GetCapture() == listBox) ReleaseCapture();
    }
    int topIdx = (int)SendMessageW(listBox, LB_GETTOPINDEX, 0, 0);
    const int oldSelected = (int)SendMessageW(listBox, LB_GETCURSEL, 0, 0);
    const std::string selectedId = oldSelected >= 0 && (size_t)oldSelected < rows.size()
                                   ? rows[(size_t)oldSelected].id : std::string();
    rows.clear();
#ifdef ET_DEBUG
    std::vector<int> dbgIdx; dbgIdx.resize(64, -999);
#endif
    const ListRow* list = activeList();
    if (list) {
        auto all = allTaskPtrs();
        auto append = [&](const TaskRow* r, int kind) {
            bool rootHit = searchHit(r->title);
            std::vector<const TaskRow*> st;
            for (auto* c : childrenOf(r->id, all))
                if (!c->removed()) st.push_back(c);
            bool anyStep = false;
            for (auto* c : st) if (searchHit(c->title)) anyStep = true;
            if (!rootHit && !anyStep) return;
            // 旧版始终插入步骤；搜索自动展开匹配项，不改收起状态。
            const bool expanded = !st.empty() && (!searchFold.empty() || expandedRoots.contains(r->id));
            rows.push_back({kind, r->id, !st.empty(), expanded});
            if (expanded) for (auto* c : st)
                if (rootHit || searchHit(c->title)) rows.push_back({1, c->id});
        };
        for (auto* r : orderedPendingRoots(*list, all)) append(r, 0);
        if (showDone) for (auto* r : orderedDoneRoots(*list, all)) append(r, 2);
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
    // selRow（旧行号）无法跨排序和搜索追踪同一任务。
    auto selected = std::find_if(rows.begin(), rows.end(), [&](const Row& r) { return r.id == selectedId; });
    SendMessageW(listBox, LB_SETTOPINDEX, topIdx >= 0 && topIdx < (int)rows.size() ? topIdx : 0, 0);
    if (selected != rows.end()) SendMessageW(listBox, LB_SETCURSEL, selected - rows.begin(), 0);
    if (panel) { RECT cl{}; GetClientRect(panel, &cl); layoutPanelChildren(cl); }
    refreshRowHover(*this, listBox);
    InvalidateRect(listBox, nullptr, TRUE);
    if (panel) InvalidateRect(panel, nullptr, FALSE);
    if (strip) InvalidateRect(strip, nullptr, FALSE);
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
    // MessageBoxW(panel, u8to16(e.message).c_str(), L"拾边清单", MB_OK | MB_ICONWARNING);
    if (exiting || !IsWindow(panel)) return;
    if (collapsed) expand();
    showThemedChoice(panel,dpi,darkTheme,L"操作未完成",u8to16(e.message).c_str(),nullptr);
}

// ================= 布局与绘制 =================

void App::positionPanel() {
    RECT work = workAreaFor(panel);
    // int w = D(panelWDip), h = D(panelHDip); 旧偏好可让面板超出工作区。
    int w = std::min<int>(D(std::max(panelWDip,320)), work.right - work.left);
    int h = std::min<int>(D(std::max(panelHDip,360)), work.bottom - work.top);
    int x = work.right - w - D(panelXDip);
    int y = work.top + D(panelYDip);
    // 限制在工作区内
    if (y + h > work.bottom) y = work.bottom - h;
    if (y < work.top) y = work.top;
    if (x < work.left) x = work.left;
    SetWindowPos(panel, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    HRGN rg = CreateRoundRectRgn(0, 0, w + 1, h + 1, D(26), D(26));
    if (rg && !SetWindowRgn(panel, rg, TRUE)) DeleteObject(rg);
    RECT cl{}; GetClientRect(panel, &cl); layoutPanelChildren(cl);
}

void App::positionStrip() {
    RECT work = workAreaFor(strip);
    int w = std::min<int>(D(stripWDip),work.right-work.left);
    int h = std::min<int>(D(stripHDip),work.bottom-work.top);
    int x = work.right - w;
    int y = work.top + (int)lround(stripRatio * std::max<long>(1, work.bottom - work.top - h));
    SetWindowPos(strip, stripTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
                 x, y, w, h, SWP_NOACTIVATE);
    // HRGN rg = CreateRoundRectRgn(..., D(10), D(10));
    HRGN rg = CreateRoundRectRgn(0, 0, w + 1, h + 1, D(18), D(18));
    if (rg && !SetWindowRgn(strip, rg, TRUE)) DeleteObject(rg);
}

void App::saveWindowPrefs() {
    // 非退出路径: 作为 worker 命令异步落盘
    double ratio = stripRatio; int wd = panelWDip, hd = panelHDip;
    const int xd=panelXDip, yd=panelYDip, sw=stripWDip, sh=stripHDip;
    bool top = stripTopmost, priv = privacy;
    postFire([ratio, wd, hd, xd, yd, sw, sh, top, priv](Store& st, int64_t) -> CmdOutcome {
        char buf[32]; std::snprintf(buf, sizeof buf, "%.4f", ratio);
        st.setPref("strip.ratio", buf);
        st.setPref("window.widthDip", std::to_string(wd));
        st.setPref("window.heightDip", std::to_string(hd));
        st.setPref("window.rightDip",std::to_string(xd));
        st.setPref("window.topDip",std::to_string(yd));
        st.setPref("strip.widthDip",std::to_string(sw));
        st.setPref("strip.heightDip",std::to_string(sh));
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
    store.setPref("window.rightDip",std::to_string(panelXDip));
    store.setPref("window.topDip",std::to_string(panelYDip));
    store.setPref("strip.widthDip",std::to_string(stripWDip));
    store.setPref("strip.heightDip",std::to_string(stripHDip));
    store.setPref("strip.topmost", stripTopmost ? "1" : "0");
    store.setPref("privacy", privacy ? "1" : "0");
    store.setPref("window.side", "right");
}

static void fillRectC(HDC dc, RECT rc, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &rc, b);
    DeleteObject(b);
}

#if 0  // 保留 M2 原主面板绘制，供对照；新布局在下方。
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
            zones.push_back({chip, Z_LIST, sorted[i]->id});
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

#endif

static constexpr int kPanelSide = 16, kListTop = 152, kFooter = 64;
static constexpr int kSearchTop = 151, kSearchHeight = 32, kSearchOffset = 42;

static std::vector<const ListRow*> activeListsInOrder(const DbSnapshot& snap) {
    std::vector<const ListRow*> lists;
    for (const auto& list : snap.lists) if (list.active()) lists.push_back(&list);
    std::sort(lists.begin(), lists.end(), [](const auto* a, const auto* b) {
        if (a->position != b->position) return a->position < b->position;
        return a->id < b->id;
    });
    return lists;
}

static void textLine(HDC dc, HFONT font, COLORREF color, std::wstring_view text, RECT r,
                     UINT align = DT_LEFT) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    if (font) SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, text.data(), (int)text.size(), &r,
              align | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
}

static void checkMark(HDC dc, RECT r, COLORREF color) {
    const auto x = r.left + (r.right - r.left) / 2;
    const auto y = r.top + (r.bottom - r.top) / 2;
    POINT pts[]{{x - D(6), y}, {x - D(2), y + D(4)}, {x + D(6), y - D(4)}};
    HPEN pen = CreatePen(PS_SOLID, std::max(1, D(2)), color);
    if (!pen) return;
    auto previous = SelectObject(dc, pen);
    Polyline(dc, pts, 3);
    SelectObject(dc, previous);
    DeleteObject(pen);
}

static const App::Zone* zoneAt(const App& app, POINT p) {
    for (const auto& zone : app.zones) if (PtInRect(&zone.px, p)) return &zone;
    return nullptr;
}

RECT App::panelListRect(const RECT& cl) const {
    auto px = [&](int v) { return dip2px(v, dpi); };
    LONG top = px(kListTop + (searchActive ? kSearchOffset : 0));
    return {px(kPanelSide), top, std::max<LONG>(px(kPanelSide), cl.right - px(kPanelSide)),
            std::max<LONG>(top, cl.bottom - px(kFooter + 6))};
}

void App::layoutPanelChildren(const RECT& cl) {
    auto r = panelListRect(cl);
    const auto place=[&](HWND h,LONG x,LONG y,LONG width,LONG height) {
        if (!h) return;
        RECT old{}; GetWindowRect(h,&old);
        MapWindowPoints(nullptr,GetParent(h),reinterpret_cast<POINT*>(&old),2);
        const RECT next{x,y,x+width,y+height};
        if (EqualRect(&old,&next)) return;
        // MoveWindow(..., TRUE) painted immediately, before the panel's buffered WM_PAINT.
        SetWindowPos(h,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|SWP_DEFERERASE);
        RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_NOERASE);
    };
    place(listBox,r.left,r.top,r.right-r.left,rows.empty() ? 0 : r.bottom-r.top);
    if (searchActive) place(searchBox,r.left,D(kSearchTop),r.right-r.left,D(kSearchHeight));
}

void App::setSearchActive(bool enabled) {
    if (!searchBox) return;
    if (searchActive != enabled) {
        searchActive = enabled;
        RECT cl{};
        GetClientRect(panel, &cl);
        layoutPanelChildren(cl);
        ShowWindow(searchBox, enabled ? SW_SHOW : SW_HIDE);
        if (!enabled) {
            SetWindowTextW(searchBox, L"");
            if (!searchFold.empty()) setSearchText(L"");
        }
        InvalidateRect(panel, nullptr, FALSE);
    }
    SetFocus(enabled ? searchBox : listBox);
}

void App::drawPanel(HDC dc, const RECT& cl) {
    zones.clear();
    if (cl.right <= 0 || cl.bottom <= 0) return;
    const int saved = SaveDC(dc);
    setBkTransparent(dc);
    fillRectC(dc, cl, kBg);
    shape(dc, cl, D(26), kBg, kLine);
    const LONG w = cl.right, left = D(kPanelSide), right = w - left;
    const auto* list = activeList();
    int pending = 0, done = 0;
    for (const auto& t : snap.tasks) {
        if (t.listId != activeListId || !t.isRoot() || t.removed()) continue;
        t.done() ? ++done : ++pending;
    }

    auto button = [&](RECT r, int id, std::wstring_view label, bool primary = false,
                      bool selected = false, bool outline = false, HFONT font = nullptr) {
        const bool hot = PtInRect(&r, panelHover);
        if (primary) {
            // 原悬停色固定为 RGB(12, 70, 56)，现在与所选强调色配套。
            const auto color = hot ? panelColors().primaryHover : kTeal;
            shape(dc, r, D(16), color, color);
        } else if (selected || hot || outline) {
            const COLORREF fill = selected ? kTealBg : hot ? kHover : kCard;
            shape(dc, r, D(14), fill, outline && !selected && !hot ? kLine : fill);
        }
        auto t = r;
        InflateRect(&t, -D(5), 0);
        textLine(dc, font ? font : fBody, primary ? panelColors().primaryInk : selected ? panelColors().accentText : kInk, label, t, DT_CENTER);
        zones.push_back({r, id});
    };

    RECT logo{left, D(9), left + D(26), D(35)};
    shape(dc, logo, D(10), kTeal, kTeal);
    checkMark(dc, logo, panelColors().primaryInk);
    textLine(dc, fTitle, kInk, L"拾边清单", {logo.right + D(9), D(6), right - D(102), D(39)});
    const auto caption = [&](int offset, int id, std::wstring_view label) {
        button({right - D(offset + 30), D(6), right - D(offset), D(38)}, id, label, false, false, false, fGlyph);
    };
    caption(64, Z_MENU, L"⋯");
    caption(32, Z_MIN, L"−");
    caption(0, Z_CLOSE, L"×");

#if 0  // 旧的横向标签及溢出菜单布局；现在只有一个清单选择器。
    // 单行标签。当前项优先占位但宽度有上限，不吞掉其他清单的点击空间。
    auto lists = activeListsInOrder(snap);
    const LONG plusLeft = right - D(32), moreLeft = plusLeft - D(36);
    auto tRight = moreLeft - D(6);
    const int avail = std::max<LONG>(0, tRight - left);
    const int gap = D(4);
    const int maxTab = std::max(1, std::min(D(114), avail));
    std::vector<int> widths(lists.size());
    if (fBody) SelectObject(dc, fBody);
    const auto ideal = [&](const ListRow& item) {
        auto name = u8to16(item.name);
        SIZE s{};
        GetTextExtentPoint32W(dc, name.data(), (int)name.size(), &s);
        return (int)std::clamp<LONG>(s.cx + D(18), std::min(D(48), maxTab), maxTab);
    };
    int remaining = avail;
    for (size_t i = 0; i < lists.size(); ++i) {
        if (lists[i]->id != activeListId || remaining <= 0) continue;
        widths[i] = ideal(*lists[i]);
        remaining -= widths[i] + gap;
    }
    size_t hidden = 0;
    for (size_t i = 0; i < lists.size(); ++i) {
        if (widths[i]) continue;
        if (remaining < D(48)) { ++hidden; continue; }
        widths[i] = std::min(ideal(*lists[i]), remaining);
        remaining -= widths[i] + gap;
    }
    LONG x = left;
    for (size_t i = 0; i < lists.size(); ++i) {
        if (!widths[i]) continue;
        RECT tab{x, D(46), x + widths[i], D(78)};
        const bool selected = lists[i]->id == activeListId;
        button(tab, Z_LIST, u8to16(lists[i]->name), false, selected, !selected, selected ? fTitle : fBody);
        zones.back().listId = lists[i]->id;
        x = tab.right + gap;
    }
    if (hidden) button({moreLeft, D(46), plusLeft - D(4), D(78)}, Z_MORE, L"…", false, false, true);
    button({plusLeft, D(46), right, D(78)}, Z_ADDLIST, L"+", false, false, true, fGlyph);

    textLine(dc, fHeading, kInk, list ? u8to16(list->name) : L"任务清单", {left, D(84), right, D(116)});
#endif
    const LONG addLeft = right - D(42);
    const RECT picker{left, D(59), addLeft - D(8), D(104)};
    textLine(dc,fMeta,kGray,L"当前清单",{left,D(40),picker.right,D(58)});
    const auto pickerFill=PtInRect(&picker,panelHover) ? kHover : kCard;
    shape(dc,picker,D(14),pickerFill,kLine);
    textLine(dc,fHeading,kInk,list ? u8to16(list->name) : L"选择清单",
             {picker.left+D(12),picker.top,picker.right-D(34),picker.bottom});
    textLine(dc,fGlyph,panelColors().accentText,L"▾",
             {picker.right-D(33),picker.top,picker.right-D(5),picker.bottom},DT_CENTER);
    zones.push_back({picker,Z_LIST});
    button({addLeft,D(59),right,D(104)},Z_ADDLIST,L"+",false,false,true,fGlyph);
    const auto counts = std::to_wstring(pending) + L" 项待办";
    textLine(dc, fMeta, kGray, counts, {left, D(118), right - D(176), D(147)});
    button({right - D(158), D(118), right - D(91), D(146)}, Z_SEARCH, L"搜索", false, searchActive, true, fMeta);
    if (list) {
        RECT sort{right - D(84), D(118), right, D(146)};
        const auto text = u8to16(sortModeLabel(list->sortMode)) + L" ▾";
        if (searchActive) textLine(dc, fMeta, kGray, text, sort, DT_CENTER);
        else button(sort, Z_SORT, text, false, false, true, fMeta);
    }

    if (rows.empty()) {
        auto r = panelListRect(cl);
        const auto y = r.top + (r.bottom - r.top) / 2;
        if (r.bottom - r.top >= D(70)) {
            const bool filtering = searchActive && !searchFold.empty();
            textLine(dc, fTitle, kInk, filtering ? L"没有匹配的任务" : L"当前没有待办", {r.left, y - D(24), r.right, y}, DT_CENTER);
            textLine(dc, fMeta, kGray, filtering ? L"试试其他关键词" : L"用右下角的按钮记下下一件事", {r.left, y + D(2), r.right, y + D(24)}, DT_CENTER);
        }
    }

    const LONG bottom = cl.bottom;
    fillRectC(dc, RECT{left, bottom - D(kFooter), right, bottom - D(kFooter) + 1}, kLine);
    button({left, bottom - D(50), left + D(119), bottom - D(13)}, Z_DONE,
           L"已完成 " + std::to_wstring(done) + (showDone ? L" ▴" : L" ▾"), false, showDone, true, fMeta);
    button({right - D(124), bottom - D(52), right, bottom - D(12)}, Z_ADDTASK, L"+  新建任务", true, false, false, fTitle);
    if (saved) RestoreDC(dc, saved);
}

void App::hitZoneClick(Zone zone) {
    POINT anchor{zone.px.left, zone.px.bottom + D(3)};
    if (panel) ClientToScreen(panel, &anchor);
    switch (zone.id) {
    // case Z_LIST: if (!zone.listId.empty()) selectListAsync(std::move(zone.listId)); break;
    case Z_LIST: showListDropdown(); break;
    case Z_MIN: collapse(); break;
    case Z_CLOSE: requestClose(); break;  // 旧版两支均 collapse()。
    case Z_MENU: showMainMenu(anchor); break;
    case Z_ADDLIST: newList(); break;
    // case Z_MORE: showListMenu(anchor); break;
    case Z_ADDTASK: newTask(std::nullopt); break;
    case Z_DONE: showDone = !showDone; rebuildRows(); break;
    case Z_SORT: sortMenu(anchor); break;
    case Z_SEARCH: setSearchActive(!searchActive); break;
    }
}

// ---- 行绘制 ----

static bool hasOwnRowMetadata(const TaskRow& task) {
    return task.dueAt || task.priority != 1;
}

int App::rowHeightPx(const Row& r) const {
    if (r.kind == 0) return dip2px(62, dpi);
    const auto* task = snap.findTask(r.id);
    const bool details = task && hasOwnRowMetadata(*task);
    return dip2px(r.kind == 1 ? (details ? 54 : 35) : (details ? 57 : 42), dpi);
}

#if 0  // 保留 M2 原任务行，便于对照元信息布局。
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

#endif

using RowPart = App::RowPart;

struct RowLayout {
    RECT card{}, disclosure{}, arrow{}, complete{}, checkbox{}, edit{}, addStep{}, remove{};
    LONG textStart{}, textEnd{}, actionTextEnd{}, mid{};
    bool details = false;
};

static RowLayout rowLayout(const App& app, RECT rc, const App::Row& row, const TaskRow& task) {
    const auto d = [&](int dip) { return dip2px(dip, app.dpi); };
    RowLayout g;
    g.card = rc;
    g.card.bottom -= d(row.kind == 1 ? 1 : 4);
    g.mid = g.card.top + (g.card.bottom - g.card.top) / 2;
    g.textStart = rc.left + d(row.kind == 1 ? 44 : row.hasSteps ? 42 : 13);
    const LONG right = rc.right - d(12);
    g.textEnd = right - d(34);
    g.actionTextEnd = g.textEnd;
    g.complete = {rc.right - d(48), rc.top, rc.right, rc.bottom};
    g.checkbox = {right - d(20), g.mid - d(10), right, g.mid + d(10)};
    if (row.hasSteps) {
        g.disclosure = {rc.left, rc.top, rc.left + d(38), rc.bottom};
        g.arrow = {rc.left + d(8), g.mid - d(11), rc.left + d(30), g.mid + d(11)};
    }
    g.details = hasOwnRowMetadata(task) || (row.kind == 0 && row.hasSteps);
    LONG end = g.complete.left - d(4);
    // Put hover actions beside the title so they never shorten the metadata line.
    const LONG mid = g.details ? g.card.top + d(16) : g.mid;
    const LONG width = d(24), gap = d(4);
    if (end - (task.isRoot() ? 3 : 2) * (width + gap) < g.textStart + d(16) ||
        mid - d(12) < g.card.top || mid - d(12) + width > g.card.bottom) return g;
    auto button = [&] {
        RECT box{end - width, mid - d(12), end, mid - d(12) + width};
        end = box.left - gap;
        return box;
    };
    g.remove = button();
    if (task.isRoot()) g.addStep = button();
    g.edit = button();
    g.actionTextEnd = end;
    return g;
}

static bool inlineAction(RowPart part) {
    return part == RowPart::Edit || part == RowPart::AddStep || part == RowPart::Delete;
}

static void drawRowControl(HDC dc, const App& app, RECT r, RowPart part, bool hot, bool pressed,
                           bool expanded = false) {
    if (IsRectEmpty(&r)) return;
    const auto d = [&](int dip) { return dip2px(dip, app.dpi); };
    shape(dc, r, d(8), pressed ? kTealBg : hot ? kHover : kCard, hot ? kTeal : kLine);
    const COLORREF color = part == RowPart::Delete
        ? (app.darkTheme ? RGB(255, 120, 126) : RGB(182, 39, 48)) : kInk;
    HPEN pen = CreatePen(PS_SOLID, std::max(1, d(2)), color);
    if (!pen) return;
    const auto old = SelectObject(dc, pen);
    const LONG x = r.left + (r.right - r.left) / 2, y = r.top + (r.bottom - r.top) / 2;
    const auto point = [&](int dx, int dy) { return POINT{x + d(dx), y + d(dy)}; };
    const auto stroke = [&](std::initializer_list<POINT> pts) {
        Polyline(dc, pts.begin(), static_cast<int>(pts.size()));
    };
    switch (part) {
    case RowPart::Disclosure:
        if (expanded) stroke({point(-5, -2), point(0, 3), point(5, -2)});
        else stroke({point(-2, -5), point(3, 0), point(-2, 5)});
        break;
    case RowPart::Edit:
        stroke({point(-6, 6), point(-5, 2), point(3, -6), point(6, -3), point(-2, 5), point(-6, 6)});
        break;
    case RowPart::AddStep:
        stroke({point(-6, 0), point(7, 0)});
        stroke({point(0, -6), point(0, 7)});
        break;
    case RowPart::Delete:
        stroke({point(-7, -4), point(8, -4)});
        stroke({point(-2, -4), point(-2, -7), point(2, -7), point(2, -4)});
        stroke({point(-5, -4), point(-4, 6), point(4, 6), point(5, -4)});
        break;
    default: break;
    }
    SelectObject(dc, old);
    DeleteObject(pen);
}

void App::drawRow(LPDRAWITEMSTRUCT dis) {
    if (dis->itemID >= rows.size()) return;
    const auto& row = rows[dis->itemID];
    const auto* task = snap.findTask(row.id);
    if (!task) return;
    const HDC dc = dis->DI_HDC;
    const auto saved = SaveDC(dc);
    setBkTransparent(dc);
    auto rc = dis->rcItem;
    fillRectC(dc, rc, kBg);
    const auto g = rowLayout(*this, rc, row, *task);
    const auto& card = g.card;
    const auto mid = g.mid, left = g.textStart, textEnd = g.textEnd;
    const bool hovered = rowHover.index == static_cast<int>(dis->itemID);
    const bool keyboardSelection = (dis->itemState & (ODS_FOCUS | ODS_SELECTED)) == (ODS_FOCUS | ODS_SELECTED);
    const LONG actionTextEnd = hovered ? g.actionTextEnd : textEnd;
    const COLORREF surface = hovered ? kTealBg : row.kind == 1 ? kBg : row.kind == 2 ? kDoneBg : kCard;
    shape(dc, card, D(16), surface, row.kind == 0 && !hovered ? kLine : surface);
    const auto hot = [&](RowPart part) { return hovered && rowHover.part == part; };
    drawRowControl(dc, *this, g.arrow, RowPart::Disclosure,
                   hot(RowPart::Disclosure) && searchFold.empty(), false, row.expanded);
    int state = task->done() ? 1 : 0;
    auto due = task->dueAt;
    if (row.kind == 0 && row.hasSteps) {
        const auto children = childrenOf(task->id, allTaskPtrs());
        if (!due) due = effectiveDue(*task, children);
        if (!state && computeProgress(children).done > 0) state = 2;
    }
    if (row.kind == 1) {
        const auto x = card.left + D(31);
        fillRectC(dc, RECT{x, card.top, x + 1, card.bottom}, kLine);
        fillRectC(dc, RECT{x, mid, x + D(7), mid + 1}, kLight);
    }
    // Keep a text-only keyboard focus cue, independent of the pointer fill.
    const COLORREF titleInk = keyboardSelection && !hovered ? panelColors().accentText : task->done() ? kGray : kInk;
    textLine(dc, row.kind == 0 ? fTitle : fBody, titleInk, u8to16(task->title),
             {left, card.top + D(row.kind == 0 || g.details ? 5 : 0),
              actionTextEnd,
              g.details ? card.top + D(row.kind == 0 ? 29 : 27) : card.bottom - D(row.kind == 0 ? 5 : 0)});
    if (g.details) {
        std::wstring meta = due ? formatDue(*due) : L"";
        if (task->priority != 1) {
            if (!meta.empty()) meta += L" · ";
            meta += task->priority == 2 ? L"高优先级" : L"低优先级";
        }
        textLine(dc, fMeta, task->priority == 2 ? kOrange : kGray, meta,
                 {left, card.top + D(row.kind == 0 ? 32 : 28), textEnd, card.bottom - D(5)});
    }
    if (hovered) {
        const auto drawAction = [&](RECT box, RowPart part) {
            drawRowControl(dc, *this, box, part, hot(part), hot(part) &&
                           pressedRowPart == part && pressedRowId == row.id);
        };
        drawAction(g.edit, RowPart::Edit);
        drawAction(g.addStep, RowPart::AddStep);
        drawAction(g.remove, RowPart::Delete);
    }
    drawCheckbox(dc, g.checkbox, state);
    if (saved) RestoreDC(dc, saved);
}

void App::drawStrip(HDC dc, const RECT& cl) {
    const int saved = SaveDC(dc);
    setBkTransparent(dc);
    const auto& colors = panelColors();
    // 原来底色随 kTeal；保留原浅/深底色，仅徽标跟随界面配色。
    fillRectC(dc, cl, colors.stripBg);
    shape(dc, cl, D(18), colors.stripBg, colors.stripBg);
    const auto offset=(cl.bottom-D(48))/2;
    RECT badge{ D(9), offset+D(11), D(35), offset+D(37) };
    shape(dc, badge, D(10), colors.stripBadge, colors.stripBadge);
    checkMark(dc, badge, colors.primaryInk);

    auto count = std::count_if(snap.tasks.begin(), snap.tasks.end(), [&](const TaskRow& t) {
        return t.listId == activeListId && t.isRoot() && !t.removed() && !t.done();
    });
    auto m = buildStrip(snap, activeListId, privacy);
    std::wstring title, detail;
    if (privacy) {
        title = std::to_wstring(count + m.otherPendingCount) + L" 项待办";
        detail = L"点击展开";
    } else if (m.state == StripModel::State::HasTask) {
        title = u8to16(m.title);
        if (m.dueAt) detail = formatDue(*m.dueAt);
        if (m.progress.valid()) {
            if (!detail.empty()) detail += L" · ";
            detail += std::to_wstring(m.progress.done) + L" / " + std::to_wstring(m.progress.total);
        }
        if (detail.empty()) detail = L"点击展开";
    } else if (m.otherPendingCount > 0) {
        title = L"本清单已清空";
        detail = L"其他清单 " + std::to_wstring(m.otherPendingCount) + L" 项";
    } else {
        title = L"全部完成";
        detail = L"点击展开";
    }
    textLine(dc, fTitle, colors.stripInk, title, {D(42), offset+D(4), cl.right - D(22), offset+D(25)});
    textLine(dc, fMeta, colors.stripMuted, detail, {D(42), offset+D(24), cl.right - D(12), offset+D(44)});
    textLine(dc, fGlyph, colors.stripInk, L"‹", {cl.right - D(22), 0, cl.right - D(5), cl.bottom}, DT_CENTER);
    if (saved) RestoreDC(dc, saved);
}

// ================= 交互 =================

void App::collapse() {
    collapsed = true;
    // 小条顶边锚定: 记录面板顶边比例
    RECT work = workAreaFor(strip), pr;
    GetWindowRect(panel, &pr);
    int h = D(stripHDip);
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
    if (!t || exiting) return;
    // 不再从 UI 闭包做事务外前态采样；worker 在提交中生成撤销记录。
    db.postToggle(t->id, !t->done(), clock);
}

bool App::toggleStepsAt(int idx, std::optional<bool> open) {
    if (idx < 0 || (size_t)idx >= rows.size() || !rows[(size_t)idx].hasSteps || !searchFold.empty()) return false;
    const auto id = rows[(size_t)idx].id;
    const bool expand = open.value_or(!rows[(size_t)idx].expanded);
    if (expand) expandedRoots.insert(id); else expandedRoots.erase(id);
    SendMessageW(listBox, LB_SETCURSEL, idx, 0);
    rebuildRows();
    return true;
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
    // waitReq(req, 10000, d) 超时不等于没提交；允许重试会产生重复任务。
    if (!waitReq(req, INFINITE, d)) return L"程序正在退出，保存尚未确认";
    if (d.out.snap.ok()) {
        if (d.revision > uiRevision) { uiRevision = d.revision; applyCommitted(*d.out.snap); }
        return {};
    }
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
    if (!waitReq(req, INFINITE, d)) return L"程序正在退出，操作尚未确认";
    if (d.out.snap.ok()) {
        if (d.revision > uiRevision) { uiRevision = d.revision; applyCommitted(*d.out.snap); }
        return {};
    }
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
        // t->listId/t->id: 模态期间快照可能更新；使用打开表单前保存的 ID。
        const TaskRow* current = snap.findTask(ft.taskId);
        if (!current || current->removed()) return;
        FormTarget st2; st2.listId = current->listId; st2.parentId = ft.taskId;
        showTaskForm(this, panel, dpi, L"添加子任务", &sf, st2);
    }
}

void App::newTask(std::optional<std::string> parentId) {
    Services::TaskForm f;
    FormTarget ft; ft.edit = false; ft.listId = activeListId; ft.parentId = parentId;
    if (parentId) {
        const TaskRow* parent = snap.findTask(*parentId);
        if (!parent || parent->removed()) return;
        ft.listId = parent->listId;
    }
    showTaskForm(this, panel, dpi, parentId ? L"添加子任务" : L"新建任务", &f, ft);
}

void App::newList() {
    std::wstring name; std::wstring err;
    FormTarget ft; ft.listOp = FormTarget::CreateList;
    showPrompt(this, panel, dpi, L"新建清单", L"清单名称 (1-30 字)", name, err, ft);
    // 旧 MessageBoxW 改为面板内提示。
    if (!err.empty() && IsWindow(panel)) showThemedChoice(panel,dpi,darkTheme,L"操作未完成",err.c_str(),nullptr);
}

void App::renameActiveList() {
    const ListRow* l = activeList();
    if (!l) return;
    std::wstring name = u8to16(l->name);
    std::wstring err;
    FormTarget ft; ft.listOp = FormTarget::RenameList; ft.listIdForOp = l->id;
    showPrompt(this, panel, dpi, L"重命名清单", L"新名称 (1-30 字)", name, err, ft);
    // 旧 MessageBoxW 改为面板内提示。
    if (!err.empty() && IsWindow(panel)) showThemedChoice(panel,dpi,darkTheme,L"操作未完成",err.c_str(),nullptr);
}

void App::selectListAsync(std::string listId) {
    postFire([listId, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        return CmdOutcome(svc.selectList(listId));
    });
}

void App::cycleLists(int direction) {
    const auto lists = activeListsInOrder(snap);
    if (lists.size() < 2) return;
    auto it = std::find_if(lists.begin(), lists.end(), [&](const auto* list) { return list->id == activeListId; });
    if (it == lists.end()) { selectListAsync(lists.front()->id); return; }
    const auto count = static_cast<int>(lists.size());
    const auto next = (static_cast<int>(it - lists.begin()) + (direction < 0 ? -1 : 1) + count) % count;
    selectListAsync(lists[(size_t)next]->id);
}

#if 0 // 旧溢出菜单仅列出放不下的标签。
void App::showListMenu(POINT pt) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    std::vector<std::string> ids2;
    // 原编号 1000 + cmd 会撞上 2001/2002/2003；仅把未显示的清单放入溢出菜单。
    constexpr int firstCommand = 10000;
    for (const auto* l : activeListsInOrder(snap)) {
        if (std::any_of(zones.begin(), zones.end(), [&](const auto& z) { return z.listId == l->id; })) continue;
        std::wstring n = u8to16(l->name);
        size_t pos = 0;
        while ((pos = n.find(L'&', pos)) != std::wstring::npos) { n.insert(pos, 1, L'&'); pos += 2; }
        if (AppendMenuW(menu, MF_STRING, firstCommand + ids2.size(), n.c_str())) ids2.push_back(l->id);
    }
    if (ids2.empty()) { DestroyMenu(menu); return; }
    SetForegroundWindow(panel);
    int sel = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY,
                                  pt.x, pt.y, 0, panel, nullptr);
    DestroyMenu(menu);
    if (sel >= firstCommand && sel - firstCommand < (int)ids2.size())
        selectListAsync(ids2[(size_t)(sel - firstCommand)]);
}
#endif

namespace {
constexpr UINT kPickList=WM_APP+76;
constexpr wchar_t kListDropdownClass[]=L"EdgeTasksListDropdown";
LRESULT CALLBACK dropdownListProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    if (m==WM_NCDESTROY) RemoveWindowSubclass(h,dropdownListProc,id);
    if (m==WM_LBUTTONUP) {
        const auto row=rowIndexAt(h,{GET_X_LPARAM(l),GET_Y_LPARAM(l)});
        if (row>=0) PostMessageW(GetParent(h),kPickList,row,0);
    }
    return DefSubclassProc(h,m,w,l);
}
}

void App::showListDropdown() {
    if (!IsWindow(panel) || activeEmbeddedModal(panel)) return;
    const auto items=activeListsInOrder(snap);
    if (items.empty()) return;
    RECT client{}; GetClientRect(panel,&client);
    const auto trigger=std::find_if(zones.begin(),zones.end(),[](const auto& z){return z.id==Z_LIST;});
    const RECT anchor=trigger!=zones.end() ? trigger->px : RECT{D(16),D(59),client.right-D(66),D(104)};
    const int width=px2dip(anchor.right-anchor.left,dpi);
    const int rowsVisible=static_cast<int>(std::min<size_t>(6,items.size()));
    const int height=62+rowsVisible*34;
    if (width<96) return;
    const auto instance=GetModuleHandleW(nullptr);
    static ATOM registered=[&] {
        WNDCLASSW cls{}; cls.lpfnWndProc=DefWindowProcW; cls.hInstance=instance;
        cls.lpszClassName=kListDropdownClass; cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        return RegisterClassW(&cls);
    }();
    if (!registered) return;
    DialogSkin skin(fitDialogDpi(panel,dpi,width,height),darkTheme,L"切换清单",L"");
    const auto h=createSkinnedPopup(panel,instance,kListDropdownClass,L"切换清单",skin.px(width),skin.px(height));
    if (!h) return;
    const LONG x=std::clamp<LONG>(anchor.left,6,std::max<LONG>(6,client.right-skin.px(width)-6));
    const LONG y=std::clamp<LONG>(anchor.bottom+D(4),6,std::max<LONG>(6,client.bottom-skin.px(height)-6));
    SetWindowPos(h,nullptr,x,y,0,0,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOSIZE);
    // skin.attach(h,false); // 旧版仅允许下拉框锚定。
    skin.attach(h); // 初次打开仍锚定，之后也可从标题栏拖动。
    const auto list=skin.control(L"LISTBOX",L"",WS_TABSTOP|WS_VSCROLL|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT|
                         LBS_OWNERDRAWFIXED|LBS_HASSTRINGS,12,48,width-24,rowsVisible*34,7101);
    if (!list) { DestroyWindow(h); return; }
    skin.styleList(list);
    SetWindowSubclass(list,dropdownListProc,1,0);
    std::vector<std::string> ids2;
    int current=-1;
    for (const auto* item:items) {
        const auto name=u8to16(item->name);
        if (SendMessageW(list,LB_ADDSTRING,0,(LPARAM)name.c_str())<0) break;
        if (item->id==activeListId) current=static_cast<int>(ids2.size());
        ids2.push_back(item->id);
    }
    if (ids2.empty()) { DestroyWindow(h); return; }
    SendMessageW(list,LB_SETCURSEL,current<0 ? 0 : current,0);
    int selected=-1;
    runEmbeddedModal(h,list,[&](const MSG& msg) {
        if (msg.hwnd==h && msg.message==kPickList) selected=static_cast<int>(msg.wParam);
        else if (msg.hwnd==list && msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN)
            selected=static_cast<int>(SendMessageW(list,LB_GETCURSEL,0,0));
        else if (msg.hwnd==panel && (msg.message==WM_LBUTTONDOWN || msg.message==WM_RBUTTONDOWN)) {
            DestroyWindow(h); return true;
        } else return false;
        DestroyWindow(h); return true;
    });
    if (selected>=0 && static_cast<size_t>(selected)<ids2.size() && ids2[selected]!=activeListId)
        selectListAsync(std::move(ids2[selected]));
}

void App::showMainMenu(POINT pt) {
    static constexpr struct { int command; AccentPalette palette; const wchar_t* label; } accents[]{
        {3020, AccentPalette::Green, L"墨绿（默认）"},
        {3021, AccentPalette::Blue, L"湖蓝"},
        {3022, AccentPalette::Violet, L"鸢尾紫"},
        {3023, AccentPalette::Amber, L"琥珀"},
    };
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (auto themes = CreatePopupMenu()) {
        AppendMenuW(themes, MF_STRING | (themeMode == ThemeMode::System ? MF_CHECKED : 0), 3010, L"跟随系统");
        AppendMenuW(themes, MF_STRING | (themeMode == ThemeMode::Light ? MF_CHECKED : 0), 3011, L"浅色");
        AppendMenuW(themes, MF_STRING | (themeMode == ThemeMode::Dark ? MF_CHECKED : 0), 3012, L"深色");
        if (!AppendMenuW(menu, MF_POPUP, (UINT_PTR)themes, L"背景主题")) DestroyMenu(themes);
    }
    if (auto paletteMenu = CreatePopupMenu()) {
        for (const auto& option : accents)
            AppendMenuW(paletteMenu, MF_STRING | (!uiCustomAccent() && uiAccentPalette() == option.palette ? MF_CHECKED : 0),
                        option.command, option.label);
        AppendMenuW(paletteMenu,MF_SEPARATOR,0,nullptr);
        AppendMenuW(paletteMenu,MF_STRING | (uiCustomAccent() ? MF_CHECKED : 0),3024,L"自定义基础强调色…");
        // 0.1.5 的逐部件配色已退出菜单。
        if (!AppendMenuW(menu, MF_POPUP, (UINT_PTR)paletteMenu, L"界面配色")) DestroyMenu(paletteMenu);
    }
    // 窗口尺寸改由边缘拖动，不再使用界面缩放档位。
    if (auto close = CreatePopupMenu()) {
        AppendMenuW(close, MF_STRING | (closeMode == CloseMode::Ask ? MF_CHECKED : 0), 3013, L"每次询问");
        AppendMenuW(close, MF_STRING | (closeMode == CloseMode::Tray ? MF_CHECKED : 0), 3014, L"隐藏到托盘");
        AppendMenuW(close, MF_STRING | (closeMode == CloseMode::Exit ? MF_CHECKED : 0), 3015, L"彻底退出");
        if (!AppendMenuW(menu, MF_POPUP, (UINT_PTR)close, L"关闭按钮行为")) DestroyMenu(close);
    }
    AppendMenuW(menu, MF_STRING, 3001, L"重命名当前清单…");
    AppendMenuW(menu, MF_STRING, 3002, privacy ? L"隐私模式: 开" : L"隐私模式: 关");
    AppendMenuW(menu, MF_STRING, 3003, L"重置窗口位置");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 3005, L"回收站…");
    AppendMenuW(menu, MF_STRING, 3006, L"管理清单…");
    AppendMenuW(menu, MF_STRING, 3040, L"Markdown 导入与模板…");
    AppendMenuW(menu, MF_STRING, 3041, L"用户反馈…");
    AppendMenuW(menu, MF_STRING, 3042, L"关于与检查更新…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 3004, L"完全退出");
    SetForegroundWindow(panel);
    int sel = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY,
                                  pt.x, pt.y, 0, panel, nullptr);
    DestroyMenu(menu);
    for (const auto& option : accents) {
        if (option.command != sel) continue;
        setAccentPalette(option.palette);
        return;
    }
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
    case 3040: importMarkdownDialog(); break;
    case 3041: if (collapsed) expand(); feedbackDialog(); break;
    case 3042: aboutDialog(); break;
    case 3004: doExit(true); break;
    case 3010: setTheme(ThemeMode::System); break;
    case 3011: setTheme(ThemeMode::Light); break;
    case 3012: setTheme(ThemeMode::Dark); break;
    case 3013: setCloseMode(CloseMode::Ask); break;
    case 3014: setCloseMode(CloseMode::Tray); break;
    case 3015: setCloseMode(CloseMode::Exit); break;
    case 3024:
        if (collapsed) expand();
        if (auto color=showAccentPicker(panel,dpi,darkTheme)) setAccentPreference(customAccentKey(*color));
        break;
    }
}

static constexpr char kAccentPref[] = "ui.accent";

static void redrawAppearance(HWND panel, HWND strip) {
    if (panel) RedrawWindow(panel, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    if (strip) InvalidateRect(strip, nullptr, FALSE);
}

void App::loadAppearancePrefs() {
    themeMode = parseTheme(snap.pref("theme"));
    // setUiAccentPalette(parseAccentPalette(snap.pref(kAccentPref)));  // 旧版仅识别预设。
    setUiAccentPreference(snap.pref(kAccentPref));
    // 旧逐项配色保留在库中供旧版使用，新版仅加载基础强调色。
    for (bool dark:{false,true}) setUiColorOverrides(dark,{});
    refreshTheme();
}

void App::refreshTheme() {
    darkTheme = themeMode == ThemeMode::Dark || (themeMode == ThemeMode::System && systemUsesDarkTheme());
    redrawAppearance(panel, strip);
}

void App::setTheme(ThemeMode mode) {
    themeMode = mode;
    refreshTheme();
    postFire([mode, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        return CmdOutcome(svc.setPrefNow("theme", themeKey(mode)));
    });
}

void App::setAccentPalette(AccentPalette palette) {
    // setUiAccentPalette(palette);  // 预设和自定义现在走同一个持久化入口。
    setAccentPreference(accentPaletteKey(palette));
}

void App::setAccentPreference(std::string key) {
    setUiAccentPreference(key);
    redrawAppearance(panel, strip);
    postFire([key=std::move(key), ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        return CmdOutcome(svc.setPrefNow(kAccentPref, key));
    });
}

void App::setCloseMode(CloseMode mode) {
    closeMode = mode;
    postFire([mode, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        return CmdOutcome(svc.setPrefNow("close.mode", closeModeKey(mode)));
    });
}

void App::requestClose() {
    if (exiting || !IsWindowEnabled(panel) || activeEmbeddedModal(panel)) return;
    if (closeMode == CloseMode::Exit) { doExit(false); return; }
    if (closeMode == CloseMode::Tray && trayOk) { hideToTray(); return; }
    if (collapsed) expand();
    bool remember = false;
    int choice = showThemedChoice(panel, dpi, darkTheme,
        L"关闭拾边清单", trayOk ? L"隐藏后可从系统托盘重新打开。" : L"系统托盘当前不可用。",
        L"彻底退出", trayOk ? L"隐藏到托盘" : nullptr, trayOk ? &remember : nullptr);
    if (remember) setCloseMode(choice == 1 ? CloseMode::Exit : CloseMode::Tray);
    if (choice == 1) doExit(false);
    if (choice == 2) hideToTray();
}

void App::hideToTray() {
    if (!trayOk) return;
    collapsed = true;
    ShowWindow(panel, SW_HIDE);
    ShowWindow(strip, SW_HIDE);
}

void App::doExit(bool) {
    if (exiting) return;
    exiting = true;
    if (strip) { DestroyWindow(strip); strip = nullptr; }
    // shutdown() 仍负责排空、保存偏好和关闭数据库。
    tray.unregister();
    DestroyWindow(panel);
}

void App::onTray(LPARAM lp) {
    // if (!IsWindowEnabled(panel)) return;  // 旧式模态窗会禁用整个面板。
    if (!IsWindowEnabled(panel) || activeEmbeddedModal(panel)) return;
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

bool App::handleEdgeResize(HWND h,UINT m,WPARAM w,LPARAM l,bool stripWindow) {
    auto& grip=stripWindow ? stripResize : panelResize;
    const POINT p{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    if (m==WM_SETCURSOR && reinterpret_cast<HWND>(w)==h) {
        POINT mouse{}; GetCursorPos(&mouse); ScreenToClient(h,&mouse);
        return EdgeResize::cursor(grip.edges ? grip.edges : EdgeResize::hit(h,mouse,D(7)));
    }
    if (m==WM_LBUTTONDOWN) return grip.begin(h,p,D(7));
    if (!grip.edges) return false;
    if (m==WM_MOUSEMOVE || m==WM_LBUTTONUP) {
        if (m==WM_LBUTTONUP || (w&MK_LBUTTON)) grip.move(h,p,stripWindow ? SIZE{D(148),D(48)} : SIZE{D(320),D(360)});
        if (m==WM_MOUSEMOVE && (w&MK_LBUTTON)) return true;
    } else if (m!=WM_CAPTURECHANGED && m!=WM_CANCELMODE) return false;
    grip.end(h);
    RECT r{};
    if (!GetWindowRect(h,&r)) return true;
    const auto work=workAreaFor(h);
    const auto width=px2dip(r.right-r.left,dpi),height=px2dip(r.bottom-r.top,dpi);
    if (stripWindow) {
        stripWDip=width; stripHDip=height;
        stripRatio=std::clamp(double(r.top-work.top)/std::max(1L,work.bottom-work.top-(r.bottom-r.top)),0.0,1.0);
    } else {
        panelWDip=width; panelHDip=height;
        panelXDip=std::max(0,px2dip(work.right-r.right,dpi));
        panelYDip=std::max(0,px2dip(r.top-work.top,dpi));
    }
    saveWindowPrefs();
    return true;
}

LRESULT App::onPanel(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (h && handleEdgeResize(h,m,w,l,false)) return m==WM_SETCURSOR ? TRUE : 0;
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
    case WM_SIZE: {
        updateRoundRegion(h,D(26));
        RECT cl{}; GetClientRect(h, &cl); layoutPanelChildren(cl);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        if (const auto* zone = zoneAt(*this, pt)) hitZoneClick(*zone);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        const auto* prev = zoneAt(*this, panelHover);
        panelHover = p;
        if (prev != zoneAt(*this, p)) InvalidateRect(h, nullptr, FALSE);
        TRACKMOUSEEVENT me{sizeof(me), TME_LEAVE, h, 0};
        TrackMouseEvent(&me);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (zoneAt(*this, panelHover)) InvalidateRect(h, nullptr, FALSE);
        panelHover = {-1, -1};
        return 0;
    case WM_SETCURSOR:
        if ((HWND)w == h && LOWORD(l) == HTCLIENT) {
            POINT p{}; GetCursorPos(&p); ScreenToClient(h, &p);
            if (zoneAt(*this, p)) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
        }
        return DefWindowProcW(h, m, w, l);
    case WM_NCHITTEST: {
        LRESULT r = DefWindowProcW(h, m, w, l);
        if (r != HTCLIENT) return r;
        POINT pt{ GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        ScreenToClient(h, &pt);
        if (EdgeResize::hit(h,pt,D(7))) return HTCLIENT;
        if (pt.y < D(40)) {
            for (auto& z : zones)
                // z.id >= Z_MENU 会把编号更小的减号、关闭按钮误当作拖拽区。
                if (PtInRect(&z.px, pt)) return HTCLIENT;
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
        // SetBkColor((HDC)w, kCard); return (LRESULT)GetStockBrush(WHITE_BRUSH);
        SetBkColor((HDC)w, kBg);
        SetDCBrushColor((HDC)w, kBg);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, kInk);
        SetBkColor((HDC)w, kCard);
        SetDCBrushColor((HDC)w, kCard);
        return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        if (themeMode == ThemeMode::System) refreshTheme();
        return 0;
    case WM_CLOSE:
        // collapse(); 旧版与最小化没有区别。
        requestClose();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_DPICHANGED: {
        // DPI changes preserve the saved logical window sizes.
        if (const auto next=HIWORD(w); next && next!=monitorDpi) {
            monitorDpi=next;
            refreshUiScale();
        }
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
    if (h && handleEdgeResize(h,m,w,l,true)) return m==WM_SETCURSOR ? TRUE : 0;
    static bool dragging = false, moved = false;
    static POINT lastPt{};
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT cl; GetClientRect(h, &cl);
#if 0  // 保留 M2 原小条绘制。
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
#endif
        drawStrip(dc, cl);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: updateRoundRegion(h,D(18)); InvalidateRect(h,nullptr,FALSE); return 0;
    case WM_CLOSE: requestClose(); return 0;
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

static int rowIndexAt(HWND h, POINT p, RECT& r) {
    // LB_ITEMFROMPOINT 返回“最近一行”，即使鼠标在列表下部空白处也可能是最后一项。
    const auto hit = SendMessageW(h, LB_ITEMFROMPOINT, 0, MAKELPARAM(p.x, p.y));
    const int idx = LOWORD(hit);
    if (HIWORD(hit) || SendMessageW(h, LB_GETITEMRECT, idx, (LPARAM)&r) == LB_ERR || !PtInRect(&r, p)) return -1;
    return idx;
}

int rowIndexAt(HWND h, POINT p) {
    RECT r{};
    return rowIndexAt(h, p, r);
}

static App::RowPointer rowPointerAt(const App& app, HWND h, POINT p) {
    RECT client{}, r{};
    if (!GetClientRect(h, &client) || !PtInRect(&client, p)) return {};
    const int idx = rowIndexAt(h, p, r);
    if (idx < 0 || static_cast<size_t>(idx) >= app.rows.size()) return {};
    const auto& row = app.rows[idx];
    const auto* task = app.snap.findTask(row.id);
    if (!task) return {};
    const auto g = rowLayout(app, r, row, *task);
    if (PtInRect(&g.disclosure, p)) return {idx, RowPart::Disclosure};
    if (PtInRect(&g.complete, p)) return {idx, RowPart::Complete};
    if (PtInRect(&g.edit, p)) return {idx, RowPart::Edit};
    if (PtInRect(&g.addStep, p)) return {idx, RowPart::AddStep};
    if (PtInRect(&g.remove, p)) return {idx, RowPart::Delete};
    return {idx, RowPart::Body};
}

static void invalidateRow(HWND h, int idx) {
    RECT r{};
    if (idx >= 0 && SendMessageW(h, LB_GETITEMRECT, idx, reinterpret_cast<LPARAM>(&r)) != LB_ERR)
        InvalidateRect(h, &r, FALSE);
}

static void setRowHover(App& app, HWND h, App::RowPointer next) {
    const auto previous = app.rowHover;
    if (previous == next) return;
    app.rowHover = next;
    invalidateRow(h, previous.index);
    if (next.index != previous.index) invalidateRow(h, next.index);
    if (app.tip && IsWindowVisible(app.tip)) SendMessageW(app.tip, TTM_POP, 0, 0);
}

static void updateRowHover(App& app, HWND h, POINT client) {
    const auto hit = rowPointerAt(app, h, client);
    if (hit.index >= 0) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
    }
    setRowHover(app, h, hit);
}

static void refreshRowHover(App& app, HWND h) {
    POINT cursor{};
    if (h && IsWindowVisible(h) && GetCursorPos(&cursor) && WindowFromPoint(cursor) == h &&
        ScreenToClient(h, &cursor)) {
        updateRowHover(app, h, cursor);
    } else {
        setRowHover(app, h, {});
    }
}

LRESULT CALLBACK App::ListProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    App* a = App::self;
    if (!a) return DefSubclassProc(h, m, w, l);
    if (m == WM_CONTEXTMENU) {   // 行右键: 编辑/子任务/移动/删除
        POINT sp{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        int idx = -1;
        if (l == -1 || (LONG)l == -1) {
            idx = (int)SendMessageW(h, LB_GETCURSEL, 0, 0);
            RECT r{};
            if (idx < 0 || SendMessageW(h, LB_GETITEMRECT, idx, (LPARAM)&r) == LB_ERR) return 0;
            sp = {r.left + D(12), r.bottom}; ClientToScreen(h, &sp);
        } else {
            POINT cp = sp; ScreenToClient(h, &cp);
            idx = rowIndexAt(h, cp);
        }
        if (idx >= 0) a->taskMenuAt(idx, sp);
        return 0;
    }
    switch (m) {
    case WM_NOTIFY: {
        LPNMHDR nh = (LPNMHDR)l;
        if (nh->code == TTN_NEEDTEXTW) {
            LPNMTTDISPINFOW di = (LPNMTTDISPINFOW)l;
            static std::wstring buf;
            POINT pt{}; GetCursorPos(&pt); ScreenToClient(h, &pt);
            const auto hit = rowPointerAt(*a, h, pt);
            const TaskRow* t = hit.index >= 0 ? a->snap.findTask(a->rows[hit.index].id) : nullptr;
            switch (hit.part) {
            case RowPart::Edit: buf = L"编辑任务"; break;
            case RowPart::AddStep: buf = L"添加子任务"; break;
            case RowPart::Delete: buf = L"删除 (回收站)"; break;
            case RowPart::Disclosure:
                if (a->searchFold.empty()) {
                    buf = a->rows[hit.index].expanded ? L"收起子任务" : L"展开子任务";
                    break;
                }
                [[fallthrough]];
            default: buf = (t && !a->privacy) ? u8to16(t->title) : (a->privacy ? L"隐私模式" : L""); break;
            }
            di->lpszText = buf.data();
            return 0;
        }
        return DefSubclassProc(h, m, w, l);
    }
    case WM_LBUTTONDOWN: {
        const auto hit = rowPointerAt(*a, h, {GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        setRowHover(*a, h, hit);
        if (hit.part == RowPart::Disclosure && a->toggleStepsAt(hit.index)) return 0;
        if (hit.part == RowPart::Complete) { a->toggleRowAt(hit.index); return 0; }
        if (inlineAction(hit.part)) {
            a->pressedRowId = a->rows[hit.index].id;
            a->pressedRowPart = hit.part;
            SetCapture(h);
            invalidateRow(h, hit.index);
            return 0;
        }
        return DefSubclassProc(h, m, w, l);
    }
    case WM_LBUTTONUP: {
        if (a->pressedRowId.empty()) return DefSubclassProc(h, m, w, l);
        const auto hit = rowPointerAt(*a, h, {GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        const bool invoke = hit.index >= 0 && hit.part == a->pressedRowPart &&
                            a->rows[hit.index].id == a->pressedRowId;
        // Copy the ID before releasing capture or opening a dialog, which can pump messages.
        auto id = std::exchange(a->pressedRowId, {});
        if (GetCapture() == h) ReleaseCapture();
        setRowHover(*a, h, hit);
        invalidateRow(h, hit.index);
        if (invoke) switch (hit.part) {
        case RowPart::Edit: a->editTaskAt(hit.index); break;
        case RowPart::AddStep: a->newTask(std::move(id)); break;
        case RowPart::Delete: a->deleteRowAt(hit.index); break;
        default: break;
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        const auto hit = rowPointerAt(*a, h, {GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        if (hit.index >= 0 && hit.part == RowPart::Body) a->editTaskAt(hit.index);
        return 0;
    }
    case WM_MOUSEMOVE: {
        updateRowHover(*a, h, {GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        if (!a->pressedRowId.empty()) return 0;
        return DefSubclassProc(h, m, w, l);
    }
    case WM_MOUSELEAVE:
        setRowHover(*a, h, {});
        return DefSubclassProc(h, m, w, l);
    case WM_MOUSEWHEEL: {
        const auto result = DefSubclassProc(h, m, w, l);
        // The wheel carries screen coordinates, and the item rectangles now reflect the new scroll position.
        POINT cursor{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if ((!IsWindowVisible(h) || WindowFromPoint(cursor) == h) && ScreenToClient(h, &cursor)) {
            updateRowHover(*a, h, cursor);
        } else {
            setRowHover(*a, h, {});
        }
        return result;
    }
    case WM_VSCROLL:
    case WM_SIZE:
    case WM_SHOWWINDOW:
    case WM_KEYDOWN:
    case LB_SETTOPINDEX:
    case LB_SETCURSEL: {
        const auto result = DefSubclassProc(h, m, w, l);
        if (m == WM_SHOWWINDOW && !w) setRowHover(*a, h, {});
        else refreshRowHover(*a, h);
        return result;
    }
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        if (!a->pressedRowId.empty()) {
            a->pressedRowId.clear();
            invalidateRow(h, a->rowHover.index);
            if (m == WM_CANCELMODE && GetCapture() == h) ReleaseCapture();
        }
        return DefSubclassProc(h, m, w, l);
    default:
        return DefSubclassProc(h, m, w, l);
    }
}

}  // namespace et
