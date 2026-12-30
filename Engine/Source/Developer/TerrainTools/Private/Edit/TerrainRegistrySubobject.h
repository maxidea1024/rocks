#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// outer 아래 name으로 type 객체를 World Registry 생성(ConstructionContext — 형이 선언한
// subobject도 함께)으로 기록 없이 만든다. 변경 sink 기본 CreateSubobject와 새 지형 준비 단계(sink
// 기록 함수를 부르지 않는다 — TN2d3)가 쓴다. 돌려준 handle은 강한 참조로 쥐지 않는다(같은 게임
// 스레드 안에서 바로 주인에 잇는다). 실패는 생성의 오류다.
Result<ObjectHandle> TerrainCreateRegistrySubobject(World& world, ObjectHandle outer, TypeId type,
                                                    StringView name) noexcept;

} // namespace rocks
