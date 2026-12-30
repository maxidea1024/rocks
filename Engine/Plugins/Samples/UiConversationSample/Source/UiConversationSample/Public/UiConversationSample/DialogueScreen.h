#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <UiConversationSample/ConversationScript.h>
#include <UiScreens/Screen.h>

namespace rocks::ui {

class UiTimer;

} // namespace rocks::ui

namespace rocks::conversation_sample {

// 대화 견본 화면의
// controller다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.5절 5–9항). 화면
// 에셋(W_Conversation)의 트리에 화자 `Speaker`, 본문 `Body`(서식 텍스트), 선택지 목록 `Choices`가
// 있다.
// - 본문은 클러스터마다 revealMilliseconds에 하나씩 드러난다(0이면 바로 모두). 드러내는 동안에만
//   앱 프레임 타이머를 걸고, 화면이 활성이 아니면 멈춘다.
// - 확인(ConversationContinueActionId)은 드러내는 중이면 끝까지 드러내고, 선택지가 있으면 고른
//   선택지를 따르고, 없으면 다음 대사로 간다. 끝이면 화면을 닫는다.
// - 화면이 초점을 받을 수 있고(생성자가 focusable·Visible로 정한다) 선택지가 없는 대사에서는
//   화면이 초점을 가진다. 뒤에 있는 것은 마우스를 받지 않는다.
// - 선택지는 본문이 다 드러난 뒤 보이고 첫 항목을 골라 초점을 준다. 마우스 누름도 확인과 같다.
// 화면은 활성인 동안 입력 context ConversationInputContextId를 플레이어에 넣는다(올리는 쪽이 그
// 에셋을 상주시킨다 — Screen::SetInputMapping). 대사 시작·끝까지 드러냄·선택·끝마다
// `[Info][ConversationSample]` 줄을 남긴다(Sandbox self-test가 읽는다).
//
// 사용 예(화면 스택에 올리기):
//   (void)screen.Initialize(objects);    // 올리기 전에 채우려면 트리를 먼저 만든다
//   (void)screen.Start(script);          // 대본 사본을 쥔다
//   (void)stack.PushScreen(screen.Handle());
//
// 스레드: 게임 lane(창 스레드)이다.
ROCKS_CLASS()
class ROCKS_UICONVERSATIONSAMPLE_API DialogueScreen : public ui::Screen {
    ROCKS_GENERATED_BODY()

public:
    explicit DialogueScreen(Allocator& allocator) noexcept;
    ~DialogueScreen() noexcept;

    // script의 0번 대사부터 시작한다(대사 사본을 쥐므로 script는 놓아도 된다). 진행 중인 대화는
    // 버린다. 오류: 초기화 전 NotReady, 잘못된 대본 InvalidArgument(ConversationScript::Validate —
    // 화면은 그대로), 할당·Widget 쓰기 오류(화면이 일부만 바뀔 수 있다).
    Result<void> Start(const ConversationScript& script) noexcept;
    // 확인 동작이다. 처리했으면 참이다. 대화 중이 아니면 거짓이다.
    bool Continue() noexcept;
    // 시간을 seconds만큼 흘려 글자를 드러낸다(프레임 타이머가 부른다 — 시험은 직접 부른다). 0 이하·
    // 비유한 값과 드러내는 중이 아닐 때는 아무것도 하지 않는다. Element가 없으면 시간이 흐르지
    // 않는다.
    void Advance(double seconds) noexcept;

    // 클러스터 하나를 드러내는 시간(ms)이다(기본 30). 0이면 바로 모두 드러낸다. 음수·비유한 값은
    // InvalidArgument다.
    Result<void> SetRevealMilliseconds(float milliseconds) noexcept;
    float RevealMilliseconds() const noexcept;
    // 지금 대사 번호다(대화 중이 아니면 ConversationScriptEnd).
    int32 CurrentLine() const noexcept;
    bool IsRevealing() const noexcept;

    void OnInitialized() noexcept override;
    void OnActivated() noexcept override;
    void OnDeactivated() noexcept override;
    void OnHostAttached() noexcept override;
    void OnDestruct() noexcept override;

protected:
    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override;

private:
    // 트리에서 이름이 name인 Widget이다(없으면 빈 handle).
    ObjectHandle FindNamed(StringView name) const noexcept;
    // 대사 line을 보이고 처음부터 드러낸다(ConversationScriptEnd면 대화를 끝내고 화면을 닫는다).
    Result<void> ShowLine(int32 line) noexcept;
    // 지금 대사의 선택지로 목록을 채운다(보이지는 않는다).
    Result<void> FillChoices() noexcept;
    // 남은 글자를 모두 드러내고 선택지를 보인다. skipped는 확인으로 건너뛴 것인지다(로그).
    void FinishReveal(bool skipped) noexcept;
    // 선택지 목록을 보이고 첫 항목에 초점을 주거나, 감추고 초점을 화면으로 돌린다.
    void PresentChoices(bool shown) noexcept;
    // 드러내는 중이고 화면이 활성이고 앱에 붙었으면 프레임 타이머를 건다(이미 걸렸으면 그대로).
    void StartRevealTimer() noexcept;

    ROCKS_PROPERTY(Name = "revealMilliseconds", Edit, Category = "Conversation", Min = 0,
                   Help = "Milliseconds to reveal one character cluster; 0 shows the whole line.")
    float revealMilliseconds_ = 30;
    ROCKS_NATIVE() ObjectRegistry* objects_ = nullptr;
    ROCKS_NATIVE() Array<ConversationLine> lines_;
    ROCKS_NATIVE() int32 line_ = ConversationScriptEnd;
    ROCKS_NATIVE() bool revealing_ = false;
    // 드러낸 클러스터 수와, 다음 클러스터까지 쌓인 시간(ms)이다.
    ROCKS_NATIVE() usize revealed_ = 0;
    ROCKS_NATIVE() double elapsed_ = 0;
    ROCKS_NATIVE() SharedPtr<ui::UiTimer> timer_;
};

} // namespace rocks::conversation_sample
