#pragma once
#include <string>
#include <string_view>

namespace et {
inline constexpr char feedbackAddress[]="2096458572@qq.com";

enum class FeedbackKind { Problem, Suggestion };
struct FeedbackDraft {
    std::string subject;
    std::string body;
    std::string copyText() const;
    // Empty if the encoded URL exceeds the practical limit for desktop clients.
    std::string mailto() const;
};
FeedbackDraft makeFeedbackDraft(FeedbackKind kind,std::string_view version,std::string_view description);
}
