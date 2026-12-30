#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <UiScreens/Screen.h>

namespace rocks::conversation_sample {

// 채팅 견본 화면의
// controller다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.5절 10–14항). 화면
// 에셋(W_Chat)의 트리에 기록 목록 `History`, 입력란 `Input`, 보내기 버튼 `Send`가 있다.
// - Enter와 보내기 버튼은 모두 Send를 부른다. 초점을 잃어 온 확정은 보내기가 아니다.
// - 기록이 맨 아래에 있을 때 더한 줄은 따라 내려가고, 위를 보고 있으면 자리를 지킨다.
// - 기록은 maxLines줄까지고 넘으면 앞줄부터 버린다. 글자는 서식으로 해석하지 않는다.
// 여닫음과 보냄마다 `[Info][ConversationSample]` 줄을 남긴다(글자 내용은 남기지 않는다 — Sandbox
// self-test가 읽는다).
//
// 사용 예(받은 줄 더하기 — 화면에 올리기 전이면 Initialize를 먼저 부른다):
//   (void)chat.AddMessage(Text::FromValue("Mira"), "Meet me at the gate.");
//
// 스레드: 게임 lane(창 스레드)이다.
ROCKS_CLASS()
class ROCKS_UICONVERSATIONSAMPLE_API ChatScreen : public ui::Screen {
    ROCKS_GENERATED_BODY()

public:
    explicit ChatScreen(Allocator& allocator) noexcept;

    // 기록 끝에 한 줄을 더한다. 오류: 초기화 전 NotReady, 할당·목록 쓰기 오류(기록은 그대로거나
    // 앞줄만 빠진다).
    Result<void> AddMessage(Text speaker, StringView body) noexcept;
    // 입력란의 글자를 앞뒤 공백을 떼고 내 줄로 더한 뒤 입력란을 비우고 초점을 돌려준다. 보냈으면
    // 참이다. 남는 글자가 없거나 IME가 조합 중이거나 더하지 못했으면 거짓이고 입력란은 그대로다.
    bool Send() noexcept;

    // 남기는 줄 수다(기본 200). 0은 InvalidArgument다. 줄이면 앞줄부터 바로 버린다. 오류: 목록 쓰기
    // 오류(수는 바뀐다 — 다음 줄을 더할 때 다시 맞춘다).
    Result<void> SetMaxLines(uint32 count) noexcept;
    uint32 MaxLines() const noexcept;
    // 지금 기록 줄 수다(초기화 전 0).
    usize LineCount() const noexcept;

    void OnInitialized() noexcept override;
    void OnActivated() noexcept override;
    void OnDeactivated() noexcept override;
    void OnHostAttached() noexcept override;

protected:
    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override;

private:
    // 트리에서 이름이 name인 Widget이다(없으면 빈 handle).
    ObjectHandle FindNamed(StringView name) const noexcept;
    // 기록이 keep줄을 넘지 않게 앞줄을 버린다. 오류: 할당·목록 쓰기 오류(기록은 그대로).
    Result<void> TrimLines(usize keep) noexcept;
    // 기록을 맨 아래로 넘긴다(Element가 없으면 아무 일도 하지 않는다).
    void ScrollHistoryToEnd() noexcept;
    void FocusInput() noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "maxLines", Edit, Category = "Chat", Min = 1,
                   DisplayName = "Max Lines",
                   Help = "Number of messages kept; older messages are dropped first.")
    uint32 maxLines_ = 200;
    ROCKS_NATIVE() ObjectRegistry* objects_ = nullptr;
};

} // namespace rocks::conversation_sample
