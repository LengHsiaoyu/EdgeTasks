#include "application/et_feedback.hpp"
#include "test_util.hpp"

using namespace et;

static void test_mailto_encoding() {
    const auto d=makeFeedbackDraft(FeedbackKind::Problem,"0.1.2","中文 & ? + # %\n第二行\r末尾\r\n完成");
    CHECK_EQ(d.subject,"拾边清单反馈：遇到问题");
    CHECK_EQ(d.body,"应用版本：0.1.2\r\n\r\n中文 & ? + # %\r\n第二行\r\n末尾\r\n完成");
    const auto url=d.mailto();
    CHECK(url.starts_with("mailto:2096458572@qq.com?subject="));
    CHECK(url.find("&body=")!=url.npos);
    CHECK(url.find("%E4%B8%AD%E6%96%87%20%26%20%3F%20%2B%20%23%20%25%0D%0A")!=url.npos);
    CHECK(url.find('&')==url.rfind('&'));
    CHECK(url.find_first_of(" \r\n+#")==url.npos);
}

static void test_copy_and_large_draft() {
    const auto d=makeFeedbackDraft(FeedbackKind::Suggestion,"0.1.2",std::string(3000,'x'));
    CHECK_EQ(d.subject,"拾边清单反馈：功能建议");
    CHECK(d.mailto().empty());
    CHECK(d.copyText().starts_with("收件人：2096458572@qq.com\r\n主题："));
    CHECK(d.copyText().ends_with(std::string(3000,'x')));
}

int main() {
    RUN(test_mailto_encoding);
    RUN(test_copy_and_large_draft);
    return report("feedback");
}
