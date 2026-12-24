#pragma once

#include <Core/Containers/Array.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <UiConversationSample/ConversationChoice.h>

namespace rocks::conversation_sample {

// 대사 하나다(ConversationScript::lines). body는 서식 텍스트(스타일 시트 RS_Conversation의 태그와
// `<key name="E"/>`)이고, choices가 있으면 next 대신 고른 선택지의 next로 간다.
ROCKS_STRUCT()
struct ROCKS_UICONVERSATIONSAMPLE_API ConversationLine {
    ROCKS_GENERATED_BODY()

    explicit ConversationLine(Allocator& allocator) noexcept : choices(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Line") Text speaker;
    ROCKS_PROPERTY(Edit, Category = "Line", MultiLine, Help = "Rich text shown for this line.")
    Text body;
    ROCKS_PROPERTY(Edit, Category = "Line", Min = -1,
                   Help = "Index of the next line; -1 ends the conversation. Unused when the line "
                          "has choices.")
    int32 next = -1;
    ROCKS_PROPERTY(Edit, Category = "Line", ElementTitle = "text")
    Array<ConversationChoice> choices;
};

} // namespace rocks::conversation_sample
