#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/Modes/EditorModeEdit.h>
#include <EditorViewport/Modes/EditorModeEditState.h>
#include <EditorViewport/Modes/EditorPickedItem.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class CommandList;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

class EditorViewportView;
class SceneViewElements;
class EditorViewportGizmoTarget;
struct PanelContext;
struct PanelSelfCheckContext;
struct PanelServices;

// 편집 모드 하나다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.4절 — UE UEdMode). 레벨
// viewport 입력을 먼저 받고, 장면 위에 표시를 그리고, Modes 패널에 자기 화면을 넣는다. 필요한
// 함수만 덮어쓴다. 기본 구현은 "관여하지 않음"이다.
//
// 사용 예:
//   class TerrainEditMode final : public EditorMode {
//       Result<void> Enter(const PanelServices& services) noexcept override;
//       void Exit() noexcept override;
//       bool OnPress(EditorViewportView& view,
//                    const EditorViewportPointer& pointer) noexcept override;
//       ...
//   };
//   auto token = levelEditor->Modes().Register({.id = "Terrain", ..., .make = ...});
//
// 수명: 처음 켤 때 만들어지고 등록을 뗄 때 부서진다. 끝낸 뒤 다시 켜면 같은 객체의 Enter가
// 불린다. 셸 UI 스레드에서만 불린다. 이 함수들 안에서 EditorModeManager::Activate를 부르면 그
// 함수가 끝난 뒤에 바뀐다(Enter·Exit 안에서는 Busy). 자기 등록 토큰은 이 함수들 안에서 놓지
// 않는다(Fatal).
class ROCKS_EDITORVIEWPORT_API EditorMode {
public:
    virtual ~EditorMode() = default;

    // 모드를 켠다. services는 셸 재료다(편집 세션, 에셋, 설정, 알림 등 — Exit가 끝날 때까지 산다).
    // 실패하면 모드는 켜지지 않고 Selection이 된다(Exit는 불리지 않는다 — 실패하기
    // 전에 한 일은 스스로 되돌린다).
    virtual Result<void> Enter(const PanelServices& services) noexcept = 0;
    // 모드를 끝낸다. 진행 중이던 누름은 이미 OnPressLost를 받았다. 레벨이 바뀔 때는 앞 World와 그
    // 기록부가 아직 살아 있다.
    // 여기서 문서를 새로 편집하지 않는다(레벨을 닫을 때는 저장 물음이 이미 끝났다).
    virtual void Exit() noexcept = 0;

    // 키다. 받으면 참이고 비행 조작과 명령에는 가지 않는다. 카메라를 끄는 중에는 오지 않는다.
    // 누름을 받은 키의 뗌은 늘 온다.
    virtual bool OnKey(EditorViewportView& view, const EditorViewportKey& key) noexcept;

    // 누름이다(pointer.button이 단추다). 받으면 참이고 그 누름의 끌기와 뗌도 여기로 온다. 받지
    // 않으면 gizmo, 선택, 카메라 순서로 간다. GizmoTarget을 주는 동안 gizmo 위의 왼쪽 누름은 오지
    // 않는다.
    virtual bool OnPress(EditorViewportView& view, const EditorViewportPointer& pointer) noexcept;
    virtual void OnDrag(EditorViewportView& view, const EditorViewportPointer& pointer) noexcept;
    virtual void OnRelease(EditorViewportView& view, const EditorViewportPointer& pointer) noexcept;
    // 받은 누름이 뗌 없이 끝났다(창 전환, 모드 바뀜). 마지막으로 받은 값으로 마무리한다.
    virtual void OnPressLost(EditorViewportView& view) noexcept;
    // 휠이다. notches는 칸 수이고 위로 굴리면 양수다. 받으면 참이고 카메라는 움직이지 않는다.
    // 카메라나 gizmo를 끄는 중에는 오지 않는다. 예: 식생 모드는 Ctrl과 함께면 붓 크기를 바꾼다.
    virtual bool OnWheel(EditorViewportView& view, const EditorViewportPointer& pointer,
                         float notches) noexcept;
    // 단추 없이 움직인 자리다. 표시를 바꿨으면 view.RequestRedraw()를 부른다. 빈 값이면 포인터가
    // viewport를 떠났거나 모드가 끝난다.
    virtual void OnHover(EditorViewportView& view,
                         const Optional<EditorViewportPointer>& pointer) noexcept;
    // 클릭과 사각형이다. 받으면 참이고 Actor 선택은 일어나지 않는다.
    virtual bool OnClick(EditorViewportView& view, const EditorViewportClick& click) noexcept;
    virtual bool OnMarquee(EditorViewportView& view, const EditorViewportMarquee& marquee) noexcept;
    // OnClick이 받지 않은 클릭에 맞은 컴포넌트와 그 인스턴스다. 화면의 GPU picking이 찾으므로 몇
    // 프레임 뒤에 온다. 빈 곳이거나, 지워지는 중이거나, 그 사이에 맞은 인스턴스가 사라졌으면
    // 비었다. 받으면 참이고 Actor 선택은 일어나지 않는다. 그 사이에 모드가 바뀌었으면 오지 않는다.
    // 예: 지형 spline의 메시를 누르면 그 segment를 고른다.
    virtual bool OnPicked(EditorViewportView& view, const EditorViewportClick& click,
                          const EditorPickedItem& item) noexcept;

    // 참인 동안 프레임마다 Tick이 불린다(지금 viewport에서만). 입력을 준 뒤와 Tick 뒤에 다시
    // 묻는다. 그 밖의 때(패널 단추, 다른 스레드의 결과)에 바뀌면 EditorModeManager::RequestUpdate를
    // 부른다. 할 일이 없을 때 거짓을 돌려주면 편집기가 프레임을 돌리지 않고 쉰다.
    virtual bool NeedsTick() const noexcept;
    // seconds는 앞 프레임부터 지난 시간이다.
    virtual void Tick(EditorViewportView& view, double seconds) noexcept;

    // pointer 자리의 커서 모양이다(빈 값이면 기본).
    virtual Optional<input::MouseCursor>
    Cursor(const EditorViewportView& view, const EditorViewportPointer& pointer) const noexcept;

    // 고른 Actor의 이동·회전·크기 gizmo를 그대로 쓰는가다. 거짓이면 그리지도 맞히지도 않는다.
    virtual bool UsesTransformGizmo() const noexcept;
    // gizmo로 Actor 대신 움직일 대상이다. 있으면 UsesTransformGizmo와 무관하게 이것을 쓰고, 누름,
    // hover, 커서를 모드보다 gizmo에 먼저 묻는다. 모드가 켜진 동안 산다.
    virtual EditorViewportGizmoTarget* GizmoTarget() noexcept;
    // actor를 새로 고를 수 있는가다. 거부한 까닭은 모드가 알린다. 고른 Actor를 따라 자기 대상을
    // 바꾸는 모드는 문서의 선택을 구독한다.
    virtual bool AllowsSelection(ObjectHandle actor) const noexcept;

    // 편집 명령을 어떻게 할지다. 메뉴와 툴바가 켜짐을 물을 때도 불리므로 빠르고 부수 효과가 없어야
    // 한다.
    virtual EditorModeEditState EditCommandState(EditorModeEdit edit) const noexcept;
    // 편집 명령을 한다. EditCommandState가 Process일 때만 온다. from은 명령을 낸 요소(viewport,
    // Outliner, Modes 패널)다. 명령이 창을 띄워야 하면 그 위에 띄운다.
    virtual void RunEditCommand(EditorModeEdit edit, const ui::Element& from) noexcept;

    // 장면 위에 그릴 선과 삼각형을 낸다(레벨 viewport마다, 그리는 프레임마다).
    virtual Result<void> AppendElements(const EditorViewportView& view,
                                        SceneViewElements& elements) noexcept;

    // 모드의 명령 목록이다. viewport와 Modes 패널이 자기 목록보다 먼저 키를 준다. 없으면 null이다.
    virtual SharedPtr<const ui::CommandList> Commands() const noexcept;

    // Modes 패널에 넣을 화면이 있는가다. 없으면 모드를 켜도 패널이 열리지 않는다.
    virtual bool HasPanel() const noexcept;
    // 화면을 만든다. 패널이 열릴 때마다 불린다. HasPanel이 참이면 반드시 덮어쓴다(기본은
    // Unsupported).
    virtual Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context) noexcept;

    // 모드의 셸 self-test다(51.9절). self-test가 만든 프로젝트의 레벨에서 모드가 켜진 채 불린다.
    // view의 카메라 앞에 넓은 바닥 하나가 있고 context의 capture, captureModal, sendModalKey,
    // drawFrames, panels가 차 있다. 마우스는 SendEditorViewportPointer로 보낸다. 레벨에 남긴 것과
    // 카메라는 부른 쪽이 되돌린다. 모드는 켠 채로 돌아온다. 실패를 Error로 남기고 거짓을 준다.
    // 기본은 참이다.
    virtual bool SelfCheck(EditorViewportView& view, const PanelSelfCheckContext& context) noexcept;
};

} // namespace rocks::editor
