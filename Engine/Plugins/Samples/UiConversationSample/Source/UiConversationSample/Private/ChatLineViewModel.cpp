#include <Object/ObjectSetter.h>
#include <UiConversationSample/ChatLineViewModel.generated.h>
#include <UiConversationSample/ChatLineViewModel.h>

namespace rocks::conversation_sample {

ChatLineViewModel::ChatLineViewModel(Allocator&) noexcept {
}

Result<void> ChatLineViewModel::SetLine(Text speaker, Text body) noexcept {
    speaker_ = Move(speaker);
    body_ = Move(body);
    auto named = NotifyChanged<&ChatLineViewModel::speaker_>();
    auto written = NotifyChanged<&ChatLineViewModel::body_>();
    return named ? Move(written) : Move(named);
}

const Text& ChatLineViewModel::Speaker() const noexcept {
    return speaker_;
}

const Text& ChatLineViewModel::Body() const noexcept {
    return body_;
}

} // namespace rocks::conversation_sample
