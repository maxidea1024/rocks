#pragma once

#include <Localization/Text.h>
#include <Meta/Annotations.h>

namespace rocks::conversation_sample {

// 대사에 딸린 선택지 하나다(ConversationLine::choices). text는 목록에 보이는 글자, next는 골랐을 때
// 갈 대사 번호다(ConversationScriptEnd면 대화가 끝난다).
ROCKS_STRUCT()
struct ROCKS_UICONVERSATIONSAMPLE_API ConversationChoice {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Choice") Text text;
    ROCKS_PROPERTY(Edit, Category = "Choice", Min = -1,
                   Help = "Index of the line this choice leads to; -1 ends the conversation.")
    int32 next = -1;
};

} // namespace rocks::conversation_sample
