#pragma once

#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::conversation_sample {

// 채팅 기록 한 줄이다(ChatScreen::AddMessage가 만들고 목록이 참조로 살린다). 엔트리가 두 필드를
// 보통 글자 Widget에 결합하므로 body에 태그를 써도 서식이 되지 않는다.
//
// 사용 예:
//   (void)line.SetLine(Text::FromValue("Mira"), Text::FromValue("Hello!"));
//
// 스레드: 게임 lane(Registry 쓰기 규칙)이다.
ROCKS_CLASS()
class ROCKS_UICONVERSATIONSAMPLE_API ChatLineViewModel : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ChatLineViewModel(Allocator& allocator) noexcept;

    // 이름과 글자를 바꾸고 알린다. 오류: 통지 검사 실패(접근 문맥·스레드 — Object::NotifyChanged와
    // 같다).
    Result<void> SetLine(Text speaker, Text body) noexcept;
    const Text& Speaker() const noexcept;
    const Text& Body() const noexcept;

private:
    ROCKS_PROPERTY(Name = "speaker", Notify) Text speaker_;
    ROCKS_PROPERTY(Name = "body", Notify) Text body_;
};

} // namespace rocks::conversation_sample
