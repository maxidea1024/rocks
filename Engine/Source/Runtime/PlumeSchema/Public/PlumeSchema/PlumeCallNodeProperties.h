#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <PlumeSchema/PlumeFunctionDebugState.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 스크립트·포트 함수 호출 노드(Plume.Call)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeFunctionCall). 핀 목록은 대상
// interface의 사본이고 갱신은 편집기·컴파일러가 한다.
ROCKS_STRUCT()
struct PlumeCallNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeCallNodeProperties(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator) {
    }

    // 부르는 스크립트 자산이다(포트 함수면 null — 노드 속성 안 자산 참조는 MaterialSchema와 같다).
    ROCKS_PROPERTY() AssetId script;
    ROCKS_PROPERTY() Guid scriptVersion;
    // 포트 함수 이름이다(스크립트 호출이면 None).
    ROCKS_PROPERTY() Name function;
    // 포트 종류 이름이다(스크립트 호출이면 None).
    ROCKS_PROPERTY() Name portType;
    ROCKS_PROPERTY() PlumeFunctionDebugState debugState = PlumeFunctionDebugState::NoDebug;
    ROCKS_PROPERTY() Array<PlumeGraphPin> inputs;
    ROCKS_PROPERTY() Array<PlumeGraphPin> outputs;
};

} // namespace rocks
