#pragma once

#include <UiFramework/Application/Application.h>
#include <UiScreens/BoundScreenAction.h>
#include <UiWidget/Core/UserWidget.h>

namespace rocks {

// 동작 표시줄의 단추 하나다(UE UCommonBoundActionButton — Docs/Design/UiToolkit 51.7절 UG3c 2항,
// "UG3c 구현 세부" 6항). BoundActionBarWidget이 entry로 만들고 SetRepresentedAction으로 표시할
// 화면 동작을 넣는다. 누르면 그 화면이 아직 활성이고 바인딩이 그대로일 때만 바인딩 콜백(뒤로
// 항목이면 그 화면 뒤로 가기)을 부른다 — 주입하지 않는다(UE와 같다).
//
// 이름 있는 하위 Widget: `button`(ButtonWidget — 필수), `actionName`(TextLabelWidget — 필수),
// `actionIcon`(ActionIconWidget — 선택). 트리 root가 비었으면 기본 트리(button 안 HorizontalBox에
// actionIcon·actionName)를 짓는다. 게임은 파생해 다른 트리를 짓는다.
//
// 사용 예(표시줄 밖에서 단추 하나를 직접 쓸 때):
//   auto made = tree->ConstructWidget(objects, GeneratedType<BoundActionButtonWidget>::Id(), "Ok");
//   (void)resolved->SetRepresentedAction(objects, info->Actions()[0], info->Player());
//
// 스레드: 엔진 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_UIWORLD_API BoundActionButtonWidget : public ui::UserWidget {
    ROCKS_GENERATED_BODY()

public:
    explicit BoundActionButtonWidget(Allocator& allocator) noexcept;

    // 표시할 화면 동작과 그 플레이어다(UE SetRepresentedAction). 이름·아이콘을 넣고 단추 클릭을
    // 건다. player가 이 단추의 소유 플레이어가 아니면 이름 앞에 "[P{n}]"을 붙인다. 필수 하위
    // Widget이 없으면 Error 한 번이고 그 부분은 비운다. 오류: Initialize 오류, 할당 실패.
    Result<void> SetRepresentedAction(ObjectRegistry& objects, const ui::BoundScreenAction& action,
                                      ObjectHandle player) noexcept;
    const ui::BoundScreenAction& RepresentedAction() const noexcept;
    ObjectHandle RepresentedPlayer() const noexcept;
    // 단추를 누른 것처럼 표시하는 동작을 실행한다(클릭 처리기와 같다 — 시험·키보드 단축). 화면이
    // 활성이 아니거나 BindingRevision이 다르면(낡은 단추) Debug를 남기고 아무것도 하지 않는다.
    // 실행했으면 참이다.
    bool ExecuteRepresentedAction(ObjectRegistry& objects) noexcept;
    // button 하위 Widget의 Element가 app에서 그 사용자·포인터의 capture를 쥐고 있는지다(표시줄이
    // 다시 만들기를 미룰 때 — UE IsSafeToUpdateDisplay). button을 찾지 못했으면 거짓이다.
    bool IsButtonCaptured(ObjectRegistry& objects, const ui::Application& app, uint32 user,
                          uint32 pointer) const noexcept;

protected:
    Result<void> OnInitializeTree(ObjectRegistry& objects) noexcept override;

private:
    ROCKS_NATIVE() ui::BoundScreenAction represented_;
    ROCKS_NATIVE() ObjectHandle player_ {};
    // 클릭 처리기가 쓰는 Registry다(SetRepresentedAction이 넣는다 — 엔진 Registry).
    ROCKS_NATIVE() ObjectRegistry* objects_ = nullptr;
    // OnClicked를 건 button Widget이다(한 번만 건다).
    ROCKS_NATIVE() ObjectHandle clickSource_ {};
    ROCKS_NATIVE() bool missingWarned_ = false;
};

} // namespace rocks
