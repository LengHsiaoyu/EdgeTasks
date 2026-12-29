#include "et_app.hpp"
#include "../application/et_feedback.hpp"
#include "app_version.h"

namespace et {
namespace {
constexpr wchar_t dialogClass[]=L"EdgeTasksFeedback";
constexpr int problemId=7200, suggestionId=7201, detailsId=7202, addressId=7203,
              draftId=7204, copyId=7205, statusId=7206;
struct FeedbackDialog {
    DialogSkin& skin;
    FeedbackKind kind=FeedbackKind::Problem;
};

LRESULT CALLBACK feedbackProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    if (m==WM_CLOSE) { DestroyWindow(h); return 0; }
    auto* s=reinterpret_cast<FeedbackDialog*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if (s && m==WM_COMMAND && HIWORD(w)==BN_CLICKED) {
        const auto cmd=LOWORD(w);
        if (cmd==IDCANCEL) { DestroyWindow(h); return 0; }
        if (cmd==problemId || cmd==suggestionId) {
            s->kind=cmd==problemId ? FeedbackKind::Problem : FeedbackKind::Suggestion;
            s->skin.markPrimary(GetDlgItem(h,problemId),cmd==problemId);
            s->skin.markPrimary(GetDlgItem(h,suggestionId),cmd==suggestionId);

            SetDlgItemTextW(h,statusId,cmd==problemId ? L"可填写复现步骤、预期结果和实际结果。" : L"可说明你希望怎样使用这个功能。");
            return 0;
        }
        if (cmd==copyId || cmd==draftId) {
            auto edit=GetDlgItem(h,detailsId);
            const int length=GetWindowTextLengthW(edit);
            std::wstring description(length+1,L'\0');
            description.resize(GetWindowTextW(edit,description.data(),length+1));
            const auto utf8=u16to8(description);
            if (utf8.empty() || description.find_first_not_of(L" \t\r\n\u3000\u00a0")==description.npos) {
                SetDlgItemTextW(h,statusId,L"请先填写反馈内容。");
                SetFocus(edit);
                return 0;
            }
            const auto draft=makeFeedbackDraft(s->kind,ET_APP_VERSION,utf8);
            if (cmd==copyId) {
                SetDlgItemTextW(h,statusId,copyText(h,u8to16(draft.copyText()))
                    ? L"已复制收件人、主题和正文，可粘贴到网页邮箱。"
                    : L"暂时无法复制，可选中收件地址和正文手动复制。");
            } else {
                const auto uri=draft.mailto();
                if (uri.empty()) SetDlgItemTextW(h,statusId,L"文本较长，请改用「复制反馈」。");
                else {
                    const auto target=u8to16(uri);
                    const auto result=ShellExecuteW(h,L"open",target.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
                    SetDlgItemTextW(h,statusId,reinterpret_cast<INT_PTR>(result)>32
                        ? L"已请求打开邮件草稿；请在邮箱里确认发送。"
                        : L"无法打开默认邮件应用，请改用「复制反馈」。");
                }
            }
            return 0;
        }
    }
    return DefWindowProcW(h,m,w,l);
}
}

void App::feedbackDialog() {
    if (exiting || !IsWindow(panel) || activeEmbeddedModal(panel)) return;
    const auto instance=GetModuleHandleW(nullptr);
    static const ATOM registered=[instance] {
        WNDCLASSW wc{};
        wc.hInstance=instance; wc.lpszClassName=dialogClass;
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.lpfnWndProc=feedbackProc;
        return RegisterClassW(&wc);
    }();
    if (!registered) return;
    constexpr int width=340,height=352;
    DialogSkin skin(fitDialogDpi(panel,dpi,width,height),darkTheme,L"用户反馈",L"只打开草稿，不会自动发邮件。");
    const auto h=createSkinnedPopup(panel,instance,dialogClass,L"用户反馈",skin.px(width),skin.px(height));
    if (!h) return;
    FeedbackDialog state{skin};
    SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&state));
    skin.attach(h);
    skin.label(L"收件人",20,73,52,24);
    auto address=skin.edit(addressId,77,72,243,23);
    SetWindowTextW(address,u8to16(feedbackAddress).c_str());
    SendMessageW(address,EM_SETREADONLY,TRUE,0);
    skin.button(L"遇到问题",problemId,20,108,144,30,true);
    skin.button(L"功能建议",suggestionId,176,108,144,30);
    skin.label(L"反馈说明（请勿填写隐私信息）",20,151,300,24);
    auto description=skin.edit(detailsId,20,178,300,82,true);
    SendMessageW(description,EM_SETLIMITTEXT,8000,0);
    skin.label(L"可填写复现步骤、预期结果和实际结果。",20,269,300,34,statusId);
    skin.button(L"关闭",IDCANCEL,20,305,65,32);
    skin.button(L"复制反馈",copyId,92,305,92,32);
    skin.button(L"打开邮件草稿",draftId,191,305,129,32,true);
    runEmbeddedModal(h,description);
}
}
