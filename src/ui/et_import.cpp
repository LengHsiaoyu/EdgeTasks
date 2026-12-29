#include "et_app.hpp"
#include "../application/et_markdown.hpp"
#include <windowsx.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <utility>

namespace et {
namespace {
namespace fs = std::filesystem;
constexpr int pathId=7001, filesId=7002, browseId=7003, upId=7004, templateId=7005,
              importId=7006, statusId=7007, cancelId=7008, templateTextId=7010, copyId=7011;
constexpr size_t maxFileBytes=1024*1024;
constexpr wchar_t importClass[]=L"EdgeTasksMarkdownImport";
constexpr wchar_t templateClass[]=L"EdgeTasksMarkdownTemplate";

std::wstring readText(HWND h) {
    const int n=GetWindowTextLengthW(h);
    std::wstring s(size_t(n)+1,L'\0');
    s.resize(size_t(GetWindowTextW(h,s.data(),n+1)));
    return s;
}
bool markdownFile(const fs::path& file) {
    auto ext=file.extension().wstring();
    for (auto& ch:ext) ch=static_cast<wchar_t>(std::towlower(ch));
    return ext==L".md" || ext==L".markdown";
}
std::wstring crlf(std::wstring_view text) {
    std::wstring out;
    for (size_t i=0;i<text.size();++i) {
        if (text[i]==L'\n' && (i==0 || text[i-1]!=L'\r')) out+=L'\r';
        out+=text[i];
    }
    return out;
}
// copyText formerly lived here; the import template and feedback share the platform helper.
LRESULT CALLBACK templateProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    if (m==WM_CLOSE) { DestroyWindow(h); return 0; }
    if (m==WM_COMMAND && HIWORD(w)==BN_CLICKED) {
        if (LOWORD(w)==cancelId) { DestroyWindow(h); return 0; }
        if (LOWORD(w)==copyId) {
            auto text=readText(GetDlgItem(h,templateTextId));
            SetDlgItemTextW(h,statusId,copyText(h,text) ? L"已复制，可直接粘贴给 AI。" : L"剪贴板不可用，请手动复制。");
            return 0;
        }
    }
    return DefWindowProcW(h,m,w,l);
}
void showTemplate(HWND owner,const App& app) {
    const auto inst=GetModuleHandleW(nullptr);
    static const ATOM registered=[&] {
        WNDCLASSW wc{}; wc.hInstance=inst; wc.lpszClassName=templateClass;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.lpfnWndProc=templateProc;
        return RegisterClassW(&wc);
    }();
    if (!registered) return;
    constexpr int width=336, height=375;
    DialogSkin skin(fitDialogDpi(owner,app.dpi,width,height),app.darkTheme,L"Markdown 任务模板",L"复制给 AI，让它只输出相同格式。");
    auto h=createSkinnedPopup(owner,inst,templateClass,L"Markdown 任务模板",skin.px(width),skin.px(height));
    if (!h) return;
    skin.attach(h);
    // 原来仅把示例放入复制框，显示在外面的规则不会一并复制。
    auto example=crlf(u8to16(markdownPrompt()));
    auto prompt=skin.control(L"EDIT",example.c_str(),WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY,
                            22,75,292,209,templateTextId);
    SendMessageW(prompt,EM_SETSEL,0,0);
    skin.label(L"",20,291,296,20,statusId);
    auto copy=skin.button(L"复制模板",copyId,206,324,110,33,true);
    skin.button(L"返回",cancelId,130,324,68,33);
    runEmbeddedModal(h,copy);
}

struct ImportDialog {
    App& app;
    std::string listId;
    HWND h{}, files{}, path{};
    fs::path dir;
    std::vector<fs::directory_entry> entries;
    bool browsing=false, submitting=false, finished=false;

    void status(const std::wstring& text) { SetDlgItemTextW(h,statusId,text.c_str()); }
    fs::path typedPath() const {
        auto text=readText(path);
        if (const auto first=text.find_first_not_of(L" \t\r\n"); first!=text.npos)
            text=text.substr(first,text.find_last_not_of(L" \t\r\n")-first+1);
        else return {};
        if (text.size()>=2 && text.front()==L'"' && text.back()==L'"') text=text.substr(1,text.size()-2);
        if (text.empty()) return {};
        fs::path value(text);
        return value.is_absolute() ? value : dir/value;
    }
    void browse() {
        auto value=typedPath();
        std::error_code ec;
        auto initial=fs::is_directory(value,ec) ? value : value.parent_path();
        if (!fs::is_directory(initial,ec)) initial=dir;
        std::vector<wchar_t> filename(32768,L'\0');
        if (markdownFile(value) && fs::is_regular_file(value,ec)) {
            const auto name=value.filename().wstring();
            if (name.size()<filename.size()) std::copy(name.begin(),name.end(),filename.begin());
        }
        OPENFILENAMEW dialog{};
        dialog.lStructSize=sizeof(dialog);
        dialog.hwndOwner=GetAncestor(h,GA_ROOT);
        dialog.lpstrFilter=L"Markdown 文件 (*.md;*.markdown)\0*.md;*.markdown\0";
        dialog.lpstrFile=filename.data();
        dialog.nMaxFile=static_cast<DWORD>(filename.size());
        dialog.lpstrInitialDir=initial.empty() ? nullptr : initial.c_str();
        dialog.lpstrTitle=L"选择要导入的 Markdown 文件";
        dialog.Flags=OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_HIDEREADONLY|OFN_DONTADDTORECENT;
        browsing=true;
        const bool chosen=GetOpenFileNameW(&dialog)!=FALSE;
        const auto pickerError=chosen ? 0 : CommDlgExtendedError();
        browsing=false;
        if (!IsWindow(h)) return;
        if (chosen) {
            auto file=fs::path(filename.data());
            loadDirectory(file.parent_path());
            SetWindowTextW(path,file.c_str());
            status(L"已选中文件，点击「导入」继续。");
            SetFocus(GetDlgItem(h,importId));
        } else if (pickerError) {
            status(L"无法打开文件选择器，可粘贴完整路径或拖放文件。");
        }
    }
    void loadDirectory(fs::path next) {
        std::error_code ec;
        fs::directory_iterator it(next,fs::directory_options::skip_permission_denied,ec), end;
        if (ec) { status(L"无法打开此文件夹。"); return; }
        dir=std::move(next);
        SetWindowTextW(path,dir.c_str());
        entries.clear(); SendMessageW(files,LB_RESETCONTENT,0,0);
        bool truncated=false;
        size_t scanned=0;
        for (;it!=end;it.increment(ec)) {
            if (ec) break;
            if (++scanned>5000 || entries.size()>=500) { truncated=true; break; }
            std::error_code entryError;
            if (it->is_directory(entryError) || (!entryError && markdownFile(it->path()) && it->is_regular_file(entryError)))
                entries.push_back(*it);
        }
        std::sort(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.path().filename()<b.path().filename();});
        for (const auto& item:entries) {
            std::error_code entryError;
            const auto itemName=(item.is_directory(entryError) ? L"[文件夹]  " : L"")+item.path().filename().wstring();
            SendMessageW(files,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(itemName.c_str()));
        }
        status(truncated ? L"仅显示部分项目，可直接粘贴完整路径。" : ec ? L"部分项目无法读取。" : L"可双击文件，或粘贴路径后点「导入」。");
    }
    void select(bool open) {
        const auto i=SendMessageW(files,LB_GETCURSEL,0,0);
        if (i<0 || size_t(i)>=entries.size()) return;
        auto value=entries[size_t(i)].path();
        SetWindowTextW(path,value.c_str());
        if (open) submit();
    }
    void submit() {
        if (submitting || finished) return;
        auto file=typedPath();
        if (file.empty()) { status(L"请选择或粘贴 Markdown 文件路径。"); return; }
        std::error_code ec;
        if (fs::is_directory(file,ec)) { loadDirectory(std::move(file)); return; }
        if (!markdownFile(file) || !fs::is_regular_file(file,ec)) {
            status(L"请选择可读取的 .md 或 .markdown 文件。"); return;
        }
        std::ifstream input(file,std::ios::binary);
        if (!input) { status(L"无法读取该文件。"); return; }
        std::string bytes(maxFileBytes+1,'\0');
        input.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
        if (input.bad() || (input.fail() && !input.eof())) { status(L"读取文件失败。"); return; }
        bytes.resize(static_cast<size_t>(input.gcount()));
        if (bytes.size()>maxFileBytes) { status(L"文件超过 1 MiB，请拆分后再导入。"); return; }
        auto result=parseMarkdownTasks(bytes);
        if (!result.ok()) { status(u8to16(result.error().message)); return; }
        auto tasks=std::move(result.value());
        size_t count=tasks.size(), roots=0;
        for (auto& task:tasks) {
            if (!task.parent) ++roots;
            std::wstring error;
            if (!task.due.empty() && !parseDueText(u8to16(task.due),task.dueAt,error)) {
                status(L"第 "+std::to_wstring(task.line)+L" 行的任务："+error); return;
            }
        }
        submitting=true;
        status(L"正在导入，请稍候…");
        for (int id:{browseId,upId,templateId,importId,cancelId,pathId,filesId,6550})
            EnableWindow(GetDlgItem(h,id),FALSE);
        auto req=app.db.post([tasks=std::move(tasks),id=listId,ids=&app.ids,clock=&app.clock](Store& store,int64_t) {
            Services services(store,*ids,*clock);
            return CmdOutcome(services.importMarkdownTasks(id,tasks));
        });
        DbDone done;
        const bool returned=req && app.waitReq(req,INFINITE,done);
        if (!IsWindow(h)) return;
        submitting=false;
        for (int id:{browseId,upId,templateId,importId,cancelId,pathId,filesId,6550})
            EnableWindow(GetDlgItem(h,id),TRUE);
        if (!returned) { status(L"导入结果未确认，请检查清单。"); return; }
        if (!done.out.snap.ok()) { status(u8to16(done.out.snap.error().message)); return; }
        if (done.revision>app.uiRevision) {
            app.uiRevision=done.revision;
            app.applyCommitted(*done.out.snap);
        }
        const auto message=L"已导入 "+std::to_wstring(roots)+L" 个主任务、"+std::to_wstring(count-roots)+L" 个子任务。";
        status(message);
        SetDlgItemTextW(h,cancelId,L"完成");
        finished=true;
        for (int id:{browseId,upId,templateId,importId,pathId,filesId})
            EnableWindow(GetDlgItem(h,id),FALSE);
        SetFocus(GetDlgItem(h,cancelId));
    }
};

LRESULT CALLBACK importProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    auto* s=reinterpret_cast<ImportDialog*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (s && m==WM_CLOSE) { if (!s->browsing && !s->submitting) DestroyWindow(h); return 0; }
    if (s && m==WM_DROPFILES) {
        const auto drop=reinterpret_cast<HDROP>(w);
        if (!s->browsing && !s->submitting && !s->finished && DragQueryFileW(drop,0xFFFFFFFF,nullptr,0)==1) {
            const auto n=DragQueryFileW(drop,0,nullptr,0);
            std::wstring file(size_t(n)+1,L'\0');
            if (n && DragQueryFileW(drop,0,file.data(),n+1)) {
                SetWindowTextW(s->path,file.c_str());
                s->status(L"已选中文件，点击「导入」继续。");
            }
        } else if (!s->browsing && !s->submitting && !s->finished) s->status(L"每次请选择一个 Markdown 文件。");
        DragFinish(drop);
        return 0;
    }
    if (s && m==WM_COMMAND && !s->browsing && !s->submitting) {
        if (s->finished && LOWORD(w)!=cancelId && LOWORD(w)!=6550) return 0;
        switch (LOWORD(w)) {
        case pathId: if (HIWORD(w)==EN_CHANGE) EnableWindow(GetDlgItem(h,importId),TRUE); return 0;
        case filesId:
            if (HIWORD(w)==LBN_SELCHANGE) s->select(false);
            if (HIWORD(w)==LBN_DBLCLK) s->select(true);
            return 0;
        case browseId: s->browse(); return 0; // 旧实现只重读内嵌列表，不打开文件选择器。
        case upId:
            if (!s->dir.empty() && s->dir.parent_path()!=s->dir) s->loadDirectory(s->dir.parent_path());
            return 0;
        case templateId: showTemplate(h,s->app); return 0;
        case importId: s->submit(); return 0;
        case cancelId: DestroyWindow(h); return 0;
        }
    }
    return DefWindowProcW(h,m,w,l);
}
}

void App::importMarkdownDialog() {
    if (exiting || !IsWindow(panel) || activeEmbeddedModal(panel)) return;
    const auto* target=activeList();
    if (!target || !target->active()) return;
    const auto inst=GetModuleHandleW(nullptr);
    static const ATOM registered=[&] {
        WNDCLASSW wc{}; wc.hInstance=inst; wc.lpszClassName=importClass;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.lpfnWndProc=importProc;
        return RegisterClassW(&wc);
    }();
    if (!registered) return;
    constexpr int width=336, height=414;
    auto subtitle=L"导入到："+u8to16(target->name);
    DialogSkin skin(fitDialogDpi(panel,dpi,width,height),darkTheme,L"Markdown 批量导入",subtitle);
    ImportDialog state{*this,target->id};
    auto h=createSkinnedPopup(panel,inst,importClass,L"Markdown 批量导入",skin.px(width),skin.px(height));
    if (!h) return;
    state.h=h;
    SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&state));
    skin.attach(h);
    skin.label(L"文件路径（也可拖入文件）",20,69,296,20);
    state.path=skin.edit(pathId,22,96,229,25);
    SendMessageW(state.path,EM_SETLIMITTEXT,32767,0);
    skin.button(L"浏览",browseId,258,94,58,29);
    skin.button(L"上一级",upId,20,131,78,28);
    skin.button(L"查看模板",templateId,224,131,92,28);
    state.files=skin.control(L"LISTBOX",L"",WS_TABSTOP|WS_VSCROLL|LBS_NOTIFY|LBS_OWNERDRAWFIXED|
                             LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT,22,171,292,135,filesId);
    skin.styleList(state.files);
    skin.control(L"EDIT",L"",WS_TABSTOP|WS_VSCROLL|ES_READONLY|ES_MULTILINE|ES_AUTOVSCROLL,22,314,292,44,statusId);
    skin.button(L"关闭",cancelId,156,368,70,32);
    auto accept=skin.button(L"导入",importId,234,368,82,32,true);
    PWSTR downloads=nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads,KF_FLAG_DONT_VERIFY,nullptr,&downloads))) {
        std::error_code ec;
        if (fs::is_directory(downloads,ec)) state.loadDirectory(fs::path(downloads));
    }
    CoTaskMemFree(downloads);
    if (state.dir.empty()) state.status(L"粘贴文件或文件夹的完整路径，也可拖放文件。");
    DragAcceptFiles(h,TRUE);
    runEmbeddedModal(h,state.path,[&](const MSG& msg) {
        if (msg.message!=WM_KEYDOWN || msg.wParam!=VK_RETURN || state.submitting) return false;
        if (msg.hwnd==state.path && IsWindowEnabled(accept)) { state.submit(); return true; }
        if (msg.hwnd==state.files) { state.select(true); return true; }
        return false;
    });
}
}
