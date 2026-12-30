#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeInputUsage.h>

namespace rocks {

// 그래프 입력 노드(Plume.Input)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeInput·
// FNiagaraInputExposureOptions 기본값).
ROCKS_STRUCT()
struct PlumeInputNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeInputNodeProperties(Allocator& allocator) noexcept : defaultValue(allocator) {
    }

    ROCKS_PROPERTY() Name name;
    // 타입 등록표 이름이다.
    ROCKS_PROPERTY() Name type;
    ROCKS_PROPERTY() bool isStatic = false;
    ROCKS_PROPERTY() PlumeInputUsage usage = PlumeInputUsage::Parameter;
    // 호출 노드에서 입력 순서다(UE CallSortPriority).
    ROCKS_PROPERTY() int32 callSortPriority = 0;
    ROCKS_PROPERTY() bool exposed = true;
    ROCKS_PROPERTY() bool required = true;
    ROCKS_PROPERTY() bool canAutoBind = false;
    ROCKS_PROPERTY() bool hidden = false;
    // 기본값 byte다(PlumeStoredParameter 값과 같은 형식 — 04-AssetModel 4.11.2절).
    ROCKS_PROPERTY() Array<uint8> defaultValue;
};

} // namespace rocks
