#pragma once

#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Style/ClassIconCache.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Button;
class Frame;
class HorizontalStack;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 이름 줄 잠금 단추 여백이다(UE SDetailNameArea — 칸 여백 4·0·4·0, 내용 여백 4·2).
inline constexpr float InspectorLockSlotPadding = 4.0f;
inline constexpr float InspectorLockContentPaddingX = 4.0f;
inline constexpr float InspectorLockContentPaddingY = 2.0f;
// 이름 줄 선택 이름 왼쪽·위아래 여백이다(격자 검색 줄 여백과 맞춘다).
inline constexpr float InspectorNameAreaPadding = 4.0f;

// Inspector 보기의 이름 줄이다(Docs/Design/RocksStrata 29장 ST6d3a — UE SDetailNameArea): 왼쪽에
// 클래스 아이콘과 선택 이름, 그다음 쓰는 쪽이 준 내용(컴포넌트 더하기 단추 — UE CustomContentSlot),
// 오른쪽 끝에 잠금 단추(아이콘 Lock·Unlock, 툴팁). 단추 누름은
// SetOnLockClicked로 알리고 상태는 보기가 SetLocked로 준다(이 요소는 상태를 바꾸지 않는다). 소유
// 스레드 전용이다.
class InspectorNameArea final : public ui::Element {
    ROCKS_UI_ELEMENT(InspectorNameArea, ui::Element)

public:
    InspectorNameArea(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~InspectorNameArea() noexcept override;

    // 이름 글·단추를 만든다. 한 번만 부른다(AlreadyExists). 셰이퍼가 없으면 InvalidArgument,
    // 만들기 오류.
    Result<void> Initialize() noexcept;

    // 선택 이름을 보인다. 오류는 글자 묶기 오류다.
    Result<void> SetSelectionName(const Text& name) noexcept;
    // 이름 앞 클래스 아이콘을 보인다(47장 47.1절 — UE BuildObjectNameArea). types가 null이면
    // 아이콘이 없다(여럿을 골랐거나 World 객체가 아니다). 실패는 Warning이다.
    void SetClassIcon(TypeRegistry* types, TypeId type) noexcept;
    // 잠금 아이콘을 맞춘다(실패는 Warning).
    void SetLocked(bool locked) noexcept;
    void SetOnLockClicked(Delegate<void()>&& callback) noexcept;
    // 이름과 잠금 단추 사이에 content를 둔다(Docs/Design/RocksStrata 47.6.1절 7). 한 번만 부른다
    // (AlreadyExists). 오류: Initialize 전 NotReady, 할당 실패.
    Result<void> SetCustomContent(const SharedPtr<ui::Element>& content) noexcept;

    // 시험 접근자다.
    ui::TextLabel* NameLabel() const noexcept;
    ui::Button* LockButton() const noexcept;
    ui::Frame* ClassIcon() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::HorizontalStack> stack_;
    SharedPtr<ui::Frame> classIcon_;
    ClassIconCache icons_;
    SharedPtr<ui::TextLabel> name_;
    // 쓰는 쪽 내용의 자리다(비어 있으면 크기가 없다).
    SharedPtr<ui::HorizontalStack> custom_;
    SharedPtr<ui::Button> lock_;
    SharedPtr<ui::Frame> lockIcon_;
    Delegate<void()> lockClicked_;
};

} // namespace rocks::editor
