#pragma once
#include <windows.h>
#include "../storage/et_store.hpp"
#include "../application/et_services.hpp"
#include "../application/et_worker.hpp"
#include "../platform/et_platform.hpp"
#include "et_skin.hpp"
#include <vector>
#include <string>
#include <unordered_set>

namespace et {

class App;

struct FormOutcome {
    bool saved = false;
    Services::TaskForm values;
    bool addStep = false;   // 请求为当前根添加子任务
};

// 空白表示无期限；Unix 时间戳 0 是一个合法时刻。
bool parseDueText(const std::wstring& text, std::optional<int64_t>& outMs, std::wstring& err);
// 格式化期限为 今天 18:00 / 明天 10:00 / 3月5日 / 2026年3月5日
std::wstring formatDue(int64_t ms);
std::wstring formatDueForEdit(int64_t ms);
std::wstring calendarDueText(const SYSTEMTIME& date, std::wstring_view time);
bool showDueCalendar(HWND owner, HWND field, int dpi, bool dark, std::optional<int64_t>& due);
int rowIndexAt(HWND list, POINT clientPoint);

// 任务写入描述 (表单提交用)
struct FormTarget {
    bool edit = false;                 // false=新建
    std::string taskId;                // edit 时有效
    std::string listId;
    std::optional<std::string> parentId;
    bool allowAddStep = false;         // 编辑根任务时显示"添加子任务"
    // 列表写入模式
    enum ListOp { None, CreateList, RenameList } listOp = None;
    std::string listIdForOp;           // RenameList 时有效
};

// 模态: 任务新建/编辑表单 (design/task.png)
// app 负责实际写库 (worker 线程); 成功返回时表单已关闭。
FormOutcome showTaskForm(App* app, HWND parent, int dpi, const wchar_t* caption,
                         const Services::TaskForm* init, const FormTarget& target);
// 模态: 单行文本输入 (新建/改名清单)
bool showPrompt(App* app, HWND parent, int dpi, const wchar_t* caption, const wchar_t* label,
                std::wstring& inout, std::wstring& errOut, const FormTarget& target);

class App {
public:
    static App* self;

    bool init(HINSTANCE inst, const std::wstring& cmdLine);
    void shutdown();
    int runMessageLoop();

    // ---- 表单侧调用 (在表单模态循环内被回调) ----
    // 提交任务/清单写入并等待 worker 结果; 返回空串=成功, 否则=错误中文 (输入保留)。
    std::wstring submitWrite(const FormTarget& target, const Services::TaskForm& form);
    // 列表名写入 (prompt): 返回空=成功
    std::wstring submitListWrite(const FormTarget& target, const std::wstring& name);

    // ---- 窗口 ----
    HWND panel = nullptr;
    HWND strip = nullptr;
    HWND listBox = nullptr;
    HINSTANCE inst = nullptr;

    // ---- 数据 (store 由 worker 线程访问; init/shutdown 例外) ----
    Store store;
    WinUuid ids;
    WinClock clock;
    DbWorker db;
    DbSnapshot snap;
    std::string activeListId;
    bool privacy = false;
    int64_t uiRevision = 0;

    // ---- M2 状态 ----
    std::string searchFold;            // 临时标题搜索 (不持久化, 小条不受影响)
    bool searchActive = false;
    HWND searchBox = nullptr;
    // std::vector<TaskRow> undoGroup;  // 旧 UI 缓存移至 worker，避免回包延迟。
    // DWORD undoDeadline = 0;        // 旧 32 位计时改用 64 位单调时钟。

    // ---- 状态 ----
    bool collapsed = false;
    bool showDone = false;
    bool trayOk = false;
    bool exiting = false;
    ThemeMode themeMode = ThemeMode::System;
    CloseMode closeMode = CloseMode::Ask;
    bool darkTheme = false;
    // worker 请求等待 (表单同步)
    uint64_t waitingId_ = 0;
    bool waitingHit_ = false;
    bool draining_ = false;
    DbDone waitDone_;
    int dpi = 96;  // Layout DPI follows the display; window size is independent.
    int monitorDpi = 96;
    EdgeResize panelResize, stripResize;
    int stripWDip=168,stripHDip=48;
    int panelXDip = 12, panelYDip = 48, panelWDip = 360, panelHDip = 520;
    double stripRatio = 0.09;
    bool stripTopmost = true;
    Tray tray;
    SingleInstance instance;
    HWND tip = nullptr;
    HFONT fTitle = nullptr, fBody = nullptr, fMeta = nullptr, fGlyph = nullptr, fHeading = nullptr;
    UINT taskbarCreatedMsg = 0;

    // ---- 行模型 ----
    struct Row { int kind; std::string id; bool hasSteps = false; bool expanded = false; }; // 0=根, 1=步骤, 2=完成根
    std::vector<Row> rows;
    // std::unordered_set<std::string> foldedRoots; // 旧版默认展开。
    std::unordered_set<std::string> expandedRoots;
    enum class RowPart { Body, Disclosure, Complete, Edit, AddStep, Delete };
    struct RowPointer {
        int index = -1;
        RowPart part = RowPart::Body;
        bool operator==(const RowPointer&) const = default;
    };
    RowPointer rowHover;
    RowPart pressedRowPart = RowPart::Body;
    std::string pressedRowId;

    // ---- 命中区 ----
    struct Zone { RECT px; int id; std::string listId{}; };
    std::vector<Zone> zones;
    POINT panelHover{-1, -1};
    static constexpr int Z_MIN = 1, Z_CLOSE = 2, Z_MENU = 3, Z_ADDLIST = 4,
                         Z_MORE = 5, Z_ADDTASK = 6, Z_DONE = 7, Z_SORT = 8, Z_LIST = 9, Z_SEARCH = 10;

    // ---- 操作 ----
    void refresh();
    void rebuildRows();
    // worker 结果处理
    void drainResults();
    // 表单等待: 泵消息直到 reqId 完成 (成功应用快照; 失败返回错误)
    bool waitReq(uint64_t reqId, DWORD ms, DbDone& out);
    void applyCommitted(const DbSnapshot& s);
    void postFire(DbCmd fn);
    void collapse();
    void expand();
    void positionStrip();
    void positionPanel();
    void toggleRowAt(int idx);
    bool toggleStepsAt(int idx, std::optional<bool> open = {});
    void editTaskAt(int idx);
    void newTask(std::optional<std::string> parentId);
    void newList();
    void renameActiveList();
    void selectListAsync(std::string listId);
    void cycleLists(int direction);
    void setSearchActive(bool enabled);
    // M2
    void sortMenu(POINT pt);
    void taskMenuAt(int rowIdx, POINT pt);
    void deleteRowAt(int idx);
    void moveTaskMenu(const std::string& taskId);
    void setSortAsync(std::string listId, SortMode m);
    void undoToggle();
    void nudge(int dir);
    void trashDialog();
    void manageLists();
    void importMarkdownDialog();
    void feedbackDialog();
    void aboutDialog();
    bool searchHit(const std::string& title8) const;
    void setSearchText(const std::wstring& w);
    // void showListMenu(POINT ptScreen);  // 旧的标签溢出菜单。
    void showListDropdown();
    void showMainMenu(POINT ptScreen);
    void loadAppearancePrefs();
    void setTheme(ThemeMode mode);
    void setAccentPalette(AccentPalette palette);
    void setAccentPreference(std::string key);
    // 逐项配色不再由应用写入。
    void refreshTheme();
    void requestClose();
    void setCloseMode(CloseMode mode);
    void hideToTray();
    void doExit(bool fromTray);
    void saveWindowPrefs();
    void writePrefsDirect();
    void showError(const Error& e);
    bool apply(const Result<DbSnapshot>& r, const char* what);
    void onTray(LPARAM lp);
    const ListRow* activeList() const { return snap.findList(activeListId); }
    std::vector<const TaskRow*> allTaskPtrs() const;

    // ---- 过程 ----
    static LRESULT CALLBACK PanelProc(HWND h, UINT m, WPARAM w, LPARAM l);
    static LRESULT CALLBACK StripProc(HWND h, UINT m, WPARAM w, LPARAM l);
    static LRESULT CALLBACK ListProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR ref);
    LRESULT onPanel(HWND h, UINT m, WPARAM w, LPARAM l);
    LRESULT onStrip(HWND h, UINT m, WPARAM w, LPARAM l);
    void drawPanel(HDC dc, const RECT& cl);
    void drawStrip(HDC dc, const RECT& cl);
    RECT panelListRect(const RECT& cl) const;
    void layoutPanelChildren(const RECT& cl);
    void drawRow(LPDRAWITEMSTRUCT dis);
    int rowHeightPx(const Row& r) const;
    void hitZoneClick(Zone zone);
    void ensureFonts();
    void releaseFonts();
    bool handleEdgeResize(HWND h,UINT message,WPARAM w,LPARAM l,bool stripWindow);
    void refreshUiScale();
};

}  // namespace et
