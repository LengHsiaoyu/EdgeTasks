#include "../ui/et_app.hpp"
#include <shellapi.h>

// 拾边清单 EdgeTasks — 首轮 M0/M1
// 冷启动顺序 (规格 9.2): 数据目录 -> 单实例 -> 打开库 -> 窗口 -> 消息循环
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();   // manifest 已声明 PerMonitorV2, 此处兜底
    et::App app;
    std::wstring cmd = GetCommandLineW();
    // 跳过程序名本身
    if (!app.init(inst, cmd)) {
        // init 内部已弹窗说明原因; 第二实例静默退出
        return app.store.isOpen() ? 1 : (app.instance.isSecond ? 0 : 1);
    }
    int rc = app.runMessageLoop();
    app.shutdown();
    return rc;
}
