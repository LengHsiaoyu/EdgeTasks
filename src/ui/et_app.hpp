#pragma once
#include <windows.h>
#include "../storage/et_store.hpp"
#include "../application/et_services.hpp"
#include "../platform/et_platform.hpp"
#include <vector>
#include <string>

namespace et {

// 任务表单结果
struct FormOutcome {
    bool saved = false;
    Services::TaskForm values;
    bool addStep = false;   // 请求为当前根添加子任务
};

// 模态: 任务新建/编辑表单 (design/task.png)
FormOutcome showTaskForm(HWND parent, int dpi, const wchar_t* caption,
                         const Services::TaskForm* init, bool isRoot, bool allowStep);
// 模态: 单行文本输入 (新建/改名清单)
bool showPrompt(HWND parent, int dpi, const wchar_t* caption, const wchar_t* label,
                std::wstring& inout, std::wstring& errOut);
// 解析期限文本: 空->false+ok; 非法->false+err
bool parseDueText(const std::wstring& text, int64_t& outMs, std::wstring& err);
// 格式化期限为 今天 18:00 / 明天 10:00 / 3月5日 / 2026年3月5日
std::wstring formatDue(int64_t ms);

class App {
public:
    static App* self;

    bool init(HINSTANCE inst, const std::wstring& cmdLine);
    void shutdown();
    int runMessageLoop();

    // ---- 窗口 ----
    HWND panel = nullptr;
    HWND strip = nullptr;
    HWND listBox = nullptr;
    HINSTANCE inst = nullptr;

    // ---- 数据 ----
    Store store;
    WinUuid ids;
    WinClock clock;
    Services services{store, ids, clock};
    DbSnapshot snap;
    std::string activeListId;
    bool privacy = false;

    // ---- 状态 ----
    bool collapsed = false;
    bool showDone = false;
    bool trayOk = false;
    bool exiting = false;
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
    void collapse();
    void expand();
    void positionStrip();
    void positionPanel();
    void toggleRowAt(int idx);
    void editTaskAt(int idx);
    void newTask(std::optional<std::string> parentId);
    void newList();
    void renameActiveList();
    void showListMenu(POINT ptScreen);
    void showMainMenu(POINT ptScreen);
    void doExit(bool fromTray);
    void saveWindowPrefs();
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
