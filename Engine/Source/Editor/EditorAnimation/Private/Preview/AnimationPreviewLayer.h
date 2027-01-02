#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::ui {

class Element;
struct KeyEvent;

} // namespace rocks::ui

namespace rocks::editor {

class EditorViewportGizmoModes;
class EditorViewportProjection;
class SceneViewElements;
class SkeletonPose;
struct EditorPreviewPick;
struct SkeletonViewPick;

// 애니메이션 미리 보기의 뼈대 위에 창이 얹는 도구다(Docs/Design/IkRig 6.9절): 본의 색을 바꾸고,
// 뼈대 다음에 더 그리고, 입력과 고르기를 먼저 받는다. AnimationPreviewSkeleton::SetLayer로 건다.
// 입력의 뜻은 EditorViewportInteraction과 같다. OnMarquee는 오지 않고 OnJointsPicked가 대신 온다.
// UI 스레드 전용이고, 이 함수들 안에서 SetLayer를 부르지 않는다.
//
// 사용 예:
//   class GoalLayer final : public AnimationPreviewLayer { ... };
//   (void)panel->Skeleton()->SetLayer(&layer);
//   ...
//   (void)panel->Skeleton()->SetLayer(nullptr);   // layer를 부수기 전에
class AnimationPreviewLayer : public EditorViewportInteraction {
public:
    // 관절마다의 강조색이다(SkeletonJointDrawOptions::accents). 뼈대를 그리기 전에 부른다. 다음
    // 부름까지 유효하다.
    virtual Span<const uint32> Accents(const SkeletonPose& pose) noexcept = 0;

    // 뼈대 다음에 그린다. pose는 World 자리의 지금 자세고, lines까지 선을 더할 수 있다. 오류를 주면
    // 그 프레임의 뼈대도 빠진다.
    virtual Result<void> Draw(const SkeletonPose& pose, const EditorViewportProjection& projection,
                              usize lines, SceneViewElements& out) noexcept = 0;
    // 보이는 캐릭터가 없어 그리지 않는 프레임이다. 다음 Draw까지 잡히지 않는다.
    virtual void Hide() noexcept = 0;

    // 클릭의 답이다. pick은 날것이고, bone은 뼈대가 읽은 것이다. 뼈대가 모르는 번호면 Ignored다.
    // 고른 것을 바꾸는 일은 모두 여기서 한다: 층이 걸린 동안 뼈대는 스스로 고르지 않는다.
    virtual void OnPicked(const EditorPreviewPick& pick, const SkeletonViewPick& bone) noexcept = 0;
    // 사각형에 닿은 본이다. 비어 있으면 오지 않는다.
    virtual void OnJointsPicked(Span<const SkeletonItemRef> joints,
                                const EditorViewportModifiers& modifiers) noexcept = 0;

    // F로 맞출 자리다(World). 빈 값이면 캐릭터를 맞춘다.
    virtual Optional<Box<double>> FocusBounds(const SkeletonPose& pose) const noexcept = 0;

    // 카메라가 쓰지 않은 키다(EditorPreviewViewportTool::OnKeyEvent).
    virtual bool OnKeyEvent(const ui::KeyEvent& key) noexcept = 0;
    // viewport의 모드 명령이 가는 곳이다. 없으면 null이다.
    virtual EditorViewportGizmoModes* GizmoModes() noexcept = 0;
    // 이름 위에 얹을 요소다. 마우스를 받지 않는다. 없으면 null이다. SetLayer가 한 번 읽는다.
    virtual SharedPtr<ui::Element> Overlay() const noexcept = 0;
};

} // namespace rocks::editor
