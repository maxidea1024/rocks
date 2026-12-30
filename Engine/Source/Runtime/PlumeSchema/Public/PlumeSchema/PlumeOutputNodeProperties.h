#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 단계 출력 노드(Plume.Output)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md). 함수·동적 입력이면 outputs가 입력 핀이고, 그
// 밖(모듈·단계 역할 — 빈 속성의 기본 모듈 포함)이면 입력은 매개변수 맵 Source 하나다.
ROCKS_STRUCT()
struct PlumeOutputNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeOutputNodeProperties(Allocator& allocator) noexcept : outputs(allocator) {
    }

    ROCKS_PROPERTY() PlumeScriptRole role = PlumeScriptRole::Module;
    // 이벤트 처리기·시뮬레이션 단계 id다(그 밖은 0).
    ROCKS_PROPERTY() Guid stageId;
    ROCKS_PROPERTY() Array<PlumeGraphPin> outputs;
};

} // namespace rocks
