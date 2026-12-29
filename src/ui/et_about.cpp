#include "et_app.hpp"
#include "../application/et_update.hpp"
#include "app_version.h"
#include <winhttp.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <thread>
#include <utility>

namespace et {
namespace {
constexpr wchar_t aboutClass[]=L"EdgeTasksAbout";
constexpr int kCheck=7301,kRelease=7302,kStatus=7303;
constexpr UINT_PTR kPoll=1;
struct InternetHandle {
    HINTERNET value=nullptr;
    ~InternetHandle() { if (value) WinHttpCloseHandle(value); }
};

struct CheckResult {
    std::optional<ReleaseTarget> release;
    std::wstring error;
};

CheckResult fetchRelease(const std::string& repo) {
    const auto path=u8to16(latestReleasePath(repo));
    auto networkError=[] { return CheckResult{{},L"无法连接 GitHub，请检查网络后再试。"}; };
    InternetHandle session{WinHttpOpen(L"EdgeTasks/" ET_APP_VERSION,
                          WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0)};
    if (!session.value || !WinHttpSetTimeouts(session.value,3500,3500,4500,4500)) return networkError();
    InternetHandle connection{WinHttpConnect(session.value,L"github.com",INTERNET_DEFAULT_HTTPS_PORT,0)};
    if (!connection.value) return networkError();
    InternetHandle request{WinHttpOpenRequest(connection.value,L"GET",path.c_str(),nullptr,
                           WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE)};
    if (!request.value) return networkError();
    // Examine the first response; never forward the request to a redirect destination.
    DWORD features=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    if (!WinHttpSetOption(request.value,WINHTTP_OPTION_DISABLE_FEATURE,&features,sizeof(features)) ||
        !WinHttpSendRequest(request.value,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0) ||
        !WinHttpReceiveResponse(request.value,nullptr)) return networkError();
    DWORD code{},bytes=sizeof(code);
    if (!WinHttpQueryHeaders(request.value,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX,&code,&bytes,WINHTTP_NO_HEADER_INDEX)) return networkError();
    if (code==403 || code==429) return {{},L"GitHub 暂时限制访问，请稍后再试。"};
    if (code==404) return {{},L"未找到公开发行版，请确认仓库和 Release 已公开。"};
    if (code==301 || code==302 || code==303 || code==307 || code==308) {
        wchar_t location[512]{};
        bytes=sizeof(location);
        if (WinHttpQueryHeaders(request.value,WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,
                                location,&bytes,WINHTTP_NO_HEADER_INDEX)) {
            if (auto release=releaseFromRedirect(repo,u16to8(location))) return {std::move(release),{}};
        }
    }
    return {{},L"未识别到正式版本，请在发布页确认标签为 vX.Y.Z。"};
}

struct ReleaseSource {
    std::string repo;
    bool invalid=false;
};
ReleaseSource source() {
    // An optional UTF-8 sidecar is read from the executable's directory, not the current directory.
    std::wstring path(32768,L'\0');
    const auto size=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
    if (size && size<path.size()) {
        path.resize(size);
        const auto config=std::filesystem::path(path).parent_path()/L"EdgeTasks.update.txt";
        std::ifstream input(config,std::ios::binary);
        if (input) {
            char bytes[513];
            input.read(bytes,sizeof(bytes));
            if (input.bad() || input.gcount()>512) return {{},true};
            auto repo=parseReleaseRepo(std::string_view(bytes,static_cast<size_t>(input.gcount())));
            return repo ? ReleaseSource{std::move(*repo),false} : ReleaseSource{{},true};
        }
    }
    if (std::string_view(ET_RELEASE_REPO).empty()) return {};
    auto repo=parseReleaseRepo(ET_RELEASE_REPO);
    return repo ? ReleaseSource{std::move(*repo),false} : ReleaseSource{{},true};
}

struct PendingCheck { std::string repo; std::shared_future<CheckResult> result; };
PendingCheck pending;
std::shared_future<CheckResult> startCheck(const std::string& repo) {
    if (pending.result.valid() && pending.result.wait_for(std::chrono::seconds(0))!=std::future_status::ready)
        return pending.repo==repo ? pending.result : std::shared_future<CheckResult>{};
    std::packaged_task<CheckResult()> task([repo]{ return fetchRelease(repo); });
    auto future=task.get_future().share();
    std::thread(std::move(task)).detach();
    pending={repo,future};
    return future;
}

struct About {
    std::string repo, url;
    std::shared_future<CheckResult> future;
};
void status(HWND h,const wchar_t* text) { SetDlgItemTextW(h,kStatus,text); }
LRESULT CALLBACK aboutProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    auto* data=reinterpret_cast<About*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (m==WM_CLOSE) { DestroyWindow(h); return 0; }
    if (data && m==WM_COMMAND && HIWORD(w)==BN_CLICKED) {
        if (LOWORD(w)==IDCANCEL) { DestroyWindow(h); return 0; }
        if (LOWORD(w)==kCheck && !data->repo.empty() && !data->future.valid()) {
            try { data->future=startCheck(data->repo); }
            catch (...) { status(h,L"无法启动更新检查，请稍后再试。"); return 0; }
            if (!data->future.valid()) { status(h,L"已有更新检查进行中，请稍后再试。"); return 0; }
            if (!SetTimer(h,kPoll,100,nullptr)) {
                data->future={}; status(h,L"无法显示检查结果，请稍后再试。"); return 0;
            }
            status(h,L"正在检查 GitHub Releases…");
            EnableWindow(GetDlgItem(h,kCheck),FALSE);
            SetFocus(GetDlgItem(h,IDCANCEL));
            return 0;
        }
        if (LOWORD(w)==kRelease && !data->url.empty()) {
            const auto url=u8to16(data->url);
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(h,L"open",url.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32)
                status(h,L"无法打开浏览器。请在浏览器中访问配置的 GitHub 仓库发布页。");
            return 0;
        }
    }
    if (data && m==WM_TIMER && w==kPoll && data->future.valid() &&
        data->future.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        KillTimer(h,kPoll);
        try {
            const auto& r=data->future.get();
            if (r.release && r.release->version>parseReleaseVersion(ET_APP_VERSION).value()) {
                data->url=r.release->url;
                status(h,(L"发现新版本 "+u8to16(r.release->tag)+L"。打开发布页下载新版 EXE。").c_str());
            } else if (r.release) status(h,L"当前版本已是最新版本，或高于公开发行版。");
            else status(h,r.error.c_str());
        } catch (...) { status(h,L"检查更新失败，请稍后再试。"); }
        data->future={};
        EnableWindow(GetDlgItem(h,kCheck),TRUE);
        return 0;
    }
    return DefWindowProcW(h,m,w,l);
}
}

void App::aboutDialog() {
    if (exiting || !IsWindow(panel) || activeEmbeddedModal(panel)) return;
    if (collapsed) expand();

    const auto instance=GetModuleHandleW(nullptr);
    static const auto registered=[instance] {
        WNDCLASSW cls{}; cls.hInstance=instance; cls.lpfnWndProc=aboutProc;
        cls.lpszClassName=aboutClass; cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        return RegisterClassW(&cls);
    }();
    if (!registered) return;
    constexpr int width=338,height=276;
    DialogSkin skin(fitDialogDpi(panel,dpi,width,height),darkTheme,L"关于拾边清单",L"EdgeTasks · Windows x64");
    auto h=createSkinnedPopup(panel,instance,aboutClass,L"关于拾边清单",skin.px(width),skin.px(height));
    if (!h) return;
    const auto config=source();
    About state{config.repo,latestReleaseUrl(config.repo),{}};
    SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&state));
    skin.attach(h);
    skin.label(L"当前版本：" ET_APP_VERSION,20,79,298,24,7304);
    auto channel=config.repo.empty() ? std::wstring(L"更新渠道：GitHub Releases") : L"更新渠道："+u8to16(config.repo);
    skin.label(channel.c_str(),20,114,298,48);
    skin.label(config.invalid ? L"更新源无效：请在 EdgeTasks.update.txt 中填写 GitHub 的 owner/repo。" :
        config.repo.empty() ? L"尚未配置发布仓库，暂不能检查更新。" : L"仅在点击时联网查询，不自动下载或安装。",
        20,172,298,43,kStatus);
    auto close=skin.button(L"关闭",IDCANCEL,20,226,62,34);
    auto release=skin.button(L"打开发布页",kRelease,90,226,97,34);
    auto check=skin.button(L"检查更新",kCheck,195,226,123,34,true);
    EnableWindow(release,!config.repo.empty());
    EnableWindow(check,!config.repo.empty());
    runEmbeddedModal(h,config.repo.empty() ? close : check);
}
}
