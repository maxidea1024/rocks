#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct Transform;

} // namespace rocks

namespace rocks::editor {

// component의 상대 변환을 편집으로 바꾼다. 열린 Transaction이 있으면 실행 취소에 들어간다. 지금
// 값과 반올림 오차 안에서 같으면 아무것도 쓰지 않는다. 오류: component가 SceneComponent가 아님,
// 유효하지 않은 변환, 편집 쓰기의 오류.
//
// 사용 예:
//   TransactionScope scope(history, "Copy Rotation");
//   auto written = EditRelativeTransform(world, root, relative);
Result<void> EditRelativeTransform(World& world, ObjectHandle component,
                                   const Transform& relative) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
