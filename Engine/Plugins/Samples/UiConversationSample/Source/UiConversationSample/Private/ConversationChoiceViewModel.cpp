#include <Object/ObjectSetter.h>
#include <UiConversationSample/ConversationChoiceViewModel.generated.h>
#include <UiConversationSample/ConversationChoiceViewModel.h>

namespace rocks::conversation_sample {

ConversationChoiceViewModel::ConversationChoiceViewModel(Allocator&) noexcept {
}

Result<void> ConversationChoiceViewModel::SetText(Text text) noexcept {
    text_ = Move(text);
    return NotifyChanged<&ConversationChoiceViewModel::text_>();
}

const Text& ConversationChoiceViewModel::GetText() const noexcept {
    return text_;
}

} // namespace rocks::conversation_sample
