#pragma once

#include <Base/TypeTraits.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

namespace detail {

// RegisterPlumeEngineModulePort의 비 template 몸이다(template이 class 검사를 마친 뒤 부른다).
// desc.objectType이 classType과 다르면 InvalidArgument다.
ROCKS_PLUME_API Result<PlumeTypeId>
RegisterPlumeEngineModulePortClass(const PlumePortClassDesc& desc, TypeId classType,
                                   StringView name) noexcept;

} // namespace detail

// 엔진 모듈(EnginePlume)의 포트 class를 엔진 포트로 등록한다(Docs/Design/Plume/09-DataPorts/
// 09.17-Pu8gEngineObjectPorts.ko.md 9.17.2절 — PUD327). 내부 엔진 등록(09.11-Pu8eCurvePorts.ko.md
// 9.11.7절)과 같은 길이다: 서술 검사, 같은 objectType·같은 서술이면 기존 타입을 돌려줌(멱등),
// 게시는 port mutex 안, 이름 예약은 건너뛴다(모듈 사이 타입 이름은 MetaCompiler RMC2203이 유일하게
// 한다). class 검사(PlumeDataPort 파생·C++ 추상 아님)는 template이 컴파일 시간에 한다.
// desc.objectType은 TypeIdOf<Port>()여야 한다. 등록은 풀지 않는다(프로세스 끝까지 — desc의 함수
// 테이블과 글은 정적 저장소여야 한다). Port의 생성 헤더를 먼저 포함한다.
//
// 사용 예:
//   constexpr PlumePortClassDesc CameraDesc{.objectType = TypeIdOf<CameraPort>(), ...};
//   auto type = RegisterPlumeEngineModulePort<CameraPort>(CameraDesc, "CameraPort");
//
// 오류: objectType이 Port가 아님·서술 검사 오류 InvalidArgument, 다른 서술로 같은 class나 같은 이름
// AlreadyExists, 포트 class 상한 CapacityExceeded, 할당 OutOfMemory.
// 스레드: 어느 스레드에서도 된다.
template <class Port>
Result<PlumeTypeId> RegisterPlumeEngineModulePort(const PlumePortClassDesc& desc,
                                                  StringView name) noexcept {
    static_assert(IsBaseOfV<PlumeDataPort, Port>, "an engine port derives from PlumeDataPort");
    static_assert(!IsAbstractV<Port>, "an engine port class is concrete");
    return detail::RegisterPlumeEngineModulePortClass(desc, TypeIdOf<Port>(), name);
}

} // namespace rocks
