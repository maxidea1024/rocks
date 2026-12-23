#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Plume/PlumeSimulationHostSettings.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemSimSettings.h>

namespace rocks {

// World 없이 시스템 묶음들을 도는 호스트다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.8절). 시간·호스트 난수를 갖고 프레임 차례를 정한다(묶음은
// 더한 차례로 돈다). 시험·도구·PU6 첫 화면이 쓰고, World 연결(컴포넌트·tick phase)은 PU5h다.
//
// 사용 예:
//   PlumeSimulationHostSettings hostSettings;
//   hostSettings.seed = 7;
//   PlumeSimulationHost host(hostSettings);
//   PlumeSystemBatch* batch = host.AddSystem(settings).Value();
//   PlumeSystemInstance* instance = batch->AddInstance({}).Value();
//   instance->Users().SetFloat("User.Rate", 30.0f);
//   host.Tick(1.0f / 60.0f);
//   const ParticleBuffer* particles = instance->Emitter(0).Particles().CurrentData();
//   batch->RemoveInstance(instance);
//
// 오류: AddSystem은 PlumeSystemBatch::Create와 같다. RemoveSystem은 이 호스트 것이 아니면
// NotFound. Tick은 dt가 음수·NaN·무한이면 InvalidArgument이고 아무것도 바꾸지 않는다. 완료
// 처리기(PlumeCompletionHandler) 안에서 부른 Tick·RemoveSystem은 WrongContext이고 아무것도 바꾸지
// 않는다(호스트 Tick 중이거나 묶음이 알림을 돌리는 중 — RemoveSystem은 그 묶음). 처리기 안의
// AddSystem은 되고 새 묶음은 다음 Tick부터 돈다.
// 수명: 호스트가 묶음을, 묶음이 인스턴스를, 인스턴스가 이미터를 소유한다. 반환 포인터는 지울
// 때까지 유효하다. 설정의 compiled·estimate는 묶음보다 오래 살아야 한다. 묶음이 호스트 난수를
// 가리키므로 호스트는 옮기거나 복사할 수 없다.
// 스레드: 호스트 하나는 한 스레드에서 돈다(VM 실행은 scheduler가 있으면 행 병렬).
class ROCKS_PLUME_API PlumeSimulationHost {
public:
    explicit PlumeSimulationHost(const PlumeSimulationHostSettings& settings = {}) noexcept;
    ~PlumeSimulationHost() noexcept;

    PlumeSimulationHost(const PlumeSimulationHost&) = delete;
    PlumeSimulationHost& operator=(const PlumeSimulationHost&) = delete;
    PlumeSimulationHost(PlumeSimulationHost&&) = delete;
    PlumeSimulationHost& operator=(PlumeSimulationHost&&) = delete;

    // 묶음을 만들어 더한다(호스트 난수 stream을 쓰는 한 인자 AddInstance가 된다).
    Result<PlumeSystemBatch*> AddSystem(const PlumeSystemSimSettings& settings) noexcept;

    // 묶음과 그 인스턴스를 모두 지운다.
    Result<void> RemoveSystem(PlumeSystemBatch* batch) noexcept;

    // 시간 += dt 뒤 묶음마다 Tick(8.16.6절 1–7단계)을 더한 차례로 돈다. dt < 1e-8이면 이미터
    // tick만 건너뛴다(시스템 스크립트·나이·tick 수는 돈다). 묶음 인자의 LWC·경계 값은 호스트
    // 설정에서 온다. 오류: dt나 호스트 설정 값이 PlumeBatchTickArgsValid를 어기면
    // InvalidArgument(시간·묶음 그대로).
    Result<void> Tick(float deltaTime) noexcept;

    // 누적 시간이다(시작 0 — Tick마다 dt를 더한 뒤 묶음에 Engine.Time·Engine.RealTime으로 준다).
    float Time() const noexcept;
    float RealTime() const noexcept;

    // 묶음 수와 묶음 하나다(더한 차례 — RemoveSystem이 차례를 바꿀 수 있다). 전제: index <
    // SystemCount().
    usize SystemCount() const noexcept;
    PlumeSystemBatch* System(usize index) const noexcept;

private:
    friend class PlumeSystemBatch;

    PlumeSimulationHostSettings settings_;
    RandomStream random_;
    Array<UniquePtr<PlumeSystemBatch>> batches_;
    float time_ = 0.0f;
    float realTime_ = 0.0f;
    bool ticking_ = false;
    const PlumeSystemBatch* tickingBatch_ = nullptr; // Tick이 지금 도는 묶음
};

} // namespace rocks
