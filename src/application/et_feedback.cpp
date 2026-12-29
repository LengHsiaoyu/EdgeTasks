#include "et_feedback.hpp"

namespace et {
namespace {
std::string encode(std::string_view text) {
    constexpr char hex[]="0123456789ABCDEF";
    std::string out;
    for (unsigned char c:text) {
        if ((c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') ||
            c=='-' || c=='.' || c=='_' || c=='~') out+=static_cast<char>(c);
        else { out+='%'; out+=hex[c>>4]; out+=hex[c&15]; }
    }
    return out;
}
}

FeedbackDraft makeFeedbackDraft(FeedbackKind kind,std::string_view version,std::string_view description) {
    FeedbackDraft result;
    result.subject=kind==FeedbackKind::Problem ? "拾边清单反馈：遇到问题" : "拾边清单反馈：功能建议";
    result.body="应用版本：";
    result.body+=version;
    result.body+="\r\n\r\n";
    for (size_t i=0;i<description.size();++i) {
        const auto c=description[i];
        if (c=='\n' || c=='\r') {
            result.body+="\r\n";
            if (c=='\r' && i+1<description.size() && description[i+1]=='\n') ++i;
        } else result.body+=c;
    }
    return result;
}

std::string FeedbackDraft::mailto() const {
    auto uri=std::string("mailto:")+feedbackAddress+"?subject="+encode(subject)+"&body="+encode(body);
    if (uri.size()>1900) return {};
    return uri;
}

std::string FeedbackDraft::copyText() const {
    return std::string("收件人：")+feedbackAddress+"\r\n主题："+subject+"\r\n\r\n"+body;
}
}
