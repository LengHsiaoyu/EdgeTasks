#pragma once
#include <windows.h>
#include "../storage/et_store.hpp"
#include "../application/et_services.hpp"
#include "../application/et_worker.hpp"
#include "../platform/et_platform.hpp"
#include <vector>
#include <string>

namespace et {

class App;

struct FormOutcome {
    bool saved = false;
    Services::TaskForm values;
    bool addStep = false;   // 请求为当前根添加子任务
};

// 解析期限文本: 空->true+0; 非法->false+err
bool parseDueText(const std::wstring& text, int64_t& outMs, std::wstring& err);
// 格式化期限为 今天 18:00 / 明天 10:00 / 3月5日 / 2026年3月5日
std::wstring formatDue(int64_t ms);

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
    std::wstring search;              // 临时标题搜索 (不持久化, 小条不受影响)
    bool searchActive = false;
    HWND searchBox = nullptr;
    std::vector<TaskRow> undoGroup;   // 勾选撤销缓存 (5s)
    DWORD undoDeadline = 0;

    // ---- 状态 ----
    bool collapsed = false;
    bool showDone = false;
    bool trayOk = false;
    bool exiting = false;
    // worker 请求等待 (表单同步)
    uint64_t waitingId_ = 0;
    bool waitingHit_ = false;
    DbDone waitDone_;
    int dpi = 96;
    int panelXDip = 12, panelYDip = 48, panelWDip = 360, panelHDip = 520;
    double stripRatio = 0.09;
    bool stripTopmost = true;
    Tray tray;
    SingleInstance instance;
    HWND tip = nullptr;
    HFONT fTitle = nullptr, fBody = nullptr, fMeta = nullptr, fGlyph = nullptr;
    UINT taskbarCreatedMsg = 0;

    // ---- 行模型 ----
    struct Row { int kind; std::string id; };   // 0=根, 1=步骤, 2=完成根
    std::vector<Row> rows;
    int selRow = -1;

    // ---- 命中区 ----
    struct Zone { RECT px; int id; };
    std::vector<Zone> zones;
    static constexpr int Z_MIN = 1, Z_CLOSE = 2, Z_MENU = 3, Z_ADDLIST = 4,
                         Z_MORE = 5, Z_ADDTASK = 6, Z_DONE = 7, Z_SORT = 8;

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
    void editTaskAt(int idx);
    void newTask(std::optional<std::string> parentId);
    void newList();
    void renameActiveList();
    void selectListAsync(std::string listId);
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
    bool searchHit(const std::string& title8) const;
    void setSearchText(const std::wstring& w);
    void showListMenu(POINT ptScreen);
    void showMainMenu(POINT ptScreen);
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
    void drawRow(LPDRAWITEMSTRUCT dis);
    int rowHeightPx(const Row& r) const;
    void hitZoneClick(int id);
    void ensureFonts();
};

}  // namespace et
