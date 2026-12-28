// M2 UI: 排序菜单 / 行右键菜单 / 删除恢复 / 移动 / 撤销 / 搜索 / 回收站 / 清单管理
#include "et_app.hpp"
#include "../domain/et_unicode.hpp"
#include <cwchar>
#include <cstdio>
#include <algorithm>

namespace et {

static int D(int dip) { return App::self ? dip2px(dip, App::self->dpi) : dip; }

std::string g_searchFold;   // 搜索词折叠缓存 (setSearchText 维护)

bool App::searchHit(const std::string& title8) const {
    if (search.empty()) return true;
    return title8.find(g_searchFold) != std::string::npos;
}

void App::setSearchText(const std::wstring& w) {
    dbLog("setSearchText len=%d", (int)w.size());
    search = w;
    g_searchFold = caseFoldUtf8(u16to8(w));
    rebuildRows();
    InvalidateRect(listBox, nullptr, TRUE);
}

// ---------- 排序 ----------
void App::setSortAsync(std::string listId, SortMode m) {
    postFire([listId, m, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        return CmdOutcome(svc.setSortMode(listId, m));
    });
}

void App::sortMenu(POINT pt) {
    const ListRow* l = activeList();
    if (!l) return;
    HMENU menu = CreatePopupMenu();
    SortMode modes[3] = { SortMode::Manual, SortMode::Priority, SortMode::Due };
    for (int i = 0; i < 3; i++) {
        std::wstring n = u8to16(sortModeLabel(modes[i]));
        InsertMenuW(menu, i, MF_BYPOSITION | MF_STRING |
                      ((l->sortMode == modes[i]) ? MF_CHECKED : 0), 4100 + i, n.c_str());
    }
    SetForegroundWindow(panel);
    int sel = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, panel, nullptr);
    DestroyMenu(menu);
    if (sel >= 4100 && sel - 4100 < 3) setSortAsync(l->id, modes[sel - 4100]);
}

// ---------- 删除 / 移动 / 行菜单 ----------
void App::deleteRowAt(int idx) {
    if (idx < 0 || idx >= (int)rows.size()) return;
    const TaskRow* t = snap.findTask(rows[(size_t)idx].id);
    if (!t) return;
    std::string tid = t->id;
    int steps = 0;
    if (t->isRoot())
        for (auto& x : snap.tasks)
            if (x.parentId && *x.parentId == tid && !x.removed()) steps++;
    if (t->isRoot() && steps > 0) {
        wchar_t q[128];
        swprintf(q, 128, L"删除将连同 %d 个步骤一起进入回收站。继续？", steps);
        if (MessageBoxW(panel, q, L"删除任务", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    }
    postFire([tid, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        int impact = 0;
        return CmdOutcome(svc.deleteTask(tid, true, impact));
    });
}

void App::moveTaskMenu(const std::string& taskId) {
    HMENU menu = CreatePopupMenu();
    int cmd = 0;
    std::vector<std::string> targets;
    for (auto& l : snap.lists) {
        if (!l.active() || l.id == activeListId) continue;
        std::wstring n = u8to16(l.name);
        InsertMenuW(menu, cmd, MF_BYPOSITION | MF_STRING, 4200 + cmd, n.c_str());
        targets.push_back(l.id);
        cmd++;
    }
    if (targets.empty()) {
        MessageBoxW(panel, L"没有其他活动清单可作为目标", L"移动任务", MB_OK | MB_ICONINFORMATION);
        return;
    }
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(panel);
    int sel = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, panel, nullptr);
    DestroyMenu(menu);
    if (sel >= 4200 && sel - 4200 < (int)targets.size()) {
        std::string dst = targets[(size_t)(sel - 4200)];
        postFire([taskId, dst, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
            Services svc(st, *ids, *clk);
            return CmdOutcome(svc.moveTask(taskId, dst));
        });
    }
}

void App::taskMenuAt(int rowIdx, POINT pt) {
    if (rowIdx < 0 || rowIdx >= (int)rows.size()) return;
    const Row& r = rows[(size_t)rowIdx];
    const TaskRow* t = snap.findTask(r.id);
    if (!t) return;
    bool isRoot = t->isRoot();
    std::string tid = t->id;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 4301, L"编辑…");
    if (isRoot) AppendMenuW(menu, MF_STRING, 4302, L"添加子任务");
    if (isRoot) AppendMenuW(menu, MF_STRING, 4303, L"移动到…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 4304, L"删除 (回收站)");
    SetForegroundWindow(panel);
    int sel = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, panel, nullptr);
    DestroyMenu(menu);
    switch (sel) {
    case 4301: editTaskAt(rowIdx); break;
    case 4302: newTask(tid); break;
    case 4303: moveTaskMenu(tid); break;
    case 4304: deleteRowAt(rowIdx); break;
    }
}

// ---------- 撤销 / 微调 ----------
void App::undoToggle() {
    if (undoGroup.empty() || GetTickCount() > undoDeadline) {
        undoGroup.clear();
        return;   // 无可撤销 (规格: 5 秒窗口, 过期即失效)
    }
    std::vector<TaskRow> g = undoGroup;
    undoGroup.clear();
    postFire([g, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        return CmdOutcome(svc.undoToggle(g));
    });
}

void App::nudge(int dir) {
    int cur = (int)SendMessageW(listBox, LB_GETCURSEL, 0, 0);
    if (cur < 0 || cur >= (int)rows.size()) return;
    if (rows[(size_t)cur].kind != 0) return;
    std::string tid = rows[(size_t)cur].id;
    postFire([tid, dir, ids = &ids, clk = &clock](Store& st, int64_t) -> CmdOutcome {
        Services svc(st, *ids, *clk);
        return CmdOutcome(svc.nudgeTask(tid, dir));
    });
}

// ---------- 回收站对话框 ----------
struct TrashDlg {
    App* app;
    HWND list = nullptr;
    std::vector<std::string> ids;   // 与 list 行一一对应
};
static TrashDlg* g_trash = nullptr;

static void trashReload(TrashDlg* d) {
    SendMessageW(d->list, LB_RESETCONTENT, 0, 0);
    d->ids.clear();
    for (auto& t : d->app->snap.tasks) {
        if (!t.removed()) continue;
        // 根 + 父未删的步骤 (父已删的步骤随根一起恢复, 不单独列)
        bool parentGone = false;
        if (!t.isRoot()) {
            const TaskRow* p = d->app->snap.findTask(*t.parentId);
            parentGone = !p || p->removed();
        }
        if (parentGone && !t.isRoot()) continue;
        wchar_t buf[300];
        std::string ln;
        if (const ListRow* l = d->app->snap.findList(t.listId)) ln = l->name;
        // deletedAt 是 unix ms -> 转本地
        ULARGE_INTEGER ul; ul.QuadPart = (ULONGLONG)*t.deletedAt * 10000ULL + 116444736000000000ULL;
        FILETIME ft{ ul.LowPart, ul.HighPart };
        SYSTEMTIME su; FileTimeToSystemTime(&ft, &su);
        SYSTEMTIME sl; TzSpecificLocalTimeToSystemTime(nullptr, &su, &sl);
        swprintf(buf, 300, L"%hs — %hs · %02d月%02d日 %02d:%02d",
                 t.title.c_str(), ln.c_str(), sl.wMonth, sl.wDay, sl.wHour, sl.wMinute);
        SendMessageW(d->list, LB_ADDSTRING, 0, (LPARAM)buf);
        d->ids.push_back(t.id);
    }
    if (!d->ids.empty()) SendMessageW(d->list, LB_SETCURSEL, 0, 0);
}

static LRESULT CALLBACK TrashProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    TrashDlg* d = g_trash;
    if (!d) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_APP_DB:
        d->app->drainResults();
        trashReload(d);
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_COMMAND: {
        int sel = (int)SendMessageW(d->list, LB_GETCURSEL, 0, 0);
        std::string tid = (sel >= 0 && sel < (int)d->ids.size()) ? d->ids[(size_t)sel] : "";
        switch (LOWORD(w)) {
        case 1:   // 恢复
            if (!tid.empty()) {
                std::string id = tid;
                d->app->postFire([id, ids = &d->app->ids, clk = &d->app->clock](Store& st, int64_t) -> CmdOutcome {
                    Services svc(st, *ids, *clk);
                    return CmdOutcome(svc.restoreTask(id));
                });
            }
            break;
        case 2: { // 彻底删除
            if (!tid.empty()) {
                if (MessageBoxW(h, L"彻底删除后不可恢复。继续？", L"回收站",
                                MB_OKCANCEL | MB_ICONWARNING) == IDOK) {
                    std::string id = tid;
                    d->app->postFire([id, ids = &d->app->ids, clk = &d->app->clock](Store& st, int64_t) -> CmdOutcome {
                        Services svc(st, *ids, *clk);
                        return CmdOutcome(svc.purgeTask(id));
                    });
                }
            }
        } break;
        case 3: DestroyWindow(h); break;
        }
        // 双击 = 恢复
        if (HIWORD(w) == LBN_DBLCLK && !tid.empty()) {
            std::string id = tid;
            d->app->postFire([id, ids = &d->app->ids, clk = &d->app->clock](Store& st, int64_t) -> CmdOutcome {
                Services svc(st, *ids, *clk);
                return CmdOutcome(svc.restoreTask(id));
            });
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

void App::trashDialog() {
    if (g_trash) { SetForegroundWindow(GetAncestor(g_trash->list, GA_ROOT)); return; }
    static bool reg = false;
    WNDCLASSW wc{};
    wc.lpfnWndProc = TrashProc; wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"EdgeTasksTrash";
    if (!reg) { RegisterClassW(&wc); reg = true; }
    TrashDlg dd; dd.app = this;
    g_trash = &dd;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"EdgeTasksTrash", L"回收站",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                             0, 0, D(460), D(380), panel, nullptr, inst, nullptr);
    RECT rc; GetWindowRect(h, &rc);
    int ww = rc.right - rc.left, hh = rc.bottom - rc.top;
    POINT sp{ 0, 0 }; ClientToScreen(panel, &sp);
    RECT pr; GetWindowRect(panel, &pr);
    MoveWindow(h, (pr.left + pr.right) / 2 - ww / 2, (pr.top + pr.bottom) / 2 - hh / 2, ww, hh, TRUE);
    dd.list = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                              WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY,
                              D(12), D(12), D(424), D(260), h, (HMENU)10, inst, nullptr);
    int by = D(286);
    auto mkBtn = [&](const wchar_t* txt, int x, int id, bool def = false) {
        HWND b = CreateWindowExW(0, L"BUTTON", txt,
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | (def ? BS_DEFPUSHBUTTON : 0),
                                 D(x), D(by), D(86), D(30), h, (HMENU)(INT_PTR)id, inst, nullptr);
        SendMessageW(b, WM_SETFONT, (WPARAM)fBody, TRUE);
    };
    mkBtn(L"恢复", 12, 1, true);
    mkBtn(L"彻底删除", 106, 2);
    mkBtn(L"关闭", 338, 3);
    trashReload(&dd);
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    SetFocus(dd.list);
    // 模态循环 (处理面板 WM_APP_DB 转发: 消息按 hwnd 走, 这里泵全部)
    EnableWindow(panel, FALSE);
    BOOL quit = FALSE;
    MSG msg;
    while (!quit) {
        if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = TRUE; break; }
            if (msg.message == WM_APP_DB) { drainResults(); trashReload(&dd); continue; }
            if (!IsDialogMessageW(h, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        } else {
            if (!IsWindow(h)) break;
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT);
        }
    }
    EnableWindow(panel, TRUE);
    g_trash = nullptr;
}

// ---------- 清单管理对话框 ----------
struct MgmtDlg {
    App* app;
    HWND list = nullptr;
    std::vector<std::string> ids;
};
static MgmtDlg* g_mgmt = nullptr;

static void mgmtReload(MgmtDlg* d) {
    SendMessageW(d->list, LB_RESETCONTENT, 0, 0);
    d->ids.clear();
    std::vector<const ListRow*> all;
    for (auto& l : d->app->snap.lists) all.push_back(&l);
    std::stable_sort(all.begin(), all.end(), [](const ListRow* a, const ListRow* b) {
        return a->position < b->position; });
    for (const ListRow* l : all) {
        int cnt = 0;
        for (auto& t : d->app->snap.tasks)
            if (t.listId == l->id && !t.removed()) cnt++;
        wchar_t buf[160];
        swprintf(buf, 160, L"%hs  ·  %d 项%s%s", l->name.c_str(), cnt,
                 l->active() ? L"" : L"  [已归档]",
                 l->id == d->app->activeListId ? L"  ●当前" : L"");
        SendMessageW(d->list, LB_ADDSTRING, 0, (LPARAM)buf);
        d->ids.push_back(l->id);
    }
    if (!d->ids.empty()) SendMessageW(d->list, LB_SETCURSEL, 0, 0);
}

static LRESULT CALLBACK MgmtProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    MgmtDlg* d = g_mgmt;
    if (!d) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_COMMAND: {
        int sel = (int)SendMessageW(d->list, LB_GETCURSEL, 0, 0);
        std::string lid = (sel >= 0 && sel < (int)d->ids.size()) ? d->ids[(size_t)sel] : "";
        App* app = d->app;
        auto post = [&](std::function<CmdOutcome(Store&, int64_t)> fn) {
            app->postFire(std::move(fn));
        };
        auto ids = &app->ids; auto clk = &app->clock;
        switch (LOWORD(w)) {
        case 1: if (!lid.empty()) post([lid, ids, clk](Store& st, int64_t) { Services s(st, *ids, *clk); return CmdOutcome(s.reorderList(lid, -1)); }); break;
        case 2: if (!lid.empty()) post([lid, ids, clk](Store& st, int64_t) { Services s(st, *ids, *clk); return CmdOutcome(s.reorderList(lid, +1)); }); break;
        case 3: if (!lid.empty()) post([lid, ids, clk](Store& st, int64_t) { Services s(st, *ids, *clk); return CmdOutcome(s.archiveList(lid, true)); }); break;
        case 4: if (!lid.empty()) post([lid, ids, clk](Store& st, int64_t) { Services s(st, *ids, *clk); return CmdOutcome(s.archiveList(lid, false)); }); break;
        case 5:
            if (!lid.empty()) {
                if (MessageBoxW(h, L"仅可删除不含任何任务的清单。删除该清单？", L"删除清单",
                                MB_OKCANCEL | MB_ICONWARNING) == IDOK)
                    post([lid, ids, clk](Store& st, int64_t) {
                        Services s(st, *ids, *clk); int imp = 0;
                        return CmdOutcome(s.deleteList(lid, true, imp)); });
            }
            break;
        case 6: {
            FormTarget ft; ft.listOp = FormTarget::CreateList;
            std::wstring name, err;
            showPrompt(app, h, app->dpi, L"新建清单", L"清单名称 (1-30 字)", name, err, ft);
            if (!err.empty()) MessageBoxW(h, err.c_str(), L"拾边清单", MB_OK | MB_ICONWARNING);
        } break;
        case 7: DestroyWindow(h); break;
        }
        if (HIWORD(w) == LBN_DBLCLK && !lid.empty())
            post([lid, ids, clk](Store& st, int64_t) { Services s(st, *ids, *clk); return CmdOutcome(s.selectList(lid)); });
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

void App::manageLists() {
    if (g_mgmt) { SetForegroundWindow(GetAncestor(g_mgmt->list, GA_ROOT)); return; }
    static bool reg = false;
    WNDCLASSW wc{};
    wc.lpfnWndProc = MgmtProc; wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"EdgeTasksMgmt";
    if (!reg) { RegisterClassW(&wc); reg = true; }
    MgmtDlg dd; dd.app = this;
    g_mgmt = &dd;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"EdgeTasksMgmt", L"管理清单",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                             0, 0, D(460), D(420), panel, nullptr, inst, nullptr);
    RECT rc; GetWindowRect(h, &rc);
    int ww = rc.right - rc.left, hh = rc.bottom - rc.top;
    RECT pr; GetWindowRect(panel, &pr);
    MoveWindow(h, (pr.left + pr.right) / 2 - ww / 2, (pr.top + pr.bottom) / 2 - hh / 2, ww, hh, TRUE);
    dd.list = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                              WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY,
                              D(12), D(12), D(424), D(300), h, (HMENU)10, inst, nullptr);
    int by = D(326);
    auto mkBtn = [&](const wchar_t* txt, int x, int id, bool def = false) {
        HWND b = CreateWindowExW(0, L"BUTTON", txt,
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON | (def ? BS_DEFPUSHBUTTON : 0),
                                 D(x), D(by), D(72), D(30), h, (HMENU)(INT_PTR)id, inst, nullptr);
        SendMessageW(b, WM_SETFONT, (WPARAM)fBody, TRUE);
    };
    mkBtn(L"上移", 12, 1);
    mkBtn(L"下移", 90, 2);
    mkBtn(L"归档", 168, 3);
    mkBtn(L"取消归档", 246, 4);
    mkBtn(L"删除", 344, 5);
    // 第二行: 新建 / 关闭
    HWND bNew = CreateWindowExW(0, L"BUTTON", L"新建清单",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                D(12), D(by + 38), D(90), D(30), h, (HMENU)6, inst, nullptr);
    SendMessageW(bNew, WM_SETFONT, (WPARAM)fBody, TRUE);
    HWND bClose = CreateWindowExW(0, L"BUTTON", L"关闭",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                  D(346), D(by + 38), D(90), D(30), h, (HMENU)7, inst, nullptr);
    SendMessageW(bClose, WM_SETFONT, (WPARAM)fBody, TRUE);
    mgmtReload(&dd);
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    SetFocus(dd.list);
    EnableWindow(panel, FALSE);
    BOOL quit = FALSE;
    MSG msg;
    while (!quit) {
        if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = TRUE; break; }
            if (msg.message == WM_APP_DB) { drainResults(); mgmtReload(&dd); continue; }
            if (!IsDialogMessageW(h, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        } else {
            if (!IsWindow(h)) break;
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT);
        }
    }
    EnableWindow(panel, TRUE);
    g_mgmt = nullptr;
    refresh();
}

}  // namespace et
