#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 시스템이 노출하는 User 매개변수 하나의 선언과 기본값이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.2절). 인스턴스를 더할 때 인스턴스 User 저장소를 이 선언으로
// 만들고 value를 넣는다(UE 컴포넌트 override 저장소가 시스템 노출 매개변수로 채워지는 것과 같다).
// - name: `User.` 접두를 포함한 이름(컴파일 결과 userNames와 같은 표기).
// - value: 타입 값 크기의 byte(PlumeParameterStore::SetValueAt과 같은 표현). 비어 있으면 타입
//   0이다. position만 다르다: value는 원값 Vec3d byte이고 저장소 SetPosition으로 넣는다(저장소가
//   LWC tile 원점 0 기준 float 값을 만든다 — 8.16.2절). Object·DataPort 타입은 비어 있어야 한다.
// - object: Object 타입(object·material·staticMesh·texture·renderTarget)의 기본 객체다(PU7d3a —
//   Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.4절). 저장소 SetObject로 넣는다.
//   비면 객체 없음이다. 그 밖 타입은 비어 있어야 하고, DataPort 값(인스턴스마다 포트 사본)은 PU15
//   전까지 받지 않는다(묶음 만들기·인스턴스 추가가 InvalidArgument).
// - space: object가 어느 Registry handle인가다(Docs/Design/Plume/09-DataPorts/
//   09.15-Pu8f4ExportPort.ko.md 9.15.4절, PUD314). 선언(기본 객체)은 Asset이어야 하고(묶음 만들기가
//   InvalidArgument), 인스턴스 처음 값(PlumeInstanceSimSettings::userValues)은 World도 된다
//   (EffectComponent::SetWorldObject — warmup 앞에 들어간다). Object 타입이 아니면 Asset이어야
//   한다.
//
// 사용 예:
//   const float rate = 30.0f;
//   const PlumeSimUserParameter users[] = {
//       {"User.Rate", PlumeTypes::Float, Span<const uint8>(reinterpret_cast<const uint8*>(&rate),
//                                                          sizeof(rate))}};
//
// 수명: name·value는 이 선언을 쓰는 설정(PlumeSystemSimSettings)으로 묶음을 만드는 동안만 유효하면
// 된다(묶음이 인스턴스를 더할 때 쓰는 값은 묶음이 복사해 둔다). object는 handle만 복사한다(약한
// 참조 — 객체 수명은 그 객체를 참조로 붙잡는 쪽, 보통 시스템 자산의 userParameterObjects가 맡고
// 지워진 객체의 handle은 세대 검사로 죽는다).
struct PlumeSimUserParameter {
    StringView name;
    PlumeTypeId type;
    Span<const uint8> value;
    ObjectHandle object{};
    PlumeObjectSpace space = PlumeObjectSpace::Asset;
};

} // namespace rocks
