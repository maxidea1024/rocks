#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Plume/PlumeAgeDriver.h>
#include <Plume/PlumeBatchTickArgs.h>
#include <Plume/PlumePortDeferredCalls.h>
#include <Plume/PlumeSimulationHostSettings.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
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
// 오류: AddSystem은 PlumeSystemBatch::Create와 같고, settings.deferredCalls가 있으면
// InvalidArgument다. RemoveSystem은 이 호스트 것이 아니면 NotFound. Tick은 dt가 음수·NaN·무한이면
// InvalidArgument이고 아무것도 바꾸지 않는다. 완료 처리기(PlumeCompletionHandler) 안에서 부른
// Tick·RemoveSystem은 WrongContext이고 아무것도 바꾸지 않는다(호스트 Tick 중이거나 묶음이 알림을
// 돌리는 중 — RemoveSystem은 그 묶음). 처리기 안의 AddSystem은 되고 새 묶음은 다음 Tick부터 돈다.
// solo·전진(08.20-Pu5fTimeAndDeterminism.ko.md 8.20.3절): SetSolo로 인스턴스를 제 solo 묶음으로
// 옮기면 호스트 Tick은 그 인스턴스를 돌리지 않고 ManualTick·MultiTick·전진·나이 갱신이 돌린다.
// 이 API들은 호스트 Tick 안이나 어느 묶음(solo 포함)이 알림 중일 때 WrongContext다.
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

    // 묶음과 그 인스턴스를 모두 지운다(그 묶음의 solo 묶음과 인스턴스도). 오류: 호스트 Tick 중,
    // 그 묶음이나 solo 묶음이 알림·전진 중이면 WrongContext(아무것도 바꾸지 않는다), solo 묶음이나
    // 이 호스트 것이 아니면 NotFound.
    Result<void> RemoveSystem(PlumeSystemBatch* batch) noexcept;

    // 인스턴스를 제 solo 묶음으로 옮기거나(solo 참) home 묶음으로 돌린다(UE SetForceSolo). 이미 그
    // 값이면 아무것도 하지 않는다. solo는 ReInit해도 남는다. home이 꺼졌으면 돌아온 인스턴스는
    // Disabled가 된다.
    //   host.SetSolo(*instance, true);
    //   host.ManualTick(*instance, 1.0f / 32.0f);
    // 오류: 호스트 Tick·알림 중이거나 지운 인스턴스·이 호스트 인스턴스가 아님·꺼진 묶음의
    // 인스턴스를 solo로(참) 옮기려 하면 WrongContext, 묶음 만들기·옮기기 오류(이때는 아무것도
    // 바꾸지 않는다).
    Result<void> SetSolo(PlumeSystemInstance& instance, bool solo) noexcept;

    // solo 인스턴스의 묶음을 dt만큼 한 번 tick한다(UE ManualTick — 고정 틱이면 budget·substep,
    // 시스템 시간 값은 호스트 시간 그대로). Disabled 인스턴스는 성공이고 아무것도 하지 않는다.
    // 오류: dt가 음수·NaN·무한이면 InvalidArgument, solo가 아니거나 이 호스트 인스턴스가 아니거나
    // 지운 인스턴스거나 호스트 Tick·알림 중이면 WrongContext.
    Result<void> ManualTick(PlumeSystemInstance& instance, float deltaTime) noexcept;

    // solo 인스턴스의 묶음을 dtPerTick으로 ticks step 돈다(UE MultiTick — 엔진 dt = ticks ×
    // dtPerTick, 고정 틱 budget 없음). maxSimTime > 0이면 호스트 timeSource로 재어 그 시간을 넘긴
    // step 뒤 멈춘다. 끝까지 못 돌았으면 참이다. Disabled·ticks ≤ 0·dtPerTick ≤ 0이면 거짓이다.
    //   auto stopped = host.MultiTick(*instance, 8, 1.0f / 64.0f, 0.0f);
    // 오류: 값이 유한하지 않거나 ticks × dtPerTick이 넘치면 InvalidArgument, solo가 아니거나 이
    // 호스트 인스턴스가 아니거나 지운 인스턴스거나 호스트 Tick·알림 중이면 WrongContext.
    Result<bool> MultiTick(PlumeSystemInstance& instance, int32 ticks, float deltaPerTick,
                           float maxSimTime) noexcept;

    // 인스턴스를 dt로 ticks번 tick한다(UE AdvanceSimulation — solo가 아니면 잠시 solo 묶음으로 옮겨
    // 돌린 뒤 돌려 놓는다). ticks ≤ 0·일시정지·완료면 성공이고 아무것도 하지 않는다. 처리기가
    // 인스턴스를 지우면 남은 tick을 건너뛰고 인스턴스를 없앤다(돌아온 뒤 포인터를 쓰지 않는다).
    // 오류: dt가 음수·NaN·무한이면 InvalidArgument, 호스트 Tick·알림 중이거나 지운 인스턴스·이
    // 호스트 인스턴스가 아니면 WrongContext, solo 묶음 만들기·옮기기 오류(옮기기 전이면 아무것도
    // 바꾸지 않는다 — 돌아오기 실패면 인스턴스는 solo 묶음에 남는다).
    Result<void> AdvanceSimulation(PlumeSystemInstance& instance, int32 ticks,
                                   float deltaTime) noexcept;

    // dt > 1e-8일 때만 FloorToInt(time / dt)번 AdvanceSimulation한다(UE 컴포넌트
    // AdvanceSimulationByTime). 오류: AdvanceSimulation과 같다(time·dt가 유한하지 않으면
    // InvalidArgument).
    Result<void> AdvanceSimulationByTime(PlumeSystemInstance& instance, float time,
                                         float deltaTime) noexcept;

    // 시간 += dt 뒤 묶음마다 Tick(8.16.6절 1–7단계)을 더한 차례로 돈다. dt < 1e-8이면 이미터
    // tick만 건너뛴다(시스템 스크립트·나이·tick 수는 돈다). 묶음 인자의 LWC·경계 값은 호스트
    // 설정에서 온다. 오류: dt나 호스트 설정 값이 PlumeBatchTickArgsValid를 어기면
    // InvalidArgument(시간·묶음 그대로), 완료 처리기 안(Busy)이거나 열린 프레임 중이면
    // WrongContext(아무것도 바꾸지 않는다).
    Result<void> Tick(float deltaTime) noexcept;

    // 무리 tick(08.22-Pu5hWorldAndComponent.ko.md 8.22.2절): 프레임을 열고 무리마다 그 번호
    // (PlumeSystemSimSettings::tickGroup) 묶음만 돈 뒤 닫는다. World 연결이 phase 항목마다 무리
    // 하나를 돈다. 프레임 동안 묶음 집합이 같으면 묶음마다 받는 인자가 Tick과 같아 결과가 bit까지
    // 같다.
    //   (void)host.BeginFrame(1.0f / 60.0f);
    //   (void)host.TickGroup(0);
    //   (void)host.TickGroup(3);
    //   (void)host.EndFrame();
    // BeginFrame은 Tick의 앞부분이다(인자 검사, solo 묶음 거두기, 시간 += dt, 인자를 프레임 동안
    // 쥔다). 오류: dt가 음수·NaN·무한이거나 호스트 설정 값이 PlumeBatchTickArgsValid를 어기면
    // InvalidArgument, 알림 중(Busy)이거나 이미 열린 프레임이면 WrongContext(둘 다 아무것도 바꾸지
    // 않는다).
    // 열린 프레임 동안 호스트 Tick과 호스트 묶음의 직접 Tick은 WrongContext다. 무리 사이에는
    // AddSystem·RemoveSystem·AddInstance·MoveInstance·solo API를 부를 수 있다.
    Result<void> BeginFrame(float deltaTime) noexcept;

    // 번호가 group인 묶음을 더한 차례로 BeginFrame 인자로 돈다. 무리 사이에 더한 묶음은 그 무리가
    // 아직 돌지 않았으면 이번 프레임에 돈다. 무리 tick 안(완료 처리기)에서 더한 묶음은 다음
    // 프레임부터 돈다. 오류: 열린 프레임이 없음·이번 프레임에 이미 돈 무리·알림 중이면
    // WrongContext, 무리 기록을 늘리지 못하면 OutOfMemory(둘 다 아무 묶음도 돌지 않는다). 묶음
    // Tick 오류(BeginFrame이 인자를 검사했으므로 생기지 않는다)는 앞 묶음이 돈 채로 돌려준다.
    Result<void> TickGroup(uint32 group) noexcept;

    // 프레임을 닫는다. 오류: 열린 프레임이 없거나 알림 중이면 WrongContext.
    Result<void> EndFrame() noexcept;

    // 포트 프레임 끝 호출이다(Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md
    // 9.22.4절 — 서술 flag FrameEnd 근원의 PlumePortRuntime::FrameEndInstance). 소유자가 그
    // 프레임의 모든 step 뒤에 부른다(World는 PlumeWorldSubsystem::OnFrameEnd). 묶음을 더한 차례로,
    // 그다음 solo 묶음을 지금 배열 차례로 돈다. 꺼진 묶음, 지운 인스턴스, 포트 데이터가 없는
    // 인스턴스(완료· Disabled)는 건너뛴다. 실행·생성 대기·일시정지 인스턴스는 부른다. 부르지 않는
    // 호스트에서는 다음 앞 tick이 그 일을 한다(포트가 정한다).
    //   (void)host.EndFrame();
    //   (void)host.RunPortFrameEnd();
    // 오류: 호스트 Tick 중이거나 알림 중(Busy), 또는 전진 중(AdvanceSimulation·warmup·ManualTick —
    // step 사이)이면 WrongContext(아무것도 부르지 않는다).
    Result<void> RunPortFrameEnd() noexcept;

    // 열린 프레임(BeginFrame–EndFrame 사이)인가.
    bool IsFrameOpen() const noexcept;

    // 호스트 Tick 중이거나 어느 묶음(solo 포함)이 알림 중인가다(08.23-Pu5h3cPhaseSoloTime.ko.md —
    // 이때 solo API·전진·나이 갱신은 WrongContext다). World 연결이 solo 옮기기를 다음 경계로 미룰지
    // 정할 때 쓴다.
    //   if (!host.IsBusy()) { (void)host.SetSolo(*instance, true); }
    bool IsBusy() const noexcept {
        return Busy();
    }

    // 인스턴스를 같은 컴파일 결과의 다른 묶음으로 옮긴다(UE TransferInstance — 실효 tick 무리가
    // 바뀔 때, 8.22.2절). 인스턴스 상태(입자·이벤트·매개변수·시드 offset·나이·tick 수)는 그대로이고
    // 묶음 상태(묶음 tick 수 — 시스템 VM 시드, 고정 틱 누적)는 옮기지 않는다. 이미 그 묶음이면
    // 아무것도 하지 않는다. 꺼진 묶음으로 옮긴 인스턴스는 Disabled가 되고 그 알림을 돌린다.
    // 이미터마다 설정(시드·할당·경계·추정·공간)은 대상 묶음 것을 쓴다. 열린 프레임에서 이미 돈
    // 무리의 묶음을 아직 돌지 않은 무리로 옮기면 그 프레임에 두 번 돈다 — 부르는 쪽(World 연결)이
    // 늦어지는 옮기기만 프레임 중에 하고 빨라지는 옮기기는 프레임 끝에 한다(8.22.3절).
    //   (void)host.MoveInstance(*instance, *laterBatch);
    // 오류: 다른 컴파일 결과(또는 이미터 스크립트 유무·포트 실행 객체 테이블이 다름)·다른 호스트·
    // solo(인스턴스나 대상 묶음)면 InvalidArgument, 알림 중·지운 인스턴스·꺼진 묶음에서 옮기기면
    // WrongContext, 행 옮기기 오류(모두 아무것도 바꾸지 않는다).
    Result<void> MoveInstance(PlumeSystemInstance& instance, PlumeSystemBatch& target) noexcept;

    // 누적 시간이다(시작 0 — Tick마다 dt를 더한 뒤 묶음에 Engine.Time·Engine.RealTime으로 준다).
    float Time() const noexcept;
    float RealTime() const noexcept;

    // 묶음 수와 묶음 하나다(더한 차례 — RemoveSystem이 차례를 바꿀 수 있다). 전제: index <
    // SystemCount().
    // solo 묶음은 세지 않는다(PlumeSystemInstance::Batch로 얻는다).
    usize SystemCount() const noexcept;
    PlumeSystemBatch* System(usize index) const noexcept;

    // 이 호스트의 모든 묶음(phase 묶음·solo 묶음·전진용 임시 solo 묶음)이 함께 쓰는 미룬 호출
    // 보관함이다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.5절). 묶음을
    // 없애도 호출은 남고, 호스트와 함께 없어진다. World가 무리 tick 밖에서 비운다.
    PlumePortDeferredCalls& DeferredCalls() noexcept;

private:
    friend class PlumeSystemBatch;
    friend ROCKS_PLUME_API Result<void> PlumeTickAgeDriver(PlumeSimulationHost& host,
                                                           PlumeSystemInstance& instance,
                                                           PlumeAgeDriver& driver,
                                                           float deltaTime) noexcept;

    // PlumeTickAgeDriver 본체다(PlumeAgeDriver.cpp — 8.20.4절).
    Result<void> TickAgeDriver(PlumeSystemInstance& instance, PlumeAgeDriver& driver,
                               float deltaTime) noexcept;
    // 나이 갱신 방식 둘의 본체다(instance는 붙잡혀 있다 — 지워지면 돌아온다).
    Result<void> TickDesiredAge(PlumeSystemInstance& instance, PlumeAgeDriver& driver,
                                const Optional<float>& fixedTick) noexcept;
    Result<void> TickDesiredAgeNoSeek(PlumeSystemInstance& instance, PlumeAgeDriver& driver,
                                      const Optional<float>& fixedTick) noexcept;

    // 호스트 설정·지금 호스트 시간(더하지 않음)으로 묶음 인자를 만든다(deltaTime = worldDeltaTime).
    PlumeBatchTickArgs MakeTickArgs(float deltaTime, float time, float realTime) const noexcept;
    // 호스트 Tick 중이거나 어느 묶음(solo 포함)이 알림 중인가(공개 solo API가 거절한다).
    bool Busy() const noexcept;
    // instance가 이 호스트 묶음(또는 그 solo 묶음)에 있는가(다른 호스트·호스트 없는 묶음은
    // WrongContext — solo 묶음이 home보다 오래 살지 않게).
    bool Owns(const PlumeSystemInstance& instance) const noexcept;
    // 최상위(Busy 아님·전진 중 아님)일 때 인스턴스가 없어진 solo 묶음을 없앤다.
    void ReapSolos() noexcept;
    // home의 solo 묶음을 만들어 soloBatches_에 넣는다. 오류: 만들기 오류(아무것도 더하지 않는다).
    Result<PlumeSystemBatch*> MakeSolo(PlumeSystemBatch& home) noexcept;
    // 비었고 알림·전진 중이 아닌 solo 묶음을 없앤다(아니면 ReapSolos가 나중에 없앤다).
    void DiscardSolo(PlumeSystemBatch* solo) noexcept;
    // 검사 없는 전진 본체다(공개 AdvanceSimulation과 warmup). prepared는 미리 만든 solo 묶음이고
    // 이 함수가 맡는다. warmup이면 끝에 나이·tick 수를 0으로 둔다. 처리기가 인스턴스를 지우면
    // 남은 step을 건너뛰고 없앤다(붙잡기가 남았으면 그 주인이 없앤다).
    Result<void> AdvanceInternal(PlumeSystemInstance& instance, int32 ticks, float deltaTime,
                                 PlumeSystemBatch* prepared, bool warmup) noexcept;

    PlumeSimulationHostSettings settings_;
    RandomStream random_;
    // 미룬 호출 보관함(묶음보다 늦게 없어지도록 batches_ 앞에 둔다).
    PlumePortDeferredCalls deferredCalls_;
    Array<UniquePtr<PlumeSystemBatch>> batches_;
    // solo 묶음이다(home 묶음보다 먼저 없어지도록 batches_ 뒤에 둔다 — 멤버는 거꾸로 없어진다).
    Array<UniquePtr<PlumeSystemBatch>> soloBatches_;
    float time_ = 0.0f;
    float realTime_ = 0.0f;
    bool ticking_ = false;
    // 열린 프레임(BeginFrame–EndFrame), 그 인자와 이번 프레임에 돈 무리다.
    bool frameOpen_ = false;
    PlumeBatchTickArgs frameArgs_;
    Array<uint32> frameGroups_;
    int32 advanceDepth_ = 0; // ManualTick·MultiTick·전진 깊이(0일 때만 solo 묶음을 거둔다)
    const PlumeSystemBatch* tickingBatch_ = nullptr; // Tick이 지금 도는 묶음
};

} // namespace rocks
