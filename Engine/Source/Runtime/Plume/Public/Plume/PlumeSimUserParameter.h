#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 시스템이 노출하는 User 매개변수 하나의 선언과 기본값이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.2절). 인스턴스를 더할 때 인스턴스 User 저장소를 이 선언으로
// 만들고 value를 넣는다(UE 컴포넌트 override 저장소가 시스템 노출 매개변수로 채워지는 것과 같다).
// - name: `User.` 접두를 포함한 이름(컴파일 결과 userNames와 같은 표기).
// - value: 타입 값 크기의 byte(PlumeParameterStore::SetValueAt과 같은 표현). 비어 있으면 타입
//   0이다. position만 다르다: value는 원값 Vec3d byte이고 저장소 SetPosition으로 넣는다(저장소가
//   LWC tile 원점 0 기준 float 값을 만든다 — 8.16.2절).
//
// 사용 예:
//   const float rate = 30.0f;
//   const PlumeSimUserParameter users[] = {
//       {"User.Rate", PlumeTypes::Float, Span<const uint8>(reinterpret_cast<const uint8*>(&rate),
//                                                          sizeof(rate))}};
//
// 수명: name·value는 이 선언을 쓰는 설정(PlumeSystemSimSettings)으로 묶음을 만드는 동안만 유효하면
// 된다(묶음이 인스턴스를 더할 때 쓰는 값은 묶음이 복사해 둔다).
struct PlumeSimUserParameter {
    StringView name;
    PlumeTypeId type;
    Span<const uint8> value;
};

} // namespace rocks
