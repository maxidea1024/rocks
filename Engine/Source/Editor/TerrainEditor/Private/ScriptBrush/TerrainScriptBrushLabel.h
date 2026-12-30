#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// Actor의 화면 이름을 out에 쓴다: label이고, 비었으면 타입의 이름이다(Outliner의 줄과 같다). 오류:
// Actor나 타입을 읽지 못한 오류, 할당 실패.
Result<void> ReadTerrainActorLabel(World& world, ObjectHandle actor, String& out) noexcept;

// 타입의 짧은 이름이다: 도구 이름이고, 없으면 namespace를 뺀 이름이다. schema가 사는 동안 유효하다.
StringView TerrainShortTypeName(const TypeSchema& schema) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
