struct TaskRowCanvas {
    static constexpr int width = 420, height = 120;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    void* pixels = nullptr;

    TaskRowCanvas() {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        if (dc) bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (bitmap) old = SelectObject(dc, bitmap);
    }
    ~TaskRowCanvas() {
        if (old) SelectObject(dc, old);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }
    std::vector<DWORD> draw(App& app, UINT index, UINT state = 0, int rowHeight = 0) const {
        if (!rowHeight) rowHeight = app.rowHeightPx(app.rows[index]);
        DRAWITEMSTRUCT item{};
        setupDrawItem(item, dc, index, {0, 0, width, rowHeight}, state);
        app.drawRow(&item);
        GdiFlush();
        const auto* begin = static_cast<const DWORD*>(pixels);
        return {begin, begin + width * rowHeight};
    }
};

static void test_task_metadata_prefers_own_due_and_omits_source_label() {
    App app;
    const auto prev = App::self;
    App::self = &app;
    app.ensureFonts();
    TaskRow root, step, done;
    root.id = "root"; root.title = "Root"; root.dueAt = 1700200000000;
    step.id = "step"; step.title = "Step"; step.parentId = root.id; step.dueAt = 1700000000000;
    done.id = "done"; done.title = "Done"; done.completedAt = 1700000000000; done.dueAt = root.dueAt;
    app.snap.tasks = {root, step, done};
    app.rows = {{0, root.id, true, true}, {1, step.id}, {2, done.id}};
    TaskRowCanvas canvas;
    CHECK(canvas.pixels != nullptr);
    if (canvas.pixels) {
        auto& parent = app.snap.tasks[0];
        auto& child = app.snap.tasks[1];
        auto& completed = app.snap.tasks[2];
        const auto rootOwnDue = canvas.draw(app, 0);
        const int stepHeight = app.rowHeightPx(app.rows[1]);
        const int doneHeight = app.rowHeightPx(app.rows[2]);
        const auto stepDue = canvas.draw(app, 1);
        const auto doneDue = canvas.draw(app, 2);
        child.dueAt.reset();
        CHECK(rootOwnDue == canvas.draw(app, 0)); // An earlier subtask must not replace the root's own due date.
        CHECK(stepDue != canvas.draw(app, 1, 0, stepHeight));
        completed.dueAt.reset();
        CHECK(doneDue != canvas.draw(app, 2, 0, doneHeight));
        const auto stepWithoutMeta = canvas.draw(app, 1, 0, stepHeight);
        child.priority = 2;
        CHECK(stepWithoutMeta != canvas.draw(app, 1, 0, stepHeight));

        parent.dueAt = step.dueAt;
        const auto rootSameDate = canvas.draw(app, 0);
        CHECK(rootOwnDue != rootSameDate);
        parent.dueAt.reset();
        child.dueAt = step.dueAt;
        CHECK(rootSameDate == canvas.draw(app, 0)); // Fallback renders the date without a source suffix.
        parent.notes = "Description must not appear on the row.";
        CHECK(rootSameDate == canvas.draw(app, 0));
    }
    app.releaseFonts();
    App::self = prev;
}

static void test_task_hover_paints_only_pointer_row_without_selection_outline() {
    App app;
    const auto prev = App::self;
    App::self = &app;
    app.ensureFonts();
    TaskRow task;
    task.id = "root";
    app.snap.tasks = {task};
    app.rows = {{0, task.id}};
    TaskRowCanvas canvas;
    CHECK(canvas.pixels != nullptr);
    if (canvas.pixels) for (bool dark : {false, true}) {
        app.darkTheme = dark;
        const auto& colors = uiColors(dark);
        const auto plain = canvas.draw(app, 0);
        CHECK(plain == canvas.draw(app, 0, ODS_SELECTED | ODS_FOCUS));
        CHECK_EQ(GetPixel(canvas.dc, 8, 25), colors.card);
        app.rowHover = {0, App::RowPart::Body};
        const auto hover = canvas.draw(app, 0);
        CHECK(hover != plain);
        CHECK_EQ(GetPixel(canvas.dc, 8, 25), colors.selected);
        CHECK_EQ(GetPixel(canvas.dc, 30, 0), colors.selected);
        CHECK(hover == canvas.draw(app, 0, ODS_SELECTED | ODS_FOCUS));
        app.rowHover = {};
    }
    app.releaseFonts();
    App::self = prev;
}

static void test_task_hover_follows_wheel_without_changing_selection() {
    App app;
    app.listBox = CreateWindowExW(WS_EX_NOACTIVATE, L"LISTBOX", L"", WS_POPUP | WS_VSCROLL |
                                  LBS_OWNERDRAWVARIABLE | LBS_NOINTEGRALHEIGHT | LBS_HASSTRINGS,
                                  100, 100, 320, 130, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(app.listBox != nullptr);
    if (!app.listBox) return;
    const auto prev = App::self;
    App::self = &app;
    CHECK(SetWindowSubclass(app.listBox, App::ListProc, 1, 0));
    for (int i = 0; i < 40; ++i) {
        TaskRow task;
        task.id = std::to_string(i);
        app.rows.push_back({0, task.id});
        app.snap.tasks.push_back(task);
        CHECK_EQ(SendMessageW(app.listBox, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"")), i);
        SendMessageW(app.listBox, LB_SETITEMHEIGHT, i, 35 + (i % 3) * 8);
    }
    SendMessageW(app.listBox, LB_SETCURSEL, 0, 0);
    constexpr POINT cursor{100, 12};
    SendMessageW(app.listBox, WM_MOUSEMOVE, 0, MAKELPARAM(cursor.x, cursor.y));
    CHECK_EQ(app.rowHover.index, 0);

    auto screen = cursor;
    ClientToScreen(app.listBox, &screen);
    const auto wheel = [&](POINT p, int delta) {
        SendMessageW(app.listBox, WM_MOUSEWHEEL, MAKEWPARAM(0, delta), MAKELPARAM(p.x, p.y));
    };
    wheel(screen, -WHEEL_DELTA);
    const int below = rowIndexAt(app.listBox, cursor);
    UINT lines = 0;
    CHECK(SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0));
    CHECK(lines ? below > 0 : below == 0);
    CHECK_EQ(app.rowHover.index, below);
    CHECK_EQ(SendMessageW(app.listBox, LB_GETCURSEL, 0, 0), 0);

    wheel(screen, WHEEL_DELTA);
    CHECK_EQ(rowIndexAt(app.listBox, cursor), 0);
    CHECK_EQ(app.rowHover.index, 0);
    wheel({screen.x - 200, screen.y}, -WHEEL_DELTA);
    CHECK_EQ(app.rowHover.index, -1);

    SendMessageW(app.listBox, WM_MOUSEMOVE, 0, MAKELPARAM(cursor.x, cursor.y));
    CHECK(app.rowHover.index >= 0);
    SendMessageW(app.listBox, WM_MOUSELEAVE, 0, 0);
    CHECK_EQ(app.rowHover.index, -1);
    DestroyWindow(app.listBox);
    App::self = prev;
}

static void test_inline_delete_targets_hovered_task() {
    WorkerFixture f;
    if (!f.start(false, false)) { CHECK(false); return; }
    App app;
    auto snap = f.store.loadSnapshot();
    if (!snap.ok() || !app.db.start(&f.store, &f.ids, nullptr)) { CHECK(false); return; }
    app.snap = std::move(*snap);
    app.activeListId = f.list;
    app.listBox = CreateWindowExW(WS_EX_NOACTIVATE, L"LISTBOX", L"", WS_POPUP | WS_DISABLED,
                                 0, 0, 320, 240, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(app.listBox != nullptr);
    if (!app.listBox) return;
    app.rebuildRows();
    CHECK(app.rows.size() == 2 && app.rows[0].id == f.root && app.rows[1].id == f.other);
    const auto prev = App::self;
    App::self = &app;
    SetWindowSubclass(app.listBox, App::ListProc, 1, 0);
    SendMessageW(app.listBox, LB_SETCURSEL, 0, 0);
    RECT row{};
    CHECK(SendMessageW(app.listBox, LB_GETITEMRECT, 1, reinterpret_cast<LPARAM>(&row)) != LB_ERR);
    const auto click = MAKELPARAM(row.right - 64, (row.top + row.bottom - 4) / 2);
    SendMessageW(app.listBox, WM_MOUSEMOVE, 0, click);
    SendMessageW(app.listBox, WM_LBUTTONDOWN, MK_LBUTTON, click);
    SendMessageW(app.listBox, WM_LBUTTONUP, 0, MAKELPARAM(row.right - 64, row.bottom + 20));
    DbDone barrier;
    CHECK(app.db.wait(app.db.post([](Store& store, int64_t) { return CmdOutcome(store.loadSnapshot()); }), 3000, barrier));
    CHECK(barrier.out.snap.ok() && !barrier.out.snap->findTask(f.other)->removed());
    SendMessageW(app.listBox, WM_LBUTTONDOWN, MK_LBUTTON, click);
    SendMessageW(app.listBox, WM_LBUTTONUP, 0, click);
    app.db.stop();
    auto result = f.store.loadSnapshot();
    CHECK(result.ok() && !result->findTask(f.root)->removed());
    CHECK(result.ok() && result->findTask(f.other)->removed());
    DestroyWindow(app.listBox);
    App::self = prev;
}

static DWORD WINAPI inlineFormsOnPrivateDesktop(void*) {
    const auto previous = GetThreadDesktop(GetCurrentThreadId());
    const auto name = L"EdgeTasks-row-tests-" + std::to_wstring(GetCurrentProcessId());
    const auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) return 1;
    if (!SetThreadDesktop(desktop)) { CloseDesktop(desktop); return 1; }
    const auto instance = GetModuleHandleW(nullptr);
    const auto owner = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP | WS_DISABLED,
                                      0, 0, 480, 680, nullptr, nullptr, instance, nullptr);
    CHECK(owner != nullptr);
    if (owner) {
        WorkerFixture f;
        App app;
        app.panel = owner;
        app.dpi = 144;
        app.listBox = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | WS_DISABLED |
                                      LBS_OWNERDRAWVARIABLE | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT,
                                      0, 0, 432, 300, owner, nullptr, instance, nullptr);
        CHECK(app.listBox != nullptr);
        CHECK(f.start(false, false));
        auto snapshot = f.store.loadSnapshot();
        CHECK(snapshot.ok());
        if (app.listBox && snapshot.ok() && app.db.start(&f.store, &f.ids, nullptr)) {
            app.snap = std::move(*snapshot);
            app.activeListId = f.list;
            const auto prev = App::self;
            App::self = &app;
            SetWindowSubclass(app.listBox, App::ListProc, 1, 0);
            app.rebuildRows();
            struct Drive { HWND owner; const wchar_t* caption; const wchar_t* priorTitle; const wchar_t* title; unsigned ticks; bool triggered; };
            static Drive drive;
            const auto timerProc = [](HWND, UINT, UINT_PTR id, DWORD) {
                if (++drive.ticks > 100) { KillTimer(nullptr, id); PostQuitMessage(1); return; }
                const auto dialog = activeEmbeddedModal(drive.owner);
                if (!dialog || drive.triggered) return;
                drive.triggered = true;
                wchar_t caption[128]{}, title[128]{};
                GetWindowTextW(dialog, caption, 128);
                GetDlgItemTextW(dialog, 501, title, 128);
                CHECK_EQ(std::wstring_view(caption), drive.caption);
                if (drive.priorTitle) {
                    CHECK_EQ(std::wstring_view(title), drive.priorTitle);
                    SetDlgItemTextW(dialog, 501, drive.title);
                    PostMessageW(dialog, WM_COMMAND, MAKEWPARAM(505, BN_CLICKED), 0);
                } else {
                    PostMessageW(dialog, WM_COMMAND, MAKEWPARAM(3, BN_CLICKED), 0); // cancel recycle-bin confirmation
                }
            };
            auto click = [&](int fromRightDip, const wchar_t* caption, const wchar_t* priorTitle,
                             const wchar_t* title, std::optional<int> topOffsetDip = {}) {
                drive = {owner, caption, priorTitle, title, 0, false};
                const auto timer = SetTimer(nullptr, 0, 10, timerProc);
                CHECK(timer != 0);
                if (!timer) return;
                RECT row{};
                CHECK(SendMessageW(app.listBox, LB_GETITEMRECT, 0, reinterpret_cast<LPARAM>(&row)) != LB_ERR);
                const auto y = topOffsetDip ? row.top + dip2px(*topOffsetDip, app.dpi) : (row.top + row.bottom - dip2px(4, app.dpi)) / 2;
                const auto pos = MAKELPARAM(row.right - dip2px(fromRightDip, app.dpi), y);
                SendMessageW(app.listBox, WM_MOUSEMOVE, 0, pos);
                SendMessageW(app.listBox, WM_LBUTTONDOWN, MK_LBUTTON, pos);
                SendMessageW(app.listBox, WM_LBUTTONUP, 0, pos);
                KillTimer(nullptr, timer);
                CHECK(drive.triggered);
            };
            click(120, L"编辑任务", L"Root", L"Edited inline");
            click(92, L"添加子任务", L"", L"Inline child");
            CHECK_EQ(app.rows.size(), 2u);
            // At 150%, x=52 is outside the old 32-DIP target, inside the new 38-DIP target.
            const auto disclosure = MAKELPARAM(52, 28);
            SendMessageW(app.listBox, WM_LBUTTONDOWN, MK_LBUTTON, disclosure);
            CHECK_EQ(app.rows.size(), 3u);
            SendMessageW(app.listBox, WM_LBUTTONDOWN, MK_LBUTTON, disclosure);
            CHECK_EQ(app.rows.size(), 2u);
            click(64, L"移到回收站？", nullptr, nullptr, 16);
            app.db.stop();
            auto stored = f.store.loadSnapshot();
            const auto* root = stored.ok() ? stored->findTask(f.root) : nullptr;
            CHECK(root && root->title == "Edited inline" && !root->removed());
            CHECK(stored.ok() && std::any_of(stored->tasks.begin(), stored->tasks.end(), [&](const TaskRow& task) {
                return task.parentId == f.root && task.title == "Inline child" && !task.removed();
            }));
            App::self = prev;
        } else { CHECK(false); }
        DestroyWindow(owner);
    }
    SetThreadDesktop(previous);
    CloseDesktop(desktop);
    return 0;
}

static void test_inline_forms_at_150_percent_dpi() {
    const auto thread = CreateThread(nullptr, 0, inlineFormsOnPrivateDesktop, nullptr, 0, nullptr);
    CHECK(thread != nullptr);
    if (!thread) return;
    DWORD code = 1;
    CHECK(WaitForSingleObject(thread, 10000) == WAIT_OBJECT_0 && GetExitCodeThread(thread, &code) && code == 0);
    CloseHandle(thread);
}
