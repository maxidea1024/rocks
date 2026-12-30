#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumePortAttributeReads.h>
#include <Plume/PlumePortCopyTarget.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortRuntimeSource.h>

namespace rocks {

// 데이터 포트 기반 클래스다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.1절,
// UE UNiagaraDataInterface). 스크립트가 외부 데이터(커브·메시·배열·충돌…)에 닿는 객체이고, 설정
// 필드는 하위 클래스의 ROCKS_PROPERTY다. 내놓는 함수 목록·대상은 객체가 아니라 클래스 서술
// (PlumePortClassDesc — PlumePortRegistry에 등록)이 가진다.
//
// 수명: 포트 객체는 늘 다른 객체(그래프 주인·시스템·컴포넌트)의 하위 객체다(혼자 있는 포트 에셋은
// 없다 — UE EditInlineNew). 실행은 객체가 아니라 객체에서 만든 실행 객체(MakeRuntime)가 한다.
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

    // 이 객체의 실행 객체를 만든다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
    // 9.10.2절, PUD267). 설정 칸을 실행 객체에 복사한다(그 뒤 객체가 바뀌어도 실행 객체는
    // 그대로다). 부르는 쪽이 이 객체를 빌린 채 소유 스레드에서 부른다. 실행 객체는 이 모듈
    // allocator로 만든다. 사용 예(값 칸 scale 하나인 하위 클래스):
    //   Result<UniquePtr<PlumePortRuntime>> MakeRuntime(
    //       const PlumePortRuntimeSource& source) const noexcept override {
    //       (void)source;
    //       auto made = UniquePtr<MyRuntime>::TryMake(ModuleAllocator(), scale);
    //       if (!made) { return Result<UniquePtr<PlumePortRuntime>>::Failure(made.Error()); }
    //       return Result<UniquePtr<PlumePortRuntime>>::Success(Move(made.Value()));
    //   }
    // 오류: 할당 실패, 참조 칸을 읽지 못함(source 문맥 없음 InvalidArgument·Registry 오류).
    // 수명: 실행 객체는 객체와 무관하게 산다(묶음·인스턴스보다 오래 쥔다).
    virtual Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept = 0;

    // 이 포트가 읽는 다른 이미터의 slot 이름을 out 뒤에 더한다(Docs/Design/Plume/09-DataPorts/
    // 09.10-Pu8dPortRuntime.ko.md 9.10.8절, UE GetEmitterDependencies). 쿠킹이 입자 생성·갱신의
    // 포트에서 모아 이미터 실행 차례에 넣는다(그 이미터 뒤에 돈다). out에는 이미 다른 이름이 있을
    // 수 있다(지우지 않는다). 기본은 의존 없음이다. 부르는 쪽이 이 객체를 빌린 채 소유 스레드에서
    // 부른다.
    // 사용 예(이름 칸 emitter를 읽는 하위 클래스):
    //   Result<void> EmitterDependencies(Array<String>& out) const noexcept override {
    //       String name(out.GetAllocator());
    //       if (auto assigned = name.TryAssign(emitter.View()); !assigned) { return assigned; }
    //       return out.TryPushBack(Move(name));
    //   }
    // 오류: 할당 실패.
    virtual Result<void> EmitterDependencies(Array<String>& out) const noexcept;

    // 이 포트가 입자 속성을 읽는 이미터를 out에 더한다(Docs/Design/Plume/09-DataPorts/
    // 09.16-Pu8f5ParticleRead.ko.md 9.16.6절, UE HasInternalAttributeReads). 쿠킹이 모든 스크립트의
    // 포트 원소에서 모아 그 이미터의 속성 다듬기를 막는다(owner는 포트를 쓰는 이미터, emitters는
    // slot 이름). out에는 이미 값이 있을 수 있다(지우지 않는다). 기본은 읽지 않음이다. 부르는 쪽이
    // 이 객체를 빌린 채 소유 스레드에서 부른다.
    // 사용 예(Other 이름 칸 emitter를 읽는 하위 클래스):
    //   Result<void> ReadsEmitterAttributes(PlumePortAttributeReads& out) const noexcept override {
    //       String name(out.emitters.GetAllocator());
    //       if (auto assigned = name.TryAssign(emitter.View()); !assigned) { return assigned; }
    //       return out.emitters.TryPushBack(Move(name));
    //   }
    // 오류: 할당 실패.
    virtual Result<void> ReadsEmitterAttributes(PlumePortAttributeReads& out) const noexcept;

    // 실행에 필요한 다른 에셋 객체를 out 뒤에 더한다(Docs/Design/Plume/09-DataPorts/
    // 09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절 — UE DI의 하드 참조 칸, 예: StaticMesh DI
    // DefaultMesh). 시스템 쿠킹이 근원 포트·User 포트 객체에서 모아 시스템의 Hard 의존
    // portLoadDependencies로 적으므로 시스템 lease가 있는 동안 그 에셋이 상주한다. 설정이 쓰지 않는
    // 칸(모드가 고르지 않은 메시)과 EditorOnly 칸은 내지 않는다. out에는 이미 값이 있을 수 있다
    // (지우지 않는다). 기본은 의존 없음이다. 부르는 쪽이 이 객체를 빌린 채 소유 스레드에서 부른다.
    // 사용 예(SoftObjectRef 칸 mesh를 쓰는 하위 클래스 — 선언의 const noexcept override 생략):
    //   Result<void> CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) {
    //       if (mesh.IsNull()) { return Result<void>::Success(); }
    //       SoftObjectRef<Object> value(out.GetAllocator());
    //       if (auto assigned = value.TryAssign(mesh.asset, mesh.objectPath.View()); !assigned) {
    //           return assigned;
    //       }
    //       return out.TryPushBack(Move(value));
    //   }
    // 오류: 할당 실패.
    virtual Result<void> CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept;
};

} // namespace rocks
