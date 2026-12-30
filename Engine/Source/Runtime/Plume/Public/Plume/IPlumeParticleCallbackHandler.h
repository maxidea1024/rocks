#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeBasicParticleData.h>

namespace rocks {

class PlumeSystem;

// Export 포트가 모은 입자 값을 받는 계약이다(UE INiagaraParticleCallbackHandler — Docs/Design/
// Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.3절). 효과의 User 객체 매개변수
// (ExportPort::callbackHandlerParameter)에 이 interface를 구현한 객체를 넣으면, 시뮬레이션이 tick한
// 뒤 World가 Plume 무리 tick 밖에서 부른다.
//
// C++ 클래스와 Sparks 클래스가 구현한다(ScriptType — UE BlueprintNativeEvent 대응). World가
// 리플렉션 함수 호출 한 경로로 부르므로 C++ override와 Sparks 구현이 같은 길을 탄다.
//
// 사용 예(C++):
//   class SparkCounter : public Actor, public IPlumeParticleCallbackHandler {
//       void ReceiveParticleData(const Array<PlumeBasicParticleData>& data,
//                                const SoftObjectRef<PlumeSystem>& system,
//                                const Vec3d& simulationPositionOffset) noexcept override {
//           count_ += data.Size();
//       }
//   };
// Sparks:
//   class SparkCounter : Actor, IPlumeParticleCallbackHandler {
//       fn ReceiveParticleData(data: Array<PlumeBasicParticleData>,
//                              system: SoftObjectRef<PlumeSystem>, offset: Vec3d) { ... }
//   }
//
// 스레드: World 게임 스레드에서 부른다(Plume 무리 tick 밖 — 효과 API를 불러도 된다). 다만 효과
// 컴포넌트의 활성(warmup 전달)·전진 API 끝에서 불릴 때는 그 컴포넌트가 아직 호출 중이다. 그
// 컴포넌트를 다시 빌리면 Busy, 활성 중이면 인스턴스가 아직 없어 NotFound를 받을 수 있다.
// 수명: data는 호출 동안만 유효하다.
ROCKS_INTERFACE(ScriptType)
class ROCKS_PLUME_API IPlumeParticleCallbackHandler {
    ROCKS_GENERATED_BODY()

public:
    // 한 tick에 모은 값이다(빈 묶음으로는 부르지 않는다). system은 효과의 시스템 자산 참조다(null이
    // 아니다. 경로는 비어 대표 객체를 가리킨다. 대상을 살려 두지 않으므로 객체가 필요하면 받는 쪽이
    // 에셋 관리자로 찾는다). simulationPositionOffset은 인스턴스 LWC tile × tile 크기(cm)다 —
    // position에 더하면 World 위치다. 기본 본문은 아무것도 하지 않는다.
    ROCKS_FUNCTION(ScriptCallable)
    virtual void ReceiveParticleData(const Array<PlumeBasicParticleData>& data,
                                     const SoftObjectRef<PlumeSystem>& system,
                                     const Vec3d& simulationPositionOffset) noexcept {
        (void)data;
        (void)system;
        (void)simulationPositionOffset;
    }

protected:
    ~IPlumeParticleCallbackHandler() = default;
};

} // namespace rocks
