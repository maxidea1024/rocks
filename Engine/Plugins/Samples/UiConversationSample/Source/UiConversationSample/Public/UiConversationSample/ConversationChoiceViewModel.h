#pragma once

#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::conversation_sample {

// 선택지 목록의 항목 하나다(DialogueScreen이 만들고 목록이 참조로 살린다). 엔트리가 `text`를
// 결합한다.
//
// 사용 예:
//   (void)item.SetText(choice.text.Clone());
//
// 스레드: 게임 lane(Registry 쓰기 규칙)이다.
ROCKS_CLASS()
class ROCKS_UICONVERSATIONSAMPLE_API ConversationChoiceViewModel : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ConversationChoiceViewModel(Allocator& allocator) noexcept;

    // 글자를 바꾸고 알린다. 오류: 통지 검사 실패(접근 문맥·스레드 — Object::NotifyChanged와 같다).
    Result<void> SetText(Text text) noexcept;
    const Text& GetText() const noexcept;

private:
    ROCKS_PROPERTY(Name = "text", Notify) Text text_;
};

} // namespace rocks::conversation_sample
