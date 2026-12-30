#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <ToolElements/Inputs/TransformRow.h>

namespace rocks::editor {

// 배율의 절댓값이 이보다 크지 않은 축으로는 옮기거나 키우지 못한다.
inline constexpr double BoneScaleEpsilon = 1.0e-8;

// 부모의 음수 배율(거울) 안에서 본 회전이다. 부모 공간의 회전과 메시 공간의 회전을 서로 바꿀 때
// 쓴다. 거울이 없으면 그대로다. 두 번 부르면 처음 값이다.
Quatd MirrorTurn(const Quatd& turn, const Vec3d& scale) noexcept;

// 본의 자세에 더한 변환(PreviewBoneOffset::offset)에서 row에 해당하는 부분이 항등인지다. 셈하면서
// 생긴 오차는 항등으로 본다.
bool IsOffsetRowIdentity(const Transform& offset, ui::TransformRow row) noexcept;
// row의 부분을 항등으로 바꾼다.
void ResetOffsetRow(Transform& offset, ui::TransformRow row) noexcept;
// 오차만 남은 부분을 항등으로 바꾼다. 세 부분이 모두 항등이면 참이다.
bool SnapOffset(Transform& offset) noexcept;

} // namespace rocks::editor
