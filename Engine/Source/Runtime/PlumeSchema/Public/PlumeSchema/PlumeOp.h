#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeNumericOutputTypeSelection.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeSchema/PlumeOpCategory.h>
#include <PlumeSchema/PlumeOpPin.h>
#include <PlumeSchema/PlumeOpPositionRule.h>

namespace rocks {

// 내장 연산 하나의 서술이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.4절, UE
// FNiagaraOpInfo). 연산 표(PlumeOps)의 원소이고 모든 문자열·핀 Span은 정적 data다. IR 생성 함수는
// 컴파일러(PU4)가 이름으로 찾아 붙인다.
struct PlumeOp {
    // UE "Category::Name" 이름 그대로다(예: "Numeric::Mul"). 노드 속성 op 값이다.
    StringView name;
    PlumeOpCategory category = PlumeOpCategory::Numeric;
    // UE FriendlyName이다.
    StringView displayName;
    // 노드 제목에 쓰는 짧은 글자다(예: "+", "×"). 없으면 빈 값이다.
    StringView compactName;
    StringView description;
    StringView keywords;
    StringView alternateSearchName;
    Span<const PlumeOpPin> inputs;
    Span<const PlumeOpPin> outputs;
    PlumeNumericOutputTypeSelection numericOutputMode = PlumeNumericOutputTypeSelection::Largest;
    // 입력을 더할 수 있는지다(UE bSupportsAddedInputs).
    bool supportsAddedInputs = false;
    // 더한 입력의 기본 타입이다.
    PlumeTypeId addedInputType;
    bool supportsStaticResolution = false;
    bool numericsCanBeIntegers = true;
    bool numericsCanBeFloats = true;
    bool showPinNamesInCompactMode = false;
    // 위치 입력 검사 규칙이다(6.12.5절 — Custom 출력 타입도 정한다).
    PlumeOpPositionRule positionRule = PlumeOpPositionRule::None;
};

} // namespace rocks
