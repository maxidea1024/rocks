#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Plume/PlumePortSpecifierValue.h>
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
        : inputs(allocator), outputs(allocator), specifiers(allocator) {
    }

    // 호출 이름이다(UE FunctionDisplayName). 그래프 안에서 고유하고 편집기가 정한다. 컴파일러는 이
    // 이름으로 피호출 그래프의 Module. 이름을 바꾸고(모듈 별칭), 스택의 override 쓰기는
    // "<name>.<입력>"이다(6.12.7절). 비면 컴파일 오류(InvalidNodeProperties)다.
    ROCKS_PROPERTY() Name name;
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
    // 포트 함수 호출이면 노드를 만들거나 갱신한 서술 판이다(PlumePortFunction::version — UE
    // FunctionVersion, Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.4절).
    // 낮으면 PlumeUpgradePortCalls가 올린다. 스크립트 호출은 쓰지 않는다(0).
    ROCKS_PROPERTY() uint32 functionVersion = 0;
    // 포트 함수 specifier 값이다(key 차례, key 고유 — UE FunctionSpecifiers). 없는 key는 서술의
    // 기본값이다. 스크립트 호출은 비운다.
    ROCKS_PROPERTY() Array<PlumePortSpecifierValue> specifiers;
};

} // namespace rocks
