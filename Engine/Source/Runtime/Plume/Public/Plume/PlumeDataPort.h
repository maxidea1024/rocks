#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// 데이터 포트 기반 클래스다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.1절,
// UE UNiagaraDataInterface). 스크립트가 외부 데이터(커브·메시·배열·충돌…)에 닿는 객체이고, 설정
// 필드는 하위 클래스의 ROCKS_PROPERTY다. 내놓는 함수 목록·대상은 객체가 아니라 클래스 서술
// (PlumePortClassDesc — PlumePortRegistry에 등록)이 가진다.
//
// 수명: 포트 객체는 늘 다른 객체(그래프 주인·시스템·컴포넌트)의 하위 객체다(혼자 있는 포트 에셋은
// 없다 — UE EditInlineNew). 실행 가상 함수(인스턴스 데이터·tick·함수 결합)는 PU8d가 더한다.
ROCKS_CLASS(Abstract)
class ROCKS_PLUME_API PlumeDataPort : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeDataPort(Allocator& allocator) noexcept;

    virtual ~PlumeDataPort() noexcept = default;

    // other와 설정이 같은가(UE Equals — 쿠킹의 같은 포트 합치기·컴포넌트 override 비교). Rocks
    // 객체는 동적 타입을 갖지 않으므로 부르는 쪽이 둘의 class가 같음을 먼저 확인한다(Registry).
    // 하위 클래스는 자기 필드를 비교한다(기반 필드가 있는 중간 클래스면 그 Equals도 부른다).
    virtual bool Equals(const PlumeDataPort& other) const noexcept = 0;
};

} // namespace rocks
