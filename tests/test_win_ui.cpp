#include "ui/et_app.hpp"
#include "application/et_markdown.hpp"
#include "app_version.h"
#include "test_util.hpp"
#include <commctrl.h>
#include <atomic>
#include <filesystem>
#include <fstream>

using namespace et;

static void test_due_text() {
    std::wstring err;
    std::optional<int64_t> value, expected;
    CHECK(parseDueText(L"今天 18:00", expected, err));
    CHECK(parseDueText(L"18:00", value, err));
    CHECK_EQ(value, expected);
    CHECK(parseDueText(L"  今天  18：00  ", value, err));
    CHECK_EQ(value, expected);
    CHECK(!parseDueText(L"今天 12:", value, err));
    CHECK(!parseDueText(L"今天 9:00", value, err));
    CHECK(!parseDueText(L"2026-02-29 18:00", value, err));
    CHECK(parseDueText(L"2026-12-30", value, err));
    CHECK(parseDueText(L"2026-12-30 00:00", expected, err));
    CHECK_EQ(value, expected);
    CHECK(parseDueText(L"2028-02-29 18:00", value, err));
    CHECK(value.has_value());
    if (value) {
        auto text = formatDueForEdit(*value);
        CHECK_EQ(text, L"2028-02-29 18:00");
        CHECK(parseDueText(text, expected, err));
        CHECK_EQ(value, expected);
    }
    CHECK(parseDueText(L" \t\u3000", value, err));
    CHECK(!value.has_value());
    CHECK(!parseDueText(std::wstring(1, static_cast<wchar_t>(0xd800)), value, err));
}

static void test_search() {
    App app;
    app.setSearchText(L"REPORT");
    CHECK(app.searchHit("实验 Report"));
    CHECK(!app.searchHit("另一个任务"));
    app.setSearchText(L"Cafe\u0301");
    CHECK(app.searchHit("CAFé 记录"));
    app.setSearchText(L"");
    CHECK(app.searchHit("其他"));
}

static void test_selection_tracks_task_across_reorder() {
    App app;
    app.listBox = CreateWindowExW(0, L"LISTBOX", L"", WS_POPUP, 0, 0, 250, 300,
                                 nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(app.listBox != nullptr);
    if (!app.listBox) return;
    ListRow list;
    list.id = app.activeListId = "list";
    app.snap.lists.push_back(list);
    TaskRow a, b;
    a.id = "a"; a.listId = list.id; a.title = "A"; a.position = 0;
    b.id = "b"; b.listId = list.id; b.title = "B"; b.position = 1;
    app.snap.tasks = {a, b};
    app.rebuildRows();
    CHECK_EQ(SendMessageW(app.listBox, LB_SETCURSEL, 1, 0), 1);
    app.snap.tasks[0].position = 1;
    app.snap.tasks[1].position = 0;
    app.rebuildRows();
    CHECK_EQ(app.rows.front().id, "b");
    CHECK_EQ(SendMessageW(app.listBox, LB_GETCURSEL, 0, 0), 0);
    app.setSearchText(L"A");
    CHECK_EQ(SendMessageW(app.listBox, LB_GETCURSEL, 0, 0), LB_ERR);
    DestroyWindow(app.listBox);
}

static void test_wait_reads_completed_request_without_notification() {
    App app;
    // 没有可供 worker 通知的 HWND；只测试完成队列，不创建文件。
    CHECK(app.db.start(&app.store, &app.ids, nullptr));
    auto req = app.db.post([](Store&, int64_t) { return CmdOutcome(DbSnapshot{}, "finished"); });
    app.db.stop();  // 确保请求已经完成，且未被取出。
    DbDone done;
    CHECK(app.waitReq(req, 50, done));
    CHECK_EQ(done.reqId, req);
    CHECK_EQ(done.out.note, "finished");
}

static void test_title_buttons_are_clickable() {
    App app;
    HWND panel = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 240, 180,
                                 nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(panel != nullptr);
    if (!panel) return;
    app.zones = {{RECT{120, 5, 150, 35}, App::Z_MENU},
                 {RECT{150, 5, 180, 35}, App::Z_MIN},
                 {RECT{180, 5, 210, 35}, App::Z_CLOSE}};
    auto hit = [&](LONG x) {
        POINT p{x, 14};
        ClientToScreen(panel, &p);
        return app.onPanel(panel, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y));
    };
    CHECK_EQ(hit(60), HTCAPTION);
    CHECK_EQ(hit(130), HTCLIENT);
    CHECK_EQ(hit(160), HTCLIENT);
    CHECK_EQ(hit(190), HTCLIENT);
    DestroyWindow(panel);
}

struct WorkerFixture {
    std::filesystem::path dir;
    WinUuid ids;
    FixedClock clock{1000};
    Store store;
    static inline std::atomic<ULONGLONG> tick{1000};
    DbWorker db{[]() { return tick.load(); }};
    std::string root, other, list;

    bool start(bool withStep = false, bool startWorker = true) {
        tick = 1000;
        auto id = ids.newId();
        if (id.empty()) return false;
        // current_path() 在 WSL interop 可能是 UNC；SQLite 测试用 Windows 本地隔离目录。
        auto path = std::filesystem::temp_directory_path() / ("edgetasks-worker-test-" + id);
        if (!std::filesystem::create_directory(path)) return false;
        dir = std::move(path);
        auto opened = store.open(u16to8(dir.wstring()), ids);
        if (!opened.ok()) {
            std::printf("worker fixture open: %s\n", opened.error().code.c_str());
            return false;
        }
        auto snap = store.loadSnapshot();
        if (!snap.ok()) return false;
        list = snap->lists.front().id;
        Services svc(store, ids, clock);
        Services::TaskForm form; form.title = "Root";
        if (!svc.addTask(list, {}, form, root).ok()) return false;
        form.title = "Other";
        if (!svc.addTask(list, {}, form, other).ok()) return false;
        if (withStep) {
            std::string step;
            if (!svc.addTask(list, root, form, step).ok()) return false;
        }
        return !startWorker || db.start(&store, &ids, nullptr);
    }

    ~WorkerFixture() {
        db.stop();
        store.close();
        std::error_code ec;
        if (!dir.empty()) std::filesystem::remove_all(dir, ec);
    }

    DbDone wait(uint64_t req) {
        DbDone done;
        CHECK(db.wait(req, 3000, done));
        return done;
    }

    uint64_t rename(std::string id, std::string title) {
        return db.post([this, id = std::move(id), title = std::move(title)](Store& st, int64_t) {
            Services svc(st, ids, clock);
            Services::TaskForm form; form.title = title;
            return CmdOutcome(svc.editTask(id, form));
        });
    }
};

static void test_worker_cleans_trash_on_startup_and_interval() {
    WorkerFixture f;
    if (!f.start(false,false)) { CHECK(false); return; }
    Services svc(f.store,f.ids,f.clock);
    int impact=0;
    CHECK(svc.deleteTask(f.root,true,impact).ok());
    f.clock.ms+=86400000;
    CHECK(svc.deleteTask(f.other,true,impact).ok());
    struct Clock : IClock {
        std::atomic<int64_t> time{0};
        int64_t nowMs() const override { return time.load(); }
    } clock;
    clock.time=1000+30LL*86400000;
    if (!f.db.start(&f.store,&f.ids,nullptr,&clock,std::chrono::milliseconds(30))) { CHECK(false); return; }
    auto wait=[&] {
        DbDone done;
        const auto end=GetTickCount64()+3000;
        while (!f.db.drainOne(done) && GetTickCount64()<end) Sleep(5);
        return done;
    };
    const auto startup=wait();
    CHECK(startup.reqId && startup.revision==1 && startup.out.snap.ok());
    CHECK(startup.out.snap.ok() && !startup.out.snap->findTask(f.root) && startup.out.snap->findTask(f.other));
    clock.time+=86400000;
    const auto periodic=wait();
    CHECK(periodic.reqId && periodic.revision==2 && periodic.out.snap.ok());
    CHECK(periodic.out.snap.ok() && !periodic.out.snap->findTask(f.other));
    f.db.stop();
}

static void test_worker_undo_allows_unrelated_edit() {
    WorkerFixture f;
    if (!f.start()) { CHECK(false); return; }
    auto completed = f.wait(f.db.postToggle(f.root, true, f.clock));
    CHECK(completed.out.snap.ok());
    CHECK(f.wait(f.rename(f.other, "Unrelated edit")).out.snap.ok());
    WorkerFixture::tick = 5999;
    auto undone = f.wait(f.db.postUndo(f.clock));
    CHECK(undone.out.snap.ok() && !undone.out.snap->findTask(f.root)->done());
    CHECK(undone.out.snap.ok() && undone.out.snap->findTask(f.other)->title == "Unrelated edit");
}

static void test_worker_noop_does_not_extend_undo_window() {
    WorkerFixture f;
    if (!f.start()) { CHECK(false); return; }
    WorkerFixture::tick = 0xffffffffULL - 1000;
    CHECK(f.wait(f.db.postToggle(f.root, true, f.clock)).out.snap.ok());
    WorkerFixture::tick += 4000;
    CHECK(f.wait(f.db.postToggle(f.root, true, f.clock)).out.snap.ok());
    WorkerFixture::tick += 1000;
    auto expired = f.wait(f.db.postUndo(f.clock));
    CHECK(!expired.out.snap.ok() && expired.out.snap.error().code == "undo.empty");
}

static void test_worker_undo_does_not_return_after_edit_and_revert() {
    WorkerFixture f;
    if (!f.start()) { CHECK(false); return; }
    CHECK(f.wait(f.db.postToggle(f.root, true, f.clock)).out.snap.ok());
    auto edit = f.rename(f.root, "Edited");
    auto revert = f.rename(f.root, "Root");
    auto undo = f.db.postUndo(f.clock);
    CHECK(f.wait(edit).out.snap.ok());
    CHECK(f.wait(revert).out.snap.ok());
    auto invalid = f.wait(undo);
    CHECK(!invalid.out.snap.ok() && invalid.out.snap.error().code == "undo.empty");
}

static void test_worker_restore_invalidates_queued_undo() {
    WorkerFixture f;
    if (!f.start()) { CHECK(false); return; }
    auto del = f.db.post([&f](Store& st, int64_t) {
        Services svc(st, f.ids, f.clock);
        int impact = 0;
        return CmdOutcome(svc.deleteTask(f.other, false, impact));
    });
    CHECK(f.wait(del).out.snap.ok());
    CHECK(f.wait(f.db.postToggle(f.root, true, f.clock)).out.snap.ok());
    auto restore = f.db.postRestore(f.other, f.clock);
    auto undo = f.db.postUndo(f.clock);
    CHECK(f.wait(restore).out.snap.ok());
    auto invalid = f.wait(undo);
    CHECK(!invalid.out.snap.ok() && invalid.out.snap.error().code == "undo.empty");
}

static void test_worker_confirmation_cannot_apply_to_more_steps() {
    WorkerFixture f;
    if (!f.start(true)) { CHECK(false); return; }
    auto first = f.wait(f.db.postToggle(f.root, true, f.clock));
    CHECK(!first.out.snap.ok() && first.out.snap.error().code == kNeedConfirm && first.out.snap.error().message == "1");
    auto extra = f.db.post([&f](Store& st, int64_t) {
        Services svc(st, f.ids, f.clock);
        std::string id;
        Services::TaskForm form; form.title = "Added step";
        return CmdOutcome(svc.addTask(f.list, f.root, form, id));
    });
    auto stale = f.db.postToggle(f.root, true, f.clock, first.revision);
    CHECK(f.wait(extra).out.snap.ok());
    auto rejected = f.wait(stale);
    CHECK(!rejected.out.snap.ok() && rejected.out.snap.error().code == "task.confirmChanged");
    auto again = f.wait(f.db.postToggle(f.root, true, f.clock));
    CHECK(!again.out.snap.ok() && again.out.snap.error().code == kNeedConfirm && again.out.snap.error().message == "2");
    auto confirmed = f.wait(f.db.postToggle(f.root, true, f.clock, again.revision));
    CHECK(confirmed.out.snap.ok() && confirmed.out.snap->findTask(f.root)->done());
}

static void test_dropdown_switches_and_persists() {
    WorkerFixture f;
    if (!f.start(false, false)) { CHECK(false); return; }
    Services svc(f.store, f.ids, f.clock);
    CHECK(svc.renameList(f.list, "Inbox").ok());
    auto created = svc.createList("Other");
    CHECK(created.ok());
    if (!created.ok()) return;
    auto other = created->pref("activeListId");
    auto archived = svc.createList("Archived item");
    CHECK(archived.ok());
    if (!archived.ok()) return;
    CHECK(svc.archiveList(archived->pref("activeListId"),true).ok());
    auto initial = svc.selectList(f.list);
    CHECK(initial.ok());
    if (!initial.ok()) return;
    App app;
    app.panel=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,360,520,
                              nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(app.panel!=nullptr);
    if (!app.panel) return;
    app.applyCommitted(*initial);
    if (!app.db.start(&f.store, &f.ids, nullptr)) { CHECK(false); DestroyWindow(app.panel); return; }
    HDC dc = CreateCompatibleDC(nullptr);
    app.ensureFonts();
    app.drawPanel(dc, RECT{0, 0, 360, 520});
    const auto trigger = std::find_if(app.zones.begin(),app.zones.end(),[](const auto& z){ return z.id==App::Z_LIST; });
    CHECK(trigger!=app.zones.end());
    if (trigger!=app.zones.end()) {
        static struct { HWND host; bool commit; bool seen; } driver;
        auto tick=[](HWND,UINT,UINT_PTR id,DWORD) {
            KillTimer(nullptr,id);
            auto h=FindWindowExW(driver.host,nullptr,L"EdgeTasksListDropdown",nullptr);
            driver.seen=h!=nullptr;
            if (!h) { PostQuitMessage(0); return; }
            auto list=FindWindowExW(h,nullptr,L"LISTBOX",nullptr);
            CHECK(list && SendMessageW(list,LB_GETCOUNT,0,0)==2);
            CHECK_EQ(SendMessageW(list,LB_GETCURSEL,0,0),0);
            RECT r{}; GetWindowRect(h,&r);
            MapWindowPoints(nullptr,driver.host,reinterpret_cast<POINT*>(&r),2);
            CHECK(r.left>=0 && r.top>=90 && r.right<=360 && r.bottom<=520);
            if (driver.commit && list) {
                RECT item{}; SendMessageW(list,LB_GETITEMRECT,1,reinterpret_cast<LPARAM>(&item));
                PostMessageW(list,WM_LBUTTONUP,0,MAKELPARAM(item.left+5,item.top+5));
            } else PostMessageW(list ? list : h,WM_KEYDOWN,VK_ESCAPE,0);
        };
        for (bool commit : {false,true}) {
            driver={app.panel,commit,false};
            const auto timer=SetTimer(nullptr,0,10,tick);
            CHECK(timer!=0);
            if (!timer) break;
            const auto r=trigger->px;
            app.onPanel(app.panel,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(r.left+4,r.top+4));
            KillTimer(nullptr,timer);
            CHECK(driver.seen);
            CHECK(!activeEmbeddedModal(app.panel));
            if (!commit) CHECK_EQ(app.activeListId,f.list);
        }
    }
    app.db.stop();
    app.drainResults();
    DeleteDC(dc);
    app.releaseFonts();
    DestroyWindow(app.panel);
    CHECK_EQ(app.activeListId, other);
    auto stored = f.store.loadSnapshot();
    CHECK(stored.ok() && stored->pref("activeListId") == other);
    f.store.close();
    CHECK(f.store.open(u16to8(f.dir.wstring()), f.ids).ok());
    auto reopened = f.store.loadSnapshot();
    CHECK(reopened.ok() && reopened->pref("activeListId") == other);
}

static void test_task_disclosure_and_search() {
    App app;
    app.listBox = CreateWindowExW(0, L"LISTBOX", L"", WS_POPUP, 0, 0, 320, 300,
                                 nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(app.listBox != nullptr);
    if (!app.listBox) return;
    ListRow list; list.id = app.activeListId = "L";
    TaskRow root, child; root.id = "root"; root.title = "会议"; root.listId = list.id;
    child.id = "child"; child.title = "议程"; child.listId = list.id; child.parentId = root.id;
    app.snap.lists = {list}; app.snap.tasks = {root, child};
    app.rebuildRows();
    CHECK_EQ(app.rows.size(), 1u);
    // 用真实列表的点击消息验证三角热区，不能只验证数据容器。
    App::self = &app;
    SetWindowSubclass(app.listBox, App::ListProc, 1, 0);
    SendMessageW(app.listBox, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(14, 20));
    CHECK_EQ(app.rows.size(), 2u);
    app.rebuildRows();
    CHECK_EQ(app.rows.size(), 2u);
    SendMessageW(app.listBox, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(14, 20));
    CHECK_EQ(app.rows.size(), 1u);
    app.setSearchText(L"议程");
    CHECK_EQ(app.rows.size(), 2u);
    app.setSearchText(L"");
    CHECK_EQ(app.rows.size(), 1u);
    SendMessageW(app.listBox, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(14, 20));
    CHECK_EQ(app.rows.size(), 2u);
    DestroyWindow(app.listBox);
    App::self = nullptr;
}

static void test_theme_persists() {
    WorkerFixture f;
    if (!f.start(false,false)) { CHECK(false); return; }
    App app;
    CHECK_EQ(parseTheme("invalid"),ThemeMode::System);
    CHECK(app.db.start(&f.store,&f.ids,nullptr));
    app.setTheme(ThemeMode::Dark);
    app.setCloseMode(CloseMode::Tray);
    CHECK(app.darkTheme);
    app.db.stop(); app.drainResults();
    f.store.close();
    CHECK(f.store.open(u16to8(f.dir.wstring()),f.ids).ok());
    auto saved=f.store.loadSnapshot();
    CHECK(saved.ok() && parseTheme(saved->pref("theme"))==ThemeMode::Dark);
    CHECK(saved.ok() && parseCloseMode(saved->pref("close.mode"))==CloseMode::Tray);
}

static void test_window_edge_resize_and_monitor_dpi() {
    WorkerFixture fixture;
    if (!fixture.start(false,false)) { CHECK(false); return; }
    App app;
    if (!app.db.start(&fixture.store,&fixture.ids,nullptr)) { CHECK(false); return; }
    auto h=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"resize test",WS_POPUP|WS_DISABLED,
                           100,100,360,520,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    CHECK(h!=nullptr);
    if (!h) return;
    RECT r{}; GetWindowRect(h,&r);
    app.onPanel(h,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(358,280));
    CHECK(GetCapture()==h);
    app.onPanel(h,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(398,280));
    app.onPanel(h,WM_LBUTTONUP,0,MAKELPARAM(398,280));
    RECT next{}; GetWindowRect(h,&next);
    CHECK_EQ(next.left,r.left);
    CHECK_EQ(next.right,r.right+40);
    CHECK_EQ(app.panelWDip,400);
    CHECK(GetCapture()!=h);
    SetWindowPos(h,nullptr,0,0,168,48,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    app.onStrip(h,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(166,46));
    CHECK(GetCapture()==h);
    app.onStrip(h,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(186,58));
    app.onStrip(h,WM_LBUTTONUP,0,MAKELPARAM(186,58));
    CHECK_EQ(app.stripWDip,188);
    CHECK_EQ(app.stripHDip,60);
    CHECK(GetCapture()!=h);
    app.db.stop();
    app.drainResults();
    fixture.store.close();
    CHECK(fixture.store.open(u16to8(fixture.dir.wstring()),fixture.ids).ok());
    const auto saved=fixture.store.loadSnapshot();
    CHECK(saved.ok() && saved->pref("window.widthDip")=="400");
    CHECK(saved.ok() && saved->pref("strip.widthDip")=="188" && saved->pref("strip.heightDip")=="60");
    app.onPanel(nullptr,WM_COMMAND,3054,0); // Removed preset sizing command.
    CHECK_EQ(app.rowHeightPx({0,{}}),62);
    app.onPanel(nullptr,WM_DPICHANGED,MAKEWPARAM(120,120),0);
    CHECK_EQ(app.rowHeightPx({0,{}}),78);
    DestroyWindow(h);
    app.releaseFonts();
}

static void test_accent_persists_independently_of_background_theme() {
    WorkerFixture f;
    if (!f.start(false, false)) { CHECK(false); return; }
    App app;
    if (!app.db.start(&f.store, &f.ids, nullptr)) { CHECK(false); return; }
    app.setTheme(ThemeMode::Dark);
    app.setAccentPalette(AccentPalette::Blue);
    CHECK_EQ(app.themeMode, ThemeMode::Dark);
    CHECK(app.darkTheme);
    CHECK_EQ(uiAccentPalette(), AccentPalette::Blue);
    app.setTheme(ThemeMode::Light);
    CHECK_EQ(uiAccentPalette(), AccentPalette::Blue);
    app.db.stop();
    app.drainResults();
    f.store.close();
    auto reopened = f.store.open(u16to8(f.dir.wstring()), f.ids);
    CHECK(reopened.ok());
    setUiAccentPalette(AccentPalette::Green);
    if (!reopened.ok()) return;
    auto saved = f.store.loadSnapshot();
    CHECK(saved.ok());
    if (!saved.ok()) return;
    CHECK_EQ(saved->pref("theme"), "light");
    CHECK_EQ(saved->pref("ui.accent"), "blue");
    App restarted;
    restarted.snap = *saved;
    restarted.loadAppearancePrefs();
    CHECK(!restarted.darkTheme);
    CHECK_EQ(uiAccentPalette(), AccentPalette::Blue);
    restarted.snap = DbSnapshot{};
    restarted.loadAppearancePrefs();
    CHECK_EQ(uiAccentPalette(), AccentPalette::Green);
}

static void test_custom_accent_survives_reopen() {
    WorkerFixture f;
    if (!f.start(false,false)) { CHECK(false); return; }
    App app;
    if (!app.db.start(&f.store,&f.ids,nullptr)) { CHECK(false); return; }
    app.setTheme(ThemeMode::Dark);
    const auto oldBackground=uiColors(true).bg;
    const auto chosen=RGB(248,195,60);
    const auto key=customAccentKey(chosen);
    app.setAccentPreference(key);
    CHECK_EQ(uiCustomAccent(),std::optional<COLORREF>(chosen));
    CHECK_EQ(uiColors(true).bg,oldBackground);
    app.db.stop(); app.drainResults();
    f.store.close();
    setUiAccentPalette(AccentPalette::Green);
    CHECK(f.store.open(u16to8(f.dir.wstring()),f.ids).ok());
    auto saved=f.store.loadSnapshot();
    CHECK(saved.ok());
    if (!saved.ok()) return;
    CHECK_EQ(saved->pref("ui.accent"),key);
    CHECK_EQ(saved->pref("theme"),"dark");
    App restarted;
    restarted.snap=*saved;
    restarted.loadAppearancePrefs();
    CHECK(restarted.darkTheme);
    CHECK_EQ(uiCustomAccent(),std::optional<COLORREF>(chosen));
    CHECK_EQ(uiColors(true).bg,oldBackground);
    setUiAccentPalette(AccentPalette::Green);
}

static void test_accent_palette_keys_and_neutral_colors() {
    const struct { AccentPalette palette; std::string_view key; } options[]{
        {AccentPalette::Green, "green"}, {AccentPalette::Blue, "blue"},
        {AccentPalette::Violet, "violet"}, {AccentPalette::Amber, "amber"},
    };
    CHECK_EQ(parseAccentPalette(""), AccentPalette::Green);
    CHECK_EQ(parseAccentPalette("invalid"), AccentPalette::Green);
    for (const auto& option : options) {
        CHECK_EQ(parseAccentPalette(option.key), option.palette);
        CHECK_EQ(std::string_view(accentPaletteKey(option.palette)), option.key);
    }
    for (bool dark : {false, true}) {
        const auto& original = uiColors(dark, AccentPalette::Green);
        CHECK_EQ(original.bg, dark ? RGB(20,30,28) : RGB(245,248,247));
        CHECK_EQ(original.card, dark ? RGB(29,42,38) : RGB(255,255,255));
        CHECK_EQ(original.stripBg, dark ? RGB(26,103,83) : RGB(17,90,73));
        for (const auto& option : options) {
            const auto& colors = uiColors(dark, option.palette);
            CHECK_EQ(colors.bg, original.bg);
            CHECK_EQ(colors.card, original.card);
            CHECK_EQ(colors.soft, original.soft);
            CHECK_EQ(colors.hover, original.hover);
            CHECK_EQ(colors.warning, original.warning);
            CHECK_EQ(colors.stripBg, original.stripBg);
            if (option.palette != AccentPalette::Green) {
                CHECK(colors.primary != original.primary);
                CHECK(colors.selected != original.selected);
                CHECK(colors.accentText != original.accentText);
            }
        }
    }
}

static std::string popupPreviewPrefix;
static void savePopupPreview(HWND h, const char* suffix) {
    if (popupPreviewPrefix.empty()) return;
    RECT r{}; GetClientRect(h,&r);
    BITMAPINFO info{};
    auto& ih=info.bmiHeader;
    ih.biSize=sizeof(ih); ih.biWidth=r.right; ih.biHeight=-r.bottom;
    ih.biPlanes=1; ih.biBitCount=32; ih.biCompression=BI_RGB;
    void* bits=nullptr;
    auto dc=CreateCompatibleDC(nullptr);
    auto bmp=dc ? CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0) : nullptr;
    if (bmp && bits) {
        auto old=SelectObject(dc,bmp);
        SendMessageW(h,WM_PRINT,(WPARAM)dc,PRF_CLIENT|PRF_CHILDREN|PRF_ERASEBKGND);
        GdiFlush();
        const auto size=DWORD(r.right*r.bottom*4);
        BITMAPFILEHEADER fh{}; fh.bfType=0x4d42;
        fh.bfOffBits=sizeof(fh)+sizeof(ih); fh.bfSize=fh.bfOffBits+size;
        std::ofstream out(popupPreviewPrefix + suffix + ".bmp",std::ios::binary);
        out.write(reinterpret_cast<char*>(&fh),sizeof(fh));
        out.write(reinterpret_cast<char*>(&ih),sizeof(ih));
        out.write(static_cast<const char*>(bits),size);
        out.close(); CHECK(out.good());
        SelectObject(dc,old);
    } else CHECK(false);
    if (bmp) DeleteObject(bmp);
    if (dc) DeleteDC(dc);
}

// Real HWNDs, but isolated on a desktop that is never switched to or displayed.
static void verifyListTrashDialogs(HWND owner,HINSTANCE instance) {
    WorkerFixture fixture;
    if (!fixture.start(false,false)) { CHECK(false); return; }
    Services svc(fixture.store,fixture.ids,fixture.clock);
    auto initial=svc.createList("Test trash list");
    if (!initial.ok()) { CHECK(false); return; }
    const auto listId=initial->pref("activeListId");
    Services::TaskForm form; form.title="Test list item";
    std::string taskId;
    initial=svc.addTask(listId,{},form,taskId);
    if (!initial.ok()) { CHECK(false); return; }
    App app; app.panel=owner; app.inst=instance;
    app.applyCommitted(*initial);
    if (!app.db.start(&fixture.store,&fixture.ids,owner)) { CHECK(false); return; }

    static struct Driver { App* app; const std::string* listId; HWND owner; int action, stage, ticks; } d;
    auto drive=[](HWND,UINT,UINT_PTR id,DWORD) {
        if (++d.ticks>160) { KillTimer(nullptr,id); CHECK(false); PostQuitMessage(1); return; }
        const bool management=d.action==0;
        auto h=FindWindowExW(d.owner,nullptr,management ? L"EdgeTasksMgmt" : L"EdgeTasksTrash",nullptr);
        if (!h) return;
        auto* info=d.app->snap.findList(*d.listId);
        auto rows=GetDlgItem(h,10);
        if (d.stage==0) {
            CHECK_EQ(SendMessageW(rows,LB_GETCOUNT,0,0),management ? 2 : 1);
            CHECK(info && (management ? !info->removed() : info->removed()));
            if (management) SendMessageW(rows,LB_SETCURSEL,1,0);
            else {
                wchar_t row[256]{};
                SendMessageW(rows,LB_GETTEXT,0,reinterpret_cast<LPARAM>(row));
                CHECK(std::wstring_view(row).starts_with(L"[清单]"));
            }
            if (d.action==1) {
                wchar_t days[12]{};
                GetDlgItemTextW(h,11,days,12);
                CHECK_EQ(std::wstring_view(days),L"30");
                SetDlgItemTextW(h,11,L"0");
                PostMessageW(h,WM_COMMAND,MAKEWPARAM(4,BN_CLICKED),0);
            } else PostMessageW(h,WM_COMMAND,MAKEWPARAM(management ? 5 : 2,BN_CLICKED),0);
            d.stage=1;
        } else if (d.stage==1) {
            if (d.action==1) {
                if (trashRetentionDays(d.app->snap)!=0) return;
                PostMessageW(h,WM_COMMAND,MAKEWPARAM(1,BN_CLICKED),0);
            } else {
                auto choice=FindWindowExW(d.owner,nullptr,L"EdgeTasksChoice",nullptr);
                if (!choice) return;
                PostMessageW(choice,WM_COMMAND,MAKEWPARAM(d.action==2 ? 3 : 1,BN_CLICKED),0);
            }
            d.stage=2;
        } else if (d.stage==2 && !FindWindowExW(d.owner,nullptr,L"EdgeTasksChoice",nullptr)) {
            const bool finished=d.action==0 ? info && info->removed() && SendMessageW(rows,LB_GETCOUNT,0,0)==1 :
                d.action==1 ? info && !info->removed() && SendMessageW(rows,LB_GETCOUNT,0,0)==0 :
                d.action==2 ? info && info->removed() : !info && SendMessageW(rows,LB_GETCOUNT,0,0)==0;
            if (!finished) return;
            d.stage=3;
            PostMessageW(h,WM_CLOSE,0,0);
        }
    };
    for (int action : {0,1,0,2,3}) {
        d={&app,&listId,owner,action,0,0};
        const auto timer=SetTimer(nullptr,0,10,drive);
        if (!timer) { CHECK(false); break; }
        if (action==0) app.manageLists(); else app.trashDialog();
        KillTimer(nullptr,timer);
        CHECK_EQ(d.stage,3);
        if (d.stage!=3) break;
        CHECK(!activeEmbeddedModal(owner));
        CHECK((app.snap.findTask(taskId)!=nullptr)==(action!=3));
    }
    app.db.stop();
    const auto stored=fixture.store.loadSnapshot();
    CHECK(stored.ok() && !stored->findList(listId) && !stored->findTask(taskId) && trashRetentionDays(*stored)==0);
}

// Optional integration run passes the user's document via stdin, never using their task database.
static std::string importFixture;

static DWORD WINAPI popupChecks(void*) {
    const auto old=GetThreadDesktop(GetCurrentThreadId());
    const auto name=L"EdgeTasks-tests-"+std::to_wstring(GetCurrentProcessId());
    auto local=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    CHECK(local && SetThreadDesktop(local));
    if (!local) return 1;
    if (GetThreadDesktop(GetCurrentThreadId()) != local) { CloseDesktop(local); return 1; }
    auto instance=GetModuleHandleW(nullptr);
    // WSL interop can hang destroying an enabled top-level window on this unswitched desktop.
    // No live focus is needed for these queued HWND messages.
    auto owner=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"test",WS_POPUP|WS_DISABLED,100,100,360,520,
                               nullptr,nullptr,instance,nullptr);
    CHECK(owner!=nullptr);
    if (owner) {
        // Even a dialog requested by a nested surface is a clipped child of the panel.
        auto outer=createSkinnedPopup(owner,instance,L"STATIC",L"outer",280,240);
        CHECK(outer && GetAncestor(outer,GA_PARENT)==owner);
        auto inner=createSkinnedPopup(outer,instance,L"STATIC",L"inner",480,480);
        CHECK(inner && GetAncestor(inner,GA_PARENT)==owner);
        if (inner) {
            RECT r{}, client{};
            GetWindowRect(inner,&r);
            MapWindowPoints(nullptr,owner,reinterpret_cast<POINT*>(&r),2);
            GetClientRect(owner,&client);
            CHECK(r.left>=0 && r.top>=0 && r.right<=client.right && r.bottom<=client.bottom);
            DestroyWindow(inner);
        }
        if (outer) DestroyWindow(outer);
        struct Step { const wchar_t* cls; int action; int phase; HWND owner; bool acted = false; int timeFieldWidth=0; };
        static Step step{};
        const auto drive=[](HWND,UINT,UINT_PTR id,DWORD) {
            auto h=FindWindowExW(step.owner,nullptr,step.cls,nullptr);
            if (++step.phase>100) { KillTimer(nullptr,id); PostQuitMessage(1); return; }
            if (!h || step.acted) return;
            step.acted=true;
            CHECK(activeEmbeddedModal(step.owner)==h && !IsWindowEnabled(step.owner) && IsWindowEnabled(h));
            CHECK(!GetFocus());
            if (step.timeFieldWidth) {
                RECT field{}, dialog{};
                CHECK(GetWindowRect(GetDlgItem(h,7),&field) && GetClientRect(h,&dialog));
                CHECK_EQ(field.right-field.left,step.timeFieldWidth);
                MapWindowPoints(nullptr,h,reinterpret_cast<POINT*>(&field),2);
                CHECK(field.left>=0 && field.right<=dialog.right && field.bottom<=dialog.bottom);
            }
            if (step.action==6) {
                CHECK(GetDlgItem(h,100) && GetDlgItem(h,141));
                wchar_t defaultTime[12]{};
                GetDlgItemTextW(h,7,defaultTime,12);
                CHECK_EQ(std::wstring_view(defaultTime),L"00:00");
                SetDlgItemTextW(h,7,L"08:30");
                SendMessageW(h,WM_COMMAND,MAKEWPARAM(3,BN_CLICKED),0); // 选择今天
            }
            if (step.action==6) savePopupPreview(h,"-calendar");
            if (step.action==506) savePopupPreview(h,"-task");
            if (step.action==505) {
                SetDlgItemTextW(h,501,L"验收子任务");
                SendMessageW(h,WM_COMMAND,MAKEWPARAM(542,BN_CLICKED),0);
            }
            if (step.action==603) savePopupPreview(h,"-list");
            if (step.action==602) SetDlgItemTextW(h,601,L"验收清单");
            if (step.action==2) { SendMessageW(h,WM_COMMAND,MAKEWPARAM(4,BN_CLICKED),0); savePopupPreview(h,"-close"); }
            PostMessageW(h,WM_COMMAND,MAKEWPARAM(step.action,BN_CLICKED),0);
        };
        std::optional<int64_t> due;
        step={L"EdgeTasksCalendar",6,0,owner};
        auto timer=SetTimer(nullptr,0,10,drive);
        CHECK(timer!=0);
        if (timer) {
            CHECK(showDueCalendar(owner,owner,96,true,due));
            KillTimer(nullptr,timer);
            SYSTEMTIME localDate{};
            CHECK(due && utcMsToLocalSystemTime(*due,localDate));
            CHECK(localDate.wHour==8 && localDate.wMinute==30);
        }
        step={L"EdgeTasksCalendar",4,0,owner};
        timer=SetTimer(nullptr,0,10,drive);
        if (timer) { CHECK(showDueCalendar(owner,owner,96,false,due)); KillTimer(nullptr,timer); CHECK(!due); }
        for (int scale : {77,144}) {
            SetWindowPos(owner,nullptr,0,0,MulDiv(360,scale,96),MulDiv(520,scale,96),
                         SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
            step={L"EdgeTasksCalendar",4,0,owner,false,MulDiv(72,scale,96)};
            timer=SetTimer(nullptr,0,10,drive);
            CHECK(timer!=0);
            if (timer) {
                CHECK(showDueCalendar(owner,owner,scale,false,due));
                KillTimer(nullptr,timer);
                CHECK(step.acted);
            }
        }
        SetWindowPos(owner,nullptr,0,0,360,520,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        step={L"EdgeTasksChoice",2,0,owner};
        timer=SetTimer(nullptr,0,10,drive);
        if (timer) {
            bool remember=false;
            CHECK_EQ(showThemedChoice(owner,96,true,L"关闭拾边清单",L"隐藏后可从托盘打开。",L"彻底退出",L"隐藏到托盘",&remember),2);
            CHECK(remember);
            KillTimer(nullptr,timer);
        }
        App app;
        app.panel=owner;
        app.darkTheme=false;
        step={L"EdgeTasksForm",506,0,owner};
        timer=SetTimer(nullptr,0,10,drive);
        CHECK(timer!=0);
        if (timer) {
            FormTarget target;
            auto response=showTaskForm(&app,owner,96,L"新建任务",nullptr,target);
            KillTimer(nullptr,timer);
            CHECK(!response.saved);
        }
        app.darkTheme=true;
        step={L"EdgeTasksPrompt",603,0,owner};
        timer=SetTimer(nullptr,0,10,drive);
        CHECK(timer!=0);
        if (timer) {
            std::wstring name,error;
            FormTarget target; target.listOp=FormTarget::CreateList;
            CHECK(!showPrompt(&app,owner,96,L"新建清单",L"清单名称",name,error,target));
            KillTimer(nullptr,timer);
        }
        {
            WorkerFixture fixture;
            if (fixture.start(false,false) && app.db.start(&fixture.store,&fixture.ids,nullptr)) {
                FormTarget child; child.listId=fixture.list; child.parentId=fixture.root;
                step={L"EdgeTasksForm",505,0,owner};
                timer=SetTimer(nullptr,0,10,drive); CHECK(timer!=0);
                if (timer) {
                    auto actual=showTaskForm(&app,owner,96,L"添加子任务",nullptr,child);
                    KillTimer(nullptr,timer);
                    CHECK(actual.saved && actual.values.priority==2);
                }
                FormTarget list; list.listOp=FormTarget::CreateList;
                step={L"EdgeTasksPrompt",602,0,owner};
                timer=SetTimer(nullptr,0,10,drive); CHECK(timer!=0);
                if (timer) {
                    std::wstring name,error;
                    CHECK(showPrompt(&app,owner,96,L"新建清单",L"清单名称",name,error,list));
                    KillTimer(nullptr,timer);
                    CHECK(name==L"验收清单");
                }
                app.db.stop();
                auto result=fixture.store.loadSnapshot();
                CHECK(result.ok() && std::any_of(result->tasks.begin(),result->tasks.end(),[&](const auto& row) {
                    return row.title=="验收子任务" && row.parentId==fixture.root;
                }));
                CHECK(result.ok() && std::any_of(result->lists.begin(),result->lists.end(),[](const auto& row) {
                    return row.name=="验收清单";
                }));
            } else CHECK(false);
        }
        {
            WorkerFixture fixture;
            if (fixture.start(false,false)) {
                App importApp;
                importApp.panel=owner;
                auto initial=fixture.store.loadSnapshot();
                CHECK(initial.ok());
                if (initial.ok() && importApp.db.start(&fixture.store,&fixture.ids,nullptr)) {
                    importApp.applyCommitted(*initial);
                    const auto sample=fixture.dir/L"项目 任务.md";
                    const auto input=importFixture.empty() ? markdownTemplate() : std::string_view(importFixture);
                    const auto expected=parseMarkdownTasks(input);
                    CHECK(expected.ok());
                    { std::ofstream f(sample,std::ios::binary); f<<input; f.close(); CHECK(f.good()); }
                    struct ImportStep { HWND owner; std::wstring file; int stage=0, ticks=0; };
                    static ImportStep state;
                    state={owner,sample.wstring()};
                    auto importDriver=[](HWND,UINT,UINT_PTR id,DWORD) {
                        const auto h=FindWindowExW(state.owner,nullptr,L"EdgeTasksMarkdownImport",nullptr);
                        if (++state.ticks>150) {
                            wchar_t status[120]{};
                            if (h) GetDlgItemTextW(h,7007,status,120);
                            std::printf("Import stopped at stage %d: %s\n",state.stage,u16to8(status).c_str());
                            KillTimer(nullptr,id); PostQuitMessage(1); return;
                        }
                        if (!h) return;
                        if (state.stage==0) {
                            state.stage=1;
                            PostMessageW(h,WM_COMMAND,MAKEWPARAM(7005,BN_CLICKED),0);
                        } else if (state.stage==1) {
                            const auto child=FindWindowExW(state.owner,nullptr,L"EdgeTasksMarkdownTemplate",nullptr);
                            if (!child) return;
                            CHECK(!IsWindowEnabled(h) && IsWindowEnabled(child));
                            const auto prompt=GetDlgItem(child,7010);
                            std::wstring shown(GetWindowTextLengthW(prompt)+1,L'\0');
                            shown.resize(GetWindowTextW(prompt,shown.data(),int(shown.size())));
                            CHECK(shown.starts_with(L"根据xx生成一个任务清单以markdown格式输出。"));
                            CHECK(shown.find(L"4.markdown文件内无需添加大标题。")!=shown.npos);
                            CHECK(shown.find(L"    - 优先级: 中")!=shown.npos);
                            state.stage=2;
                            PostMessageW(child,WM_CLOSE,0,0);
                        } else if (state.stage==2 && IsWindowEnabled(h)) {
                            state.stage=3;
                            SetDlgItemTextW(h,7001,state.file.c_str());
                            PostMessageW(h,WM_COMMAND,MAKEWPARAM(7006,BN_CLICKED),0);
                        } else if (state.stage==3) {
                            wchar_t status[120]{};
                            GetDlgItemTextW(h,7007,status,120);
                            if (!std::wstring_view(status).starts_with(L"已导入")) return;
                            state.stage=4;
                            CHECK(!IsWindowEnabled(GetDlgItem(h,7006)));
                            PostMessageW(h,WM_CLOSE,0,0);
                        }
                    };
                    auto id=SetTimer(nullptr,0,10,importDriver);
                    CHECK(id!=0);
                    if (id) {
                        importApp.importMarkdownDialog();
                        KillTimer(nullptr,id);
                        CHECK_EQ(state.stage,4);
                    }
                    importApp.db.stop();
                    auto after=fixture.store.loadSnapshot();
                    CHECK(after.ok() && expected.ok() && after->tasks.size()==initial->tasks.size()+expected->size());
                    if (after.ok() && expected.ok()) {
                        size_t roots=0;
                        for (const auto& item:*expected) {
                            const auto row=std::find_if(after->tasks.begin(),after->tasks.end(),[&](const auto& t){ return t.title==item.title; });
                            CHECK(row!=after->tasks.end());
                            if (row==after->tasks.end()) continue;
                            CHECK_EQ(row->priority,item.priority);
                            if (item.parent) {
                                auto parent=row->parentId ? after->findTask(*row->parentId) : nullptr;
                                CHECK(parent && parent->title==(*expected)[*item.parent].title);
                            } else { CHECK(row->isRoot()); ++roots; }
                            CHECK(row->dueAt.has_value()==!item.due.empty());
                            if (row->dueAt && !item.due.empty()) {
                                auto time=u8to16(item.due);
                                if (time.size()==10) time+=L" 00:00";
                                CHECK_EQ(formatDueForEdit(*row->dueAt),time);
                            }
                        }
                        std::printf("Markdown imported into isolated database: %zu roots, %zu steps\n",roots,expected->size()-roots);
                    }
                } else CHECK(false);
            } else CHECK(false);
        }

        {
            static HWND feedbackHost;
            static bool checked;
            feedbackHost=owner;
            checked=false;
            auto timer=SetTimer(nullptr,0,10,[](HWND,UINT,UINT_PTR id,DWORD) {
                KillTimer(nullptr,id);
                const auto h=FindWindowExW(feedbackHost,nullptr,L"EdgeTasksFeedback",nullptr);
                checked=h!=nullptr;
                if (!h) { PostQuitMessage(1); return; }
                wchar_t text[150]{};
                GetDlgItemTextW(h,7203,text,150);
                CHECK_EQ(std::wstring_view(text),L"2096458572@qq.com");
                SendMessageW(h,WM_COMMAND,MAKEWPARAM(7201,BN_CLICKED),0);
                GetDlgItemTextW(h,7206,text,150);
                CHECK(std::wstring_view(text).find(L"希望")!=std::wstring_view::npos);
                SetDlgItemTextW(h,7202,L" \u3000");
                SendMessageW(h,WM_COMMAND,MAKEWPARAM(7204,BN_CLICKED),0);
                GetDlgItemTextW(h,7206,text,150);
                CHECK(std::wstring_view(text).starts_with(L"请先填写"));
                SetDlgItemTextW(h,7202,std::wstring(3000,L'长').c_str());
                SendMessageW(h,WM_COMMAND,MAKEWPARAM(7204,BN_CLICKED),0);
                GetDlgItemTextW(h,7206,text,150);
                CHECK(std::wstring_view(text).find(L"复制反馈")!=std::wstring_view::npos);
                PostMessageW(h,WM_CLOSE,0,0);
            });
            if (timer) { app.feedbackDialog(); KillTimer(nullptr,timer); }
            CHECK(checked && !activeEmbeddedModal(owner));
        }
        {
            static HWND aboutHost;
            static bool checked;
            aboutHost=owner;
            checked=false;
            auto timer=SetTimer(nullptr,0,10,[](HWND,UINT,UINT_PTR id,DWORD) {
                KillTimer(nullptr,id);
                const auto h=FindWindowExW(aboutHost,nullptr,L"EdgeTasksAbout",nullptr);
                checked=h!=nullptr;
                if (!h) { PostQuitMessage(1); return; }
                wchar_t label[100]{};
                GetDlgItemTextW(h,7304,label,100);
                CHECK_EQ(std::wstring_view(label),L"当前版本：" ET_APP_VERSION);
                CHECK(GetDlgItem(h,7301) && GetDlgItem(h,7302));
                PostMessageW(h,WM_CLOSE,0,0);
            });
            if (timer) { app.aboutDialog(); KillTimer(nullptr,timer); }
            CHECK(checked && !activeEmbeddedModal(owner));
        }
        verifyListTrashDialogs(owner,instance);
        app.strip=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"strip",WS_POPUP|WS_DISABLED,100,100,168,48,
                                  nullptr,nullptr,instance,nullptr);
        CHECK(app.strip!=nullptr);
        ShowWindow(owner,SW_SHOWNOACTIVATE); ShowWindow(app.strip,SW_SHOWNOACTIVATE);
        CHECK(IsWindowVisible(owner) && IsWindowVisible(app.strip) && !GetFocus());
        app.trayOk=true;
        app.hideToTray();
        CHECK(app.collapsed && !IsWindowVisible(owner) && !IsWindowVisible(app.strip));
        auto strip=app.strip;
        app.doExit(false);
        CHECK(app.exiting && !IsWindow(owner) && !IsWindow(strip));
    }
    SetThreadDesktop(old);
    CloseDesktop(local);
    return 0;
}

static void test_themed_popup_interactions() {
    auto thread=CreateThread(nullptr,0,popupChecks,nullptr,0,nullptr);
    CHECK(thread!=nullptr);
    if (thread) {
        CHECK_EQ(WaitForSingleObject(thread,15000),WAIT_OBJECT_0);
        CloseHandle(thread);
    }
}

static void test_blank_list_area_is_not_a_task() {
    HWND list = CreateWindowExW(0, L"LISTBOX", L"", WS_POPUP, 0, 0, 250, 300,
                                nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(list != nullptr);
    if (!list) return;
    SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)L"Task");
    CHECK_EQ(rowIndexAt(list, {20, 4}), 0);
    CHECK_EQ(rowIndexAt(list, {20, 180}), -1);
    DestroyWindow(list);
}

static void test_dropdown_trigger_layout() {
    App app;
    App::self = &app;
    for (int i = 0; i < 12; ++i) {
        ListRow list;
        list.id = std::to_string(i);
        list.name = "很长的清单名称用于验证标签布局";
        list.position = i;
        if (i == 4) list.archivedAt = 1000;
        app.snap.lists.push_back(list);
    }
    app.activeListId = "11";
    HDC dc = CreateCompatibleDC(nullptr);
    for (int dpi : {96, 144, 192}) {
        app.dpi = dpi;
        app.ensureFonts();
        app.drawPanel(dc, RECT{0, 0, MulDiv(320, dpi, 96), MulDiv(520, dpi, 96)});
        RECT dropdown{}, add{};
        int visible = 0;
        for (const auto& z : app.zones) {
            if (z.id == App::Z_ADDLIST) add=z.px;
            if (z.id != App::Z_LIST) continue;
            dropdown=z.px;
            ++visible;
        }
        CHECK_EQ(visible,1);
        CHECK(!IsRectEmpty(&dropdown) && !IsRectEmpty(&add));
        CHECK(dropdown.right <= add.left && dropdown.top==add.top && dropdown.bottom==add.bottom);
    }
    DeleteDC(dc);
    app.releaseFonts();
    App::self = nullptr;
}

static void setupDrawItem(DRAWITEMSTRUCT& item, HDC dc, UINT index, RECT rc, UINT state = 0) {
    item.itemID = index;
    item.itemState = state;
    item.rcItem = rc;
#ifdef __MINGW32__
    item.hDC = dc;
#else
    item.hdc = dc;
#endif
}

static void test_accent_redraws_controls_not_backgrounds() {
    constexpr RECT panel{0, 0, 360, 400};
    constexpr RECT strip{0, 0, 168, 48};
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = panel.right;
    info.bmiHeader.biHeight = -panel.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    auto dc = CreateCompatibleDC(nullptr);
    auto bmp = dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    CHECK(dc && bmp);
    if (!bmp) { if (dc) DeleteDC(dc); return; }
    auto old = SelectObject(dc, bmp);
    App app;
    App::self = &app;
    app.ensureFonts();
    app.searchActive = true; // 选中的搜索按钮展示选中填色。
    TaskRow task;
    task.id = "completed";
    task.completedAt = 1000;
    app.snap.tasks = {task};
    app.rows = {{2, task.id}};
    app.rowHover = {0, App::RowPart::Body};
    DRAWITEMSTRUCT item{};
    setupDrawItem(item, dc, 0, {0, 0, 320, 56});
    for (bool dark : {false, true}) {
        app.darkTheme = dark;
        for (auto palette : {AccentPalette::Green, AccentPalette::Blue, AccentPalette::Violet, AccentPalette::Amber}) {
            setUiAccentPalette(palette);
            const auto& colors = uiColors(dark, palette);
            app.panelHover = {-1, -1};
            app.drawPanel(dc, panel);
            CHECK_EQ(GetPixel(dc, 4, 45), colors.bg);
            RECT add{}, search{};
            for (const auto& zone : app.zones) {
                if (zone.id == App::Z_ADDTASK) add = zone.px;
                if (zone.id == App::Z_SEARCH) search = zone.px;
            }
            CHECK(!IsRectEmpty(&add) && !IsRectEmpty(&search));
            CHECK_EQ(GetPixel(dc, add.left + 12, add.top + 8), colors.primary);
            CHECK_EQ(GetPixel(dc, search.left + 7, search.top + 7), colors.selected);
            app.panelHover = {add.left + 12, add.top + 8};
            app.drawPanel(dc, panel);
            CHECK_EQ(GetPixel(dc, app.panelHover.x, app.panelHover.y), colors.primaryHover);
            app.drawRow(&item);
            CHECK_EQ(GetPixel(dc, 8, 27), colors.selected);
            CHECK_EQ(GetPixel(dc, 292, 22), colors.primary);
            CHECK_EQ(GetPixel(dc, 4, 54), colors.bg);
            app.drawStrip(dc, strip);
            CHECK_EQ(GetPixel(dc, 80, 1), colors.stripBg);
            CHECK_EQ(GetPixel(dc, 16, 18), colors.stripBadge);
        }
    }
    setUiAccentPalette(AccentPalette::Green);
    App::self = nullptr;
    app.releaseFonts();
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static void test_row_draw_does_not_leak_gdi() {
    App app;
    TaskRow task; task.id = "task"; task.title = "Task";
    app.snap.tasks = {task};
    app.rows = {{0, task.id}};
    HDC dc = CreateCompatibleDC(nullptr);
    app.ensureFonts();
    DRAWITEMSTRUCT item{};
    setupDrawItem(item, dc, 0, {0, 0, 320, 60});
    app.drawRow(&item);
    DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (int i = 0; i < 300; ++i) app.drawRow(&item);
    CHECK_EQ(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS), before);
    DeleteDC(dc);
    app.releaseFonts();
}

static bool renderPreview(const char* filename) {
    App app;
    App::self = &app;
    for (const auto* name : {"收件箱", "实验室", "生活", "阅读", "课程与资料", "项目计划"}) {
        ListRow list;
        list.id = list.name = name;
        list.position = (int)app.snap.lists.size();
        app.snap.lists.push_back(list);
    }
    app.activeListId = "实验室";
    auto task = [&](const char* id, const char* title, int kind, const char* parent = nullptr) -> TaskRow& {
        TaskRow row; row.id = id; row.title = title; row.listId = app.activeListId;
        if (parent) row.parentId = parent;
        row.position = (int)app.snap.tasks.size();
        app.rows.push_back({kind, id});
        return app.snap.tasks.emplace_back(std::move(row));
    };
    auto& report = task("report", "提交实验报告", 0);
    report.priority = 2;
    app.rows.back().hasSteps = app.rows.back().expanded = true;
    std::wstring error; parseDueText(L"今天 18:00", report.dueAt, error);
    task("data", "整理实验数据", 1, "report").completedAt = 1000;
    task("figures", "补齐结论和图注", 1, "report");
    task("slides", "准备组会幻灯片", 0);
    task("papers", "阅读相关论文", 0).priority = 0;
    task("plan", "确认本周实验安排", 2).completedAt = 1000;
    app.showDone = true;
    app.rowHover = {3, App::RowPart::Body};
    app.ensureFonts();

    constexpr LONG w = 400, h = 654;
    BITMAPINFO info{};
    auto& ih = info.bmiHeader;
    ih.biSize = sizeof(ih); ih.biWidth = w; ih.biHeight = -h;
    ih.biPlanes = 1; ih.biBitCount = 32; ih.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (dc && dib && bits) {
        auto old = SelectObject(dc, dib);
        RECT whole{0, 0, w, h};
        SetDCBrushColor(dc, RGB(225, 235, 231));
        FillRect(dc, &whole, (HBRUSH)GetStockObject(DC_BRUSH));
        SetViewportOrgEx(dc, 20, 18, nullptr);
        RECT panel{0, 0, 360, 550};
        auto clip = CreateRoundRectRgn(0, 0, 361, 551, 26, 26);
        OffsetRgn(clip, 20, 18); SelectClipRgn(dc, clip); DeleteObject(clip);
        app.drawPanel(dc, panel);
        auto r = app.panelListRect(panel);
        for (size_t i = 0; i < app.rows.size(); ++i) {
            r.bottom = r.top + app.rowHeightPx(app.rows[i]);
            DRAWITEMSTRUCT item{};
            setupDrawItem(item, dc, static_cast<UINT>(i), r);
            app.drawRow(&item);
            r.top = r.bottom;
        }
        SetViewportOrgEx(dc, 212, 587, nullptr);
        clip = CreateRoundRectRgn(0, 0, 169, 49, 18, 18);
        OffsetRgn(clip, 212, 587); SelectClipRgn(dc, clip); DeleteObject(clip);
        app.drawStrip(dc, {0, 0, 168, 48});
        GdiFlush();
        BITMAPFILEHEADER fh{};
        fh.bfType = 0x4d42; fh.bfOffBits = sizeof(fh) + sizeof(ih);
        fh.bfSize = fh.bfOffBits + w * h * 4;
        std::ofstream out(filename, std::ios::binary);
        out.write(reinterpret_cast<char*>(&fh), sizeof(fh));
        out.write(reinterpret_cast<char*>(&ih), sizeof(ih));
        out.write(static_cast<const char*>(bits), w * h * 4);
        out.close();
        ok = out.good();
        SelectObject(dc, old);
    }
    if (dib) DeleteObject(dib);
    if (dc) DeleteDC(dc);
    app.releaseFonts();
    App::self = nullptr;
    return ok;
}

#include "test_drag.inc"
#include "test_row_actions.inc"

int main(int argc, char** argv) {
    if (argc==2 && std::string_view(argv[1])=="--import-stdin") {
        char buffer[4096];
        while (const auto n=std::fread(buffer,1,sizeof(buffer),stdin)) importFixture.append(buffer,n);
        if (importFixture.empty() || std::ferror(stdin)) return 2;
        RUN(test_themed_popup_interactions);
        return report("import_fixture");
    }
    if (argc == 2 && std::string_view(argv[1]) == "--row-actions") {
        RUN(test_task_disclosure_and_search);
        RUN(test_task_metadata_prefers_own_due_and_omits_source_label);
        RUN(test_task_hover_paints_only_pointer_row_without_selection_outline);
        RUN(test_task_hover_follows_wheel_without_changing_selection);
        RUN(test_inline_delete_targets_hovered_task);
        RUN(test_inline_forms_at_150_percent_dpi);
        return report("row_actions");
    }
    if (argc == 2 && std::string_view(argv[1]) == "--embedded-drag") {
        RUN(test_embedded_drag);
        return report("embedded_drag");
    }
    if (argc == 3 && std::string_view(argv[1]) == "--render-popups") {
        popupPreviewPrefix=argv[2];
        RUN(test_themed_popup_interactions);
        return report("popups");
    }
    if (argc == 3 && std::string_view(argv[1]) == "--render-preview")
        return renderPreview(argv[2]) ? 0 : 1;
    RUN(test_due_text);
    RUN(test_search);
    RUN(test_selection_tracks_task_across_reorder);
    RUN(test_wait_reads_completed_request_without_notification);
    RUN(test_title_buttons_are_clickable);
    RUN(test_worker_cleans_trash_on_startup_and_interval);
    RUN(test_worker_undo_allows_unrelated_edit);
    RUN(test_worker_noop_does_not_extend_undo_window);
    RUN(test_worker_undo_does_not_return_after_edit_and_revert);
    RUN(test_worker_restore_invalidates_queued_undo);
    RUN(test_worker_confirmation_cannot_apply_to_more_steps);
    RUN(test_dropdown_switches_and_persists);
    RUN(test_blank_list_area_is_not_a_task);
    RUN(test_task_disclosure_and_search);
    RUN(test_task_metadata_prefers_own_due_and_omits_source_label);
    RUN(test_task_hover_paints_only_pointer_row_without_selection_outline);
    RUN(test_task_hover_follows_wheel_without_changing_selection);
    RUN(test_inline_delete_targets_hovered_task);
    RUN(test_inline_forms_at_150_percent_dpi);
    RUN(test_theme_persists);
    RUN(test_window_edge_resize_and_monitor_dpi);
    RUN(test_accent_persists_independently_of_background_theme);
    RUN(test_accent_palette_keys_and_neutral_colors);
    RUN(test_custom_accent_survives_reopen);
    RUN(test_accent_redraws_controls_not_backgrounds);
    RUN(test_themed_popup_interactions);
    RUN(test_embedded_drag);
    RUN(test_dropdown_trigger_layout);
    RUN(test_row_draw_does_not_leak_gdi);
    return report("win_ui");
}