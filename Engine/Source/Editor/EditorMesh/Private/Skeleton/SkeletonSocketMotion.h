#pragma once

#include <Animation/Skeleton.h>
#include <Core/Math/Transform.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>

namespace rocks::editor {

// gizmo의 움직임을 소켓의 상대 변환에 적용한 값이다(Docs/Design/MeshEditor 17.8절 4 — UE
// FSkeletonSelectionEditMode::InputDelta). start와 delta는 끌기를 시작할 때부터의 것이고 joint는
// 부모 관절의 메시 공간 자리다(부모가 없으면 항등).
//
// 이동과 회전은 joint의 공간으로 바꾼다. joint의 배율이 0인 축으로는 움직이지 않고, 음수인 축은
// 거울로 본다. 크기는 소켓의 축마다 비를 곱한다. 회전의 각은 start에 가장 가까운 값이다. 이름과
// 부모는 그대로다.
//
// 사용 예:
//   const BoneSocket moved = MoveBoneSocket(start, joint, drag.Update(pixel));
BoneSocket MoveBoneSocket(const BoneSocket& start, const Transform& joint,
                          const EditorViewportGizmoDelta& delta) noexcept;

// 같은 움직임을 본의 자세에 더한 변환(PreviewBoneOffset::offset)에 적용한 값이다(17.13절 5). base는
// 더하지 않았을 때 본의 메시 공간 자리다. 규칙은 MoveBoneSocket과 같다.
//
// 사용 예:
//   const Transform moved = MoveBoneOffset(start, pose.Bases()[joint], drag.Update(pixel));
Transform MoveBoneOffset(const Transform& start, const Transform& base,
                         const EditorViewportGizmoDelta& delta) noexcept;

} // namespace rocks::editor
