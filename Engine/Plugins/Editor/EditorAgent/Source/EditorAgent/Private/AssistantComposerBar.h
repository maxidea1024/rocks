#pragma once

#include "AgentChat.h"
#include "AssistantComposerActions.h"
#include "AssistantParts.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 입력 칸의 아래 줄이다: 붙이기, 모드, 모델, 노력, ⋯, 그리고 오른쪽 끝의 멈추기와 보내기.
//
// 폭이 모자라면 이름을 빼고 아이콘만 두고, 그래도 모자라면 오른쪽 것부터 ⋯ 메뉴로 옮긴다. 멈추기와
// 보내기는 늘 보인다.
class AssistantComposerBar final : public ui::Element {
    ROCKS_UI_ELEMENT(AssistantComposerBar, Element)

public:
    // 줄의 왼쪽 끝에서 첫 아이콘의 그림까지다. 단추의 바탕이 그만큼 왼쪽으로 나온다.
    static constexpr float TextInset = 7.0f;

    AssistantComposerBar(Allocator& allocator, AssistantParts& parts,
                         AssistantComposerActions& actions) noexcept;
    ~AssistantComposerBar() noexcept override;

    Result<void> Build() noexcept;
    // chat이 nullptr이면 고를 것이 없다.
    Result<void> Refresh(const AgentChat* chat, bool maySend) noexcept;
    // 대화가 사라지기 전에 부른다. 보이는 것은 다음 Refresh까지 그대로 둔다(비웠다 채우면 대화를
    // 바꿀 때마다 줄이 한 프레임 비어 보인다).
    void ForgetChat() noexcept {
        chat_ = nullptr;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 줄에 단추로 두는 선택이다(모드, 모델, 노력).
    struct Choice {
        explicit Choice(Allocator& allocator) noexcept : id(allocator), shown(allocator) {
        }

        String id;
        // 보이는 값이다. 같으면 다시 셰이핑하지 않는다.
        String shown;
        SharedPtr<AssistantMenu> button;
        SharedPtr<ui::TextLabel> name;
        // 이름과 그 앞의 간격이다.
        SharedPtr<ui::Frame> nameBox;
        bool folded = false;
    };

    Result<void> Rebuild(const AgentChat& chat) noexcept;
    bool IsSameList(const AgentChat* chat) const noexcept;
    Result<void> MakeChoice(const AgentChatOption& option) noexcept;
    static Result<void> FillOption(AssistantComposerBar& bar, StringView id, bool heading,
                                   ui::MenuBuilder& menu) noexcept;
    Result<void> FillMore(ui::MenuBuilder& menu) noexcept;
    // 이름을 보일 때의 폭이다.
    static float FullWidth(const Choice& choice) noexcept;
    static void Show(const SharedPtr<ui::Element>& element, bool shows) noexcept;
    // 폭에 따라 보이는 것은 Collapsed가 아니라 Hidden으로 뺀다. 숨긴 것도 크기를 재 두므로 배치하는
    // 중에 보이게 바꿔도 그 프레임에 제 크기로 그려진다.
    static void ShowInLayout(const SharedPtr<ui::Element>& element, bool shows,
                             ui::Visibility shown = ui::Visibility::Visible) noexcept;

    AssistantParts& parts_;
    AssistantComposerActions& actions_;
    // 다음 Refresh까지 유효하다. 메뉴는 열 때 읽는다.
    const AgentChat* chat_ = nullptr;
    SharedPtr<AssistantMenu> attach_;
    SharedPtr<AssistantMenu> more_;
    SharedPtr<ui::Button> stop_;
    SharedPtr<ui::Button> send_;
    Array<Choice> choices_;
    // 줄에 두지 않는 선택이 있다.
    bool hasOthers_ = false;
    bool works_ = false;
    bool maySend_ = false;
    bool drawn_ = false;
};

} // namespace rocks::editor
