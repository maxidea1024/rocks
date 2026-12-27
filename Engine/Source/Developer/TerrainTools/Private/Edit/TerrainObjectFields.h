#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// source의 리플렉션 필드 값을 같은 형의 target에 깊은 복사로 쓴다(UE DuplicateObject로 만든 객체의
// 값과 같다 — Docs/Design/Terrain 8.9.8절). 하위 클래스가 더한 필드까지 모두 옮긴다. 저장하지 않는
// 값(Transient), 이벤트, 엔진이 유지하는 값(ReadOnly이고 편집할 수 없는 것)은 옮기지 않는다. 편집
// 통지와 Transaction 밖의 쓰기이고 target 형의 적용 hook은 불린다. 새로 만든 객체에 쓴다.
//
// 오류: 형이 다르면 TypeMismatch, 다른 객체를 강하게 가리키는 필드는 사본이 무엇을 가리켜야 할지
// 정할 수 없어 Unsupported이고 필드 이름을 Error로 남긴다. 그 밖에는 읽기와 쓰기의 오류다. 오류면
// target은 바뀌지 않는다. 예:
//   auto copied = TerrainCopyObjectFields(world, oldLayer, newLayer);
Result<void> TerrainCopyObjectFields(World& world, ObjectHandle source,
                                     ObjectHandle target) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
