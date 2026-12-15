#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 사용자 코드 노드(Plume.CustomCode)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, 6.6절).
ROCKS_STRUCT()
struct PlumeCustomCodeNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeCustomCodeNodeProperties(Allocator& allocator) noexcept
        : code(allocator), inputs(allocator), outputs(allocator) {
    }

    // Plume 코드 본문이다(HLSL 부분집합 — 표시 문구가 아니다).
    ROCKS_PROPERTY() String code;
    // GPU 전용 원문이다(CPU 이미터에서 쓰면 컴파일 오류).
    ROCKS_PROPERTY() bool gpuOnly = false;
    // 참이면 몸은 식 하나이고 그 값이 출력 핀 하나의 값이다(동적 입력 식 꼴 — UE
    // InitAsCustomHlslDynamicInput, 6.12.9절 PU4d4). 첫 입력은 맵 핀이어야 한다.
    ROCKS_PROPERTY() bool expression = false;
    ROCKS_PROPERTY() Array<PlumeGraphPin> inputs;
    ROCKS_PROPERTY() Array<PlumeGraphPin> outputs;
};

} // namespace rocks
