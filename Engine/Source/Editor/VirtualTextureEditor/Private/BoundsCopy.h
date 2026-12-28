#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

#include "BoundsCopyResult.h"

namespace rocks {

class EditorPackageSet;
class World;

} // namespace rocks

namespace rocks::editor {

// BoundsCopyComponent의 두 버튼이 하는 일이다(Docs/Design/VirtualTexture 9.1.1절). component가 붙은
// Actor의 root를 옮긴다. 편집으로 기록하므로 열린 Transaction이 있으면 실행 취소에 들어간다. World
// 객체를 빌리지 않은 자리에서 부른다. 오류: component가 이 World의 BoundsCopyComponent가 아님, 할당
// 실패, 편집 쓰기의 오류.
//
// 사용 예:
//   TransactionScope scope(history, "Copy Bounds");
//   auto copied = BoundsCopy::CopyBounds(world, packages, component);
//   if (copied && copied.Value().problem != BoundsCopyProblem::None) { /* 까닭을 알린다 */ }
//
// 스레드: 편집 World의 게임 스레드 전용이다.
class BoundsCopy {
public:
    // 가져올 Actor의 회전만 옮긴다.
    static Result<BoundsCopyResult> CopyRotation(World& world, ObjectHandle component) noexcept;

    // 회전은 지키고, 가져올 Actor의 범위를 덮도록 위치와 배율을 정한다. 아직 읽지 않은 메시의
    // 크기는 packages에서 읽는다.
    static Result<BoundsCopyResult> CopyBounds(World& world, EditorPackageSet& packages,
                                               ObjectHandle component) noexcept;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
