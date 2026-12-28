#pragma once

#include "DebugDrawShape.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 찾은 지속 도형 하나다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.7절 —
// UE FDebugPrim_PersistentShape). script는 태그를 가진 형식 스크립트 번호(PlumeCompiledScriptAt —
// 실행 데이터가 바뀌면 인스턴스를 다시 초기화하므로 번호가 낡지 않는다)이고, simSpaceIsLocal은 그
// 스크립트 이미터가 로컬 공간인가다. names는 도형 매개변수 태그 이름(`<key>.<이름>` — 도형별 이름
// 차례)이다.
struct DebugDrawPortShape {
    explicit DebugDrawPortShape(Allocator& allocator) noexcept : names(allocator) {
    }

    DebugDrawShape shape = DebugDrawShape::Line;
    int32 script = -1;
    bool simSpaceIsLocal = false;
    Array<String> names;
};

} // namespace rocks
