#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDefaultMode.h>

namespace rocks {

// 스크립트 버전 그래프의 변수 메타데이터 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.16-AddVelocity.ko.md PU4f2c1, UE UNiagaraScriptVariable의 DefaultMode·DefaultBinding).
// 열쇠는 (name, type)이다 — 맵 읽기(MapGet 출력 핀)의 별칭 전 이름과 핀 타입이 같으면 이 항목의
// 모드를 쓴다. 항목이 없는 변수는 Value다. 설명·분류·정렬·조건 같은 나머지 메타데이터는 PU17에
// 더한다.
//
// 사용 예:
//   PlumeScriptVariable variable;
//   variable.name = names.TryIntern("Module.Velocity Origin").Value();
//   variable.type = names.TryIntern("position").Value();
//   variable.defaultMode = PlumeDefaultMode::Binding;
//   variable.defaultBinding = names.TryIntern("Engine.Emitter.SimulationPosition").Value();
//
// - type: 타입 등록표 이름(PlumeStoredParameter::type과 같은 규칙 — 내장은 float·vec3·position…).
// - defaultBinding: 모드가 Binding일 때만 쓴다. 다른 모드에서는 남아 있어도 무시한다(UE와 같다).
ROCKS_STRUCT()
struct PlumeScriptVariable {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() Name type;
    ROCKS_PROPERTY() PlumeDefaultMode defaultMode = PlumeDefaultMode::Value;
    ROCKS_PROPERTY() Name defaultBinding;
};

} // namespace rocks
