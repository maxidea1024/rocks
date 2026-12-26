#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumePortText.h>

namespace rocks {

// 포트 함수 입력·출력 하나다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md
// 9.7.2절, UE FNiagaraVariable 입력·FNiagaraVariableBase 출력).
// - name: 입력끼리·출력끼리 고유하고 비지 않는다(대소문자 무시 비교로 겹침 검사).
// - type: Plume 타입 이름("float"·"vec3"·등록한 enum·struct 이름) — 데이터셋 타입만.
// - defaultFloats·defaultInts: 입력 기본값 성분이다(UE AddInputWithDefault). 타입 layout 성분
//   차례(float 성분, half 성분은 float 값으로, 그다음 int32 성분)이고, 비면 모든 성분 0이다.
//   출력에는 쓰지 않는다.
// 수명: 서술과 같다(정적 저장소).
struct PlumePortArgument {
    StringView name;
    StringView type;
    PlumePortText description;
    Span<const float> defaultFloats;
    Span<const int32> defaultInts;
};

} // namespace rocks
