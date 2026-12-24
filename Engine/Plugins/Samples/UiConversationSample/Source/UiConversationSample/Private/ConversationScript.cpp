#include <UiConversationSample/ConversationScript.generated.h>
#include <UiConversationSample/ConversationScript.h>

namespace rocks::conversation_sample {

Result<void> ConversationScript::Validate() const noexcept {
    const auto leads = [count = lines.Size()](int32 next) noexcept {
        return next == ConversationScriptEnd || (next >= 0 && static_cast<usize>(next) < count);
    };
    bool valid = !lines.IsEmpty();
    for (const ConversationLine& line : lines) {
        valid = valid && leads(line.next);
        for (const ConversationChoice& choice : line.choices) {
            valid = valid && leads(choice.next);
        }
    }

    return valid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::conversation_sample
