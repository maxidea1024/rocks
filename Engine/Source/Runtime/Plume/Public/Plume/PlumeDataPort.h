#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Plume/PlumePortCopyTarget.h>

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

    // 이 객체의 설정 칸을 destination에 복사한다(UE CopyToInternal — 공용 함수 PlumeCopyPort가
    // 부른다, Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.5절). destination은 같은
    // class이고 쓰기로 빌려 있다. 값 칸은 대입하고, 객체 참조 칸은 target.registry.SetReference로
    // 쓴다. 원본 부분 트리(그래프 주인의 기본값 holder 아래)를 가리키는 참조를 남기지 않는다(사본
    // 패키지가 쿠킹에서 빠진 객체를 import하게 된다). 칸을 빠뜨리면 PlumeCopyPort의 Equals 확인이
    // Unsupported로 잡는다.
    // 사용 예(값 칸 scale 하나인 하위 클래스):
    //   Result<void> CopyToInternal(const PlumePortCopyTarget& target,
    //                               PlumeDataPort& destination) const noexcept override {
    //       (void)target;
    //       static_cast<MyPort&>(destination).scale = scale;
    //       return Result<void>::Success();
    //   }
    // 오류: SetReference 오류, 할당 실패.
    virtual Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                        PlumeDataPort& destination) const noexcept = 0;
};

} // namespace rocks
