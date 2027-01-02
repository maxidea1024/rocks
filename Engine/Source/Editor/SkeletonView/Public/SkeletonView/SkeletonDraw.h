#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <SkeletonView/BoneDrawMode.h>
#include <SkeletonView/LocalAxesMode.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonTreeFilter.h>

// 스켈레톤 viewport의 그리기 규칙이다(Docs/Design/MeshEditor 17.5절 3–8 — UE
// SkeletalDebugRendering, FAnimationViewportClient). 상태가 없다. 관절마다의 배열은 pose의 관절과
// 같은 수다.
namespace rocks::editor {

class SceneViewElements;
class SkeletonSelection;

// 관절 joint의 고르기 id다. 0은 고를 수 없는 것이다.
constexpr uint32 SkeletonJointElement(uint32 joint) noexcept {
    return joint + 1;
}

// 관절 수의 상한(uint16) 뒤가 소켓이다. item은 모델의 항목 번호다.
inline constexpr uint32 FirstSkeletonSocketElement = (1u << 16) + 1;

// 고른 본과 가상 본의 관절에 표시한다. 오류: 할당 실패.
ROCKS_SKELETONVIEW_API Result<void> MarkSelectedJoints(const SkeletonPose& pose,
                                                       const SkeletonSelection& selection,
                                                       Array<bool>& out) noexcept;

// mode로 그리는 관절에 표시한다(UE CalculateBonesToDraw). 자세를 구하지 않는 관절은 언제나 빠진다.
// accents에 색이 있는 관절은 고르지 않았어도 그린다(None이면 그리지 않는다). 오류: 할당 실패.
ROCKS_SKELETONVIEW_API Result<void> FindDrawnJoints(const SkeletonPose& pose,
                                                    Span<const bool> selected, BoneDrawMode mode,
                                                    Span<const uint32> accents,
                                                    Array<bool>& out) noexcept;

// 선형 색을 accents에 적을 색으로 바꾼다. 0이 되지 않는다.
ROCKS_SKELETONVIEW_API uint32 SkeletonAccentColor(const LinearColor& color) noexcept;

struct SkeletonJointDrawOptions {
    BoneDrawMode mode = BoneDrawMode::Selected;
    // 고르지 않은 본의 색이 번호마다 다르다.
    bool multiColor = false;
    // 관절 구의 반지름(cm)이다.
    double size = 1.0;
    // 관절마다의 강조색이다(SkeletonAccentColor). 0이면 없고, 배열이 비면 모두 없다. 고른 본의 색이
    // 먼저이고, 고른 본의 자손이라도 강조색을 쓴다.
    Span<const uint32> accents{};
};

// DrawSkeletonJoints가 더하는 선 수의 상한이다. 그리기 전에 너무 많은지 본다.
ROCKS_SKELETONVIEW_API usize CountSkeletonJointLines(Span<const bool> drawn) noexcept;

// drawn 관절의 구와 축, 자식으로 가는 뿔을 out에 더한다. 요소 id는 SkeletonJointElement다. 뿔은
// 부모 관절의 것이다. 오류: 할당 실패.
//
// 사용 예:
//   ROCKS_RETURN_IF_ERROR(MarkSelectedJoints(pose, selection, selected));
//   ROCKS_RETURN_IF_ERROR(FindDrawnJoints(pose, selected.View(), mode, {}, drawn));
//   return DrawSkeletonJoints(pose, selected.View(), drawn.View(), {.mode = mode}, out);
ROCKS_SKELETONVIEW_API Result<void>
DrawSkeletonJoints(const SkeletonPose& pose, Span<const bool> selected, Span<const bool> drawn,
                   const SkeletonJointDrawOptions& options, SceneViewElements& out) noexcept;

// item이 거르기에 맞고 그 부모 본이 pose에 있는 소켓이면 그 자리(pose의 공간)다. 부모 본이 없는
// 소켓은 메시의 원점에서 잰다.
ROCKS_SKELETONVIEW_API Optional<Transform> SkeletonSocketPose(const SkeletonModel& model,
                                                              const SkeletonPose& pose, uint32 item,
                                                              SkeletonSocketFilter filter) noexcept;

// DrawSkeletonSockets와 DrawSkeletonSocketAt 한 번이 더하는 선 수의 상한이다.
ROCKS_SKELETONVIEW_API usize CountSkeletonSocketLines(const SkeletonModel& model) noexcept;

// 부모에서 소켓까지의 선과, axes에 맞는 소켓의 마름모와 축을 out에 더한다. 마름모만 클릭을 받고 그
// 요소 id는 FirstSkeletonSocketElement 더하기 항목 번호다. 오류: 할당 실패.
ROCKS_SKELETONVIEW_API Result<void>
DrawSkeletonSockets(const SkeletonModel& model, const SkeletonPose& pose,
                    const SkeletonSelection& selection, SkeletonSocketFilter filter,
                    LocalAxesMode axes, SceneViewElements& out) noexcept;

// 소켓 item을 고르지 않은 모양으로 place에 그린다. 클릭을 받지 않는다. 복제해서 옮기는 동안 원래
// 소켓을 보이는 데 쓴다. 거르기에 걸렸거나 부모 본이 pose에 없으면 그리지 않는다. 오류: 할당 실패.
ROCKS_SKELETONVIEW_API Result<void> DrawSkeletonSocketAt(const SkeletonModel& model,
                                                         const SkeletonPose& pose, uint32 item,
                                                         const SkeletonSocketPlace& place,
                                                         SkeletonSocketFilter filter,
                                                         SceneViewElements& out) noexcept;

// 사각형(끝 포함)에 든 관절에 표시한다: 관절이 안에 있거나 자식까지의 선이 지나는 것이다(UE
// FrustumSelect). pixels는 관절마다의 화면 자리이고 카메라 뒤면 빈 값이다. 자세를 구하지 않는
// 관절은 빠진다. 오류: 할당 실패.
ROCKS_SKELETONVIEW_API Result<void> FindJointsInBox(const SkeletonPose& pose,
                                                    Span<const Optional<Vec2d>> pixels,
                                                    IntVec2 start, IntVec2 end,
                                                    Array<bool>& out) noexcept;

} // namespace rocks::editor
