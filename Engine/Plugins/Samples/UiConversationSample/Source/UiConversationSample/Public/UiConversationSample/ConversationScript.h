#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <UiConversationSample/ConversationLine.h>

namespace rocks::conversation_sample {

// 다음 대사가 없다는 번호다(대화의 끝).
inline constexpr int32 ConversationScriptEnd = -1;

// 대화 견본의 대본 에셋이다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.5절
// 5항). 대화는 0번 대사에서 시작하고 번호를 따라간다. 같은 대사로 돌아가도 된다(반복 대화).
//
// 사용 예(코드로 만드는 두 줄 대본):
//   ConversationLine hello(allocator);
//   hello.speaker = Text::FromValue("Mira");
//   hello.body = Text::FromValue("Hello!");
//   hello.next = 1;
//   (void)script.lines.TryPushBack(Move(hello));
//   ...
//   (void)screen.Start(script);
ROCKS_CLASS()
class ROCKS_UICONVERSATIONSAMPLE_API ConversationScript final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit ConversationScript(Allocator& allocator) noexcept : lines(allocator) {
    }

    // 대사가 하나 이상이고 모든 next가 ConversationScriptEnd나 있는 대사 번호인지 본다. 아니면
    // InvalidArgument다.
    Result<void> Validate() const noexcept;

    ROCKS_PROPERTY(Edit, Category = "Conversation", ElementTitle = "speaker",
                   Help = "Lines of the conversation. It starts at the first line.")
    Array<ConversationLine> lines;
};

} // namespace rocks::conversation_sample
