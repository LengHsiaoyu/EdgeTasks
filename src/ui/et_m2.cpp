// M2 UI: 排序菜单 / 行右键菜单 / 删除恢复 / 移动 / 撤销 / 搜索 / 回收站 / 清单管理
#include "et_app.hpp"
#include "../domain/et_unicode.hpp"
#include <cwchar>
#include <cstdio>
#include <algorithm>

namespace et {

static int D(int dip) { return App::self ? dip2px(dip, App::self->dpi) : dip; }

bool App::searchHit(const std::string& title8) const {
    // return title8.find(g_searchFold) != std::string::npos; 旧版只折叠了搜索词。
    return searchFold.empty() || caseFoldUtf8(nfc(title8)).find(searchFold) != std::string::npos;
}

void App::setSearchText(const std::wstring& w) {
    dbLog("setSearchText len=%d", (int)w.size());
    searchFold = caseFoldUtf8(nfc(trimUnicode(u16to8(w))));
    if (listBox) rebuildRows();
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
    const std::string listId = l->id;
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
    // 菜单期间 worker 回包可能替换 snap；不再读取 l->id。
    if (sel >= 4100 && sel - 4100 < 3) setSortAsync(listId, modes[sel - 4100]);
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
        // 旧版 MessageBoxW 与主界面风格不同。
        if (showThemedChoice(panel,dpi,darkTheme,L"移到回收站？",q,L"删除任务") != 1) return;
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
        DestroyMenu(menu);
        // MessageBoxW(panel, L"没有其他活动清单可作为目标", L"移动任务", MB_OK | MB_ICONINFORMATION);
        showThemedChoice(panel,dpi,darkTheme,L"移动任务",L"没有其他活动清单可作为目标。",nullptr);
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
    // 菜单期间行可能重排，操作绑定弹出时的任务 ID，不绑定旧行号。
    auto it = std::find_if(rows.begin(), rows.end(), [&](const Row& row) { return row.id == tid; });
    if (it == rows.end()) return;
    rowIdx = (int)(it - rows.begin());
    switch (sel) {
    case 4301: editTaskAt(rowIdx); break;
    case 4302: newTask(tid); break;
    case 4303: moveTaskMenu(tid); break;
    case 4304: deleteRowAt(rowIdx); break;
    }
}

// ---------- 撤销 / 微调 ----------
void App::undoToggle() {
    // if (undoGroup.empty() || GetTickCount() > undoDeadline) ... 见 worker::postUndo 的提交顺序校验。
    if (!exiting) db.postUndo(clock);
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
struct TrashEntry {
    std::string id;
    bool isList;
    bool operator==(const TrashEntry&) const = default;
};
struct TrashDlg {
    App* app;
    HWND list = nullptr;
    HWND days = nullptr, restore = nullptr, purge = nullptr;
    std::vector<TrashEntry> entries;
};
static TrashDlg* g_trash = nullptr;

static std::optional<TrashEntry> trashSelection(const TrashDlg& d) {
    const auto sel = SendMessageW(d.list, LB_GETCURSEL, 0, 0);
    if (sel < 0 || static_cast<size_t>(sel) >= d.entries.size()) return std::nullopt;
    return d.entries[static_cast<size_t>(sel)];
}

static void trashUpdateActions(const TrashDlg& d) {
    const bool selected = trashSelection(d).has_value();
    EnableWindow(d.restore, selected);
    EnableWindow(d.purge, selected);
}

static void trashReload(TrashDlg* d) {
    const auto selection = trashSelection(*d);
    SendMessageW(d->list, LB_RESETCONTENT, 0, 0);
    d->entries.clear();
    int position = 0;
    auto add = [&](TrashEntry entry, const std::wstring& text) {
        const auto i = SendMessageW(d->list, LB_ADDSTRING, 0, (LPARAM)text.c_str());
        if (i < 0) return;
        if (selection && entry == *selection) position = static_cast<int>(i);
        d->entries.push_back(std::move(entry));
    };
    for (const auto& list : d->app->snap.lists) {
        if (!list.removed()) continue;
        add({list.id, true}, L"[清单] " + u8to16(list.name) + L" · " + formatDueForEdit(*list.deletedAt));
    }
    for (auto& t : d->app->snap.tasks) {
        if (!t.removed()) continue;
        const auto* list = d->app->snap.findList(t.listId);
        if (!list || list->removed()) continue;
        // 根 + 父未删的步骤 (父已删的步骤随根一起恢复, 不单独列)
        bool parentGone = false;
        if (!t.isRoot()) {
            const TaskRow* p = d->app->snap.findTask(*t.parentId);
            parentGone = !p || p->removed();
        }
        if (parentGone && !t.isRoot()) continue;
        // %hs 用系统代码页解释 UTF-8，会产生乱码或转码失败。
        add({t.id, false}, L"[任务] " + u8to16(t.title) + L" — " + u8to16(list->name) + L" · " + formatDueForEdit(*t.deletedAt));
    }
    if (!d->entries.empty()) SendMessageW(d->list, LB_SETCURSEL, position, 0);
    trashUpdateActions(*d);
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
        auto* app = d->app;
        const auto entry = trashSelection(*d);
        const auto command = LOWORD(w);
        if (command == 10 && HIWORD(w) == LBN_SELCHANGE) trashUpdateActions(*d);
        switch (command == 10 && HIWORD(w) == LBN_DBLCLK ? 1 : command) {
        case 1:   // 恢复
            if (!entry || app->exiting) break;
            if (entry->isList) {
                app->postFire([id = entry->id, ids = &app->ids, clk = &app->clock](Store& st, int64_t) -> CmdOutcome {
                    CmdOutcome out(Services(st, *ids, *clk).restoreList(id));
                    out.invalidateUndo = true;
                    return out;
                });
            } else app->db.postRestore(entry->id, app->clock);
            break;
        case 2: { // 彻底删除
            if (!entry || app->exiting) break;
            const auto revision = app->uiRevision;
            const wchar_t* title = entry->isList ? L"永久删除清单？" : L"永久删除任务？";
            const wchar_t* text = entry->isList ? L"清单及其中所有任务和步骤将被永久删除，无法恢复。" :
                                                 L"任务及所属步骤将被永久删除，无法恢复。";
            const auto confirmed = showThemedChoice(h, app->dpi, app->darkTheme, title, text, L"永久删除");
            if (app->exiting || !IsWindow(h)) break;
            // 嵌套确认窗可能已消费数据库通知（例如运行中的自动清理）。
            trashReload(d);
            if (confirmed != 1) break;
            app->postFire([entry = *entry, ids = &app->ids, clk = &app->clock, revision](Store& st, int64_t rev) -> CmdOutcome {
                if (revision != rev)
                    return CmdOutcome(Error{ErrKind::Validation, "trash.confirmChanged", "数据已变更，请重新确认删除", {}});
                Services svc(st, *ids, *clk);
                return CmdOutcome(entry.isList ? svc.purgeList(entry.id) : svc.purgeTask(entry.id));
            });
        } break;
        case 3: DestroyWindow(h); break;
        case 4: {
            if (app->exiting) break;
            const auto length = GetWindowTextLengthW(d->days);
            wchar_t input[8]{};
            int days = 0;
            bool valid = length > 0 && length <= 5 && GetWindowTextW(d->days, input, 8) == length;
            for (int i = 0; valid && i < length; ++i) {
                valid = input[i] >= L'0' && input[i] <= L'9';
                if (valid) days = days * 10 + (input[i] - L'0');
            }
            if (!valid || days > kMaxTrashRetentionDays) {
                showThemedChoice(h, app->dpi, app->darkTheme, L"保留天数无效", L"请输入 0 至 36500 的整数，0 为永久保留。", nullptr);
                if (IsWindow(h)) trashReload(d);
                break;
            }
            app->postFire([days, ids = &app->ids, clk = &app->clock](Store& st, int64_t) -> CmdOutcome {
                return CmdOutcome(Services(st, *ids, *clk).setTrashRetentionDays(days));
            });
        } break;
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
    DialogSkin skin(fitDialogDpi(panel,dpi,336,376), darkTheme, L"回收站", L"恢复误删的清单或任务，或将其永久删除。");
#if 0  // 原生标题栏与按钮布局保留供对照。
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
#endif
    HWND h = createSkinnedPopup(panel,inst,L"EdgeTasksTrash",L"回收站",skin.px(336),skin.px(376));
    if (!h) { g_trash = nullptr; return; }
    skin.attach(h);
    dd.list = skin.control(L"LISTBOX",L"",WS_VSCROLL|WS_TABSTOP|LBS_NOTIFY|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT,22,80,292,162,10);
    skin.styleList(dd.list);
    skin.label(L"保留天数（0 为永久）",22,258,151,28);
    dd.days = skin.control(L"EDIT",L"",WS_TABSTOP|WS_BORDER|ES_NUMBER|ES_AUTOHSCROLL,178,252,56,30,11);
    SetWindowTextW(dd.days, std::to_wstring(trashRetentionDays(snap)).c_str());
    skin.button(L"保存",4,242,252,72,30);
    skin.label(L"保存时将自动清理已到期项目。",22,290,292,22);
    dd.restore = skin.button(L"恢复",1,20,326,78,34,true);
    dd.purge = skin.button(L"永久删除",2,106,326,90,34);
    skin.button(L"关闭",3,246,326,70,34);
    trashReload(&dd);
    // 旧实现直接禁用主窗口；内嵌后只禁用其他控件，保留数据库通知。
    runEmbeddedModal(h,dd.list,[&](const MSG& msg) {
        if (msg.message!=WM_APP_DB) return false;
        drainResults();
        if (IsWindow(h)) trashReload(&dd);
        return true;
    });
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
    for (auto& l : d->app->snap.lists) if (!l.removed()) all.push_back(&l);
    std::stable_sort(all.begin(), all.end(), [](const ListRow* a, const ListRow* b) {
        return a->position < b->position; });
    for (const ListRow* l : all) {
        int cnt = 0;
        for (auto& t : d->app->snap.tasks)
            if (t.listId == l->id && !t.removed()) cnt++;
        auto text = u8to16(l->name) + L"  ·  " + std::to_wstring(cnt) + L" 项";
        if (!l->active()) text += L"  [已归档]";
        if (l->id == d->app->activeListId) text += L"  ●当前";
        if (SendMessageW(d->list, LB_ADDSTRING, 0, (LPARAM)text.c_str()) >= 0)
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
        case 5: {
            if (lid.empty() || app->exiting) break;
            const auto* list = app->snap.findList(lid);
            if (!list) break;
            const auto revision = app->uiRevision;
            // 清单整体进入回收站，确认计入原先已删除的任务及步骤。
            const int impact = static_cast<int>(std::count_if(app->snap.tasks.begin(), app->snap.tasks.end(),
                [&](const TaskRow& task) { return task.listId == lid; }));
            const auto title = L"删除「" + u8to16(list->name) + L"」？";
            const auto warning = impact == 0 ? std::wstring(L"空清单将移入回收站，可在到期前恢复。") :
                L"清单及其中 " + std::to_wstring(impact) + L" 项（含步骤、已删除任务）将移入回收站。";
            const auto confirmed = showThemedChoice(h, app->dpi, app->darkTheme, title.c_str(), warning.c_str(), L"移入回收站");
            if (app->exiting || !IsWindow(h)) break;
            if (app->uiRevision != revision) mgmtReload(d);
            if (confirmed != 1) break;
            post([lid, ids, clk, impact, revision](Store& st, int64_t currentRevision) -> CmdOutcome {
                // 模态确认期间可能有其他提交，即使行数没变也不能沿用旧确认。
                if (currentRevision != revision)
                    return CmdOutcome(Error{ErrKind::Validation, "list.confirmChanged",
                                            "数据已变更，请重新确认删除", {}});
                Services s(st, *ids, *clk);
                int actualImpact = 0;
                return CmdOutcome(s.deleteList(lid, true, actualImpact, impact));
            });
        } break;
        case 6: {
            FormTarget ft; ft.listOp = FormTarget::CreateList;
            std::wstring name, err;
            if (showPrompt(app, h, app->dpi, L"新建清单", L"清单名称 (1-30 字)", name, err, ft))
                mgmtReload(d);  // 表单等待可能已消费 WM_APP_DB。
            else if (!err.empty() && IsWindow(h)) showThemedChoice(h,app->dpi,app->darkTheme,L"操作未完成",err.c_str(),nullptr);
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
    DialogSkin skin(fitDialogDpi(panel,dpi,336,376), darkTheme, L"管理清单", L"调整顺序、归档或新建清单。");
#if 0  // 原生标题栏与按钮布局保留供对照。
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
#endif
    HWND h = createSkinnedPopup(panel,inst,L"EdgeTasksMgmt",L"管理清单",skin.px(336),skin.px(376));
    if (!h) { g_mgmt = nullptr; return; }
    skin.attach(h);
    dd.list = skin.control(L"LISTBOX",L"",WS_VSCROLL|WS_TABSTOP|LBS_NOTIFY|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT,22,80,292,192,10);
    skin.styleList(dd.list);
    skin.button(L"上移",1,20,283,49,32);
    skin.button(L"下移",2,73,283,49,32);
    skin.button(L"归档",3,126,283,49,32);
    skin.button(L"取消归档",4,179,283,72,32);
    skin.button(L"删除",5,255,283,61,32);
    skin.button(L"新建清单",6,20,327,100,32,true);
    skin.button(L"关闭",7,246,327,70,32);
    mgmtReload(&dd);
    runEmbeddedModal(h,dd.list,[&](const MSG& msg) {
        if (msg.message!=WM_APP_DB) return false;
        drainResults();
        if (IsWindow(h)) mgmtReload(&dd);
        return true;
    });
    g_mgmt = nullptr;
    refresh();
}

}  // namespace et
