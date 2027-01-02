#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumePortSpawnEntry.h>
#include <Plume/PlumePortTickGroups.h>
#include <PlumeVm/PlumeVmExternal.h>

namespace rocks {

// 포트 객체 하나의 실행 상태다(UE DI 객체의 실행 쪽 — Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.2절, PUD267). 포트 객체(PlumeDataPort::MakeRuntime)에서 한 번
// 만든 바뀌지 않는 설정 사본이고, 같은 실행 설정을 쓰는 모든 인스턴스가 나눠 쓴다. 인스턴스마다
// 바뀌는 값은 인스턴스 데이터(크기는 포트 서술 instanceDataSize — 묶음이 잡아 준다)에 둔다.
//
// 사용 예(값 칸 scale 하나, 인스턴스 데이터 없는 포트):
//   class ScaleRuntime final : public PlumePortRuntime {
//   public:
//       Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
//                                         void* data) const noexcept override {
//           (void)data;
//           if (info.function != "Scale") {
//               return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
//           }
//           return Result<PlumeVmBoundExternal>::Success(
//               PlumeVmBoundExternal{&ScaleRows, const_cast<ScaleRuntime*>(this)});
//       }
//   };
//
// 스레드: InitInstance·DestroyInstance·Tick·Bind·TickGroups는 묶음 소유 스레드에서 부른다. Bind가
// 돌려준 VM 함수는 VM worker가 동시에 부른다(인스턴스 데이터 쓰기는 함수 flag RequiresSerial일
// 때만 — 9.10.5절). 수명: 묶음·인스턴스보다 오래 살아야 한다(실행 설정·효과 컴포넌트가 쥔다).
class ROCKS_PLUME_API PlumePortRuntime {
public:
    virtual ~PlumePortRuntime() noexcept = default;

    // data(16 byte 정렬, 서술 instanceDataSize byte, 0으로 채워 옴 — 크기 0이면 null)를 초기화한다.
    // 실패하면 묶음이 인스턴스를 끝낸다(UE InitPerInstanceData가 거짓 → Complete, PUD269). 실패
    // 전에 잡은 자원은 스스로 놓는다(실패한 data에는 DestroyInstance를 부르지 않는다). 기본은
    // 성공이다.
    virtual Result<void> InitInstance(void* data,
                                      const PlumePortInstanceContext& context) const noexcept;

    // InitInstance가 성공한 data를 해제한다(완료·꺼짐·제거·재설정 앞 — 9.10.4절). 기본은 아무것도
    // 하지 않는다.
    virtual void DestroyInstance(void* data,
                                 const PlumePortInstanceContext& context) const noexcept;

    // 시뮬레이션 앞·뒤 tick이다(서술 flag PreTick·PostTick일 때만 부른다 — 9.10.6절). 참이면
    // 재초기화 요청이다(UE PerInstanceTick의 참: 묶음이 이 근원만 Destroy → 0으로 채움 → Init 하고
    // 인스턴스의 결합을 다시 만든다). 기본은 거짓이다.
    virtual bool TickInstance(void* data, const PlumePortInstanceContext& context,
                              float deltaSeconds) const noexcept;
    virtual bool TickInstancePostSimulate(void* data, const PlumePortInstanceContext& context,
                                          float deltaSeconds) const noexcept;

    // 프레임 끝 호출이다(서술 flag FrameEnd일 때만 — 소유자가 부르는 PlumeSimulationHost::
    // RunPortFrameEnd,
    // Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.4절). 그 프레임의
    // 모든 step 뒤에 자기 data를 마무리한다(예: 쌓은 비동기 질의를 돌린다). 실행·생성 대기·일시정지
    // 인스턴스가 받는다. 재초기화 요청은 없다. 기본은 아무것도 하지 않는다.
    virtual void FrameEndInstance(void* data,
                                  const PlumePortInstanceContext& context) const noexcept;

    // 이미터 emitter(slot 번호)에 낼 생성 항목을 out 뒤에 더한다(서술 flag SpawnRequests일 때만 —
    // Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.7절, UE DI
    // PostStageTick). 묶음이 시스템 스크립트 결과 옮기기 뒤, 이미터 tick 앞에 step마다 부른다.
    // 항목의 source는 context.source다. 오류(OutOfMemory)면 묶음이 그 이미터의 이번 step 포트 생성을
    // 버린다. 기본은 아무것도 내지 않는다.
    virtual Result<void> AppendSpawns(void* data, const PlumePortInstanceContext& context,
                                      int32 emitter,
                                      Array<PlumePortSpawnEntry>& out) const noexcept;

    // 이미터 emitter가 이 포트가 낸 항목 entry로 생성 실행을 돈다(실행 앞 — count는 실제로 만들 수).
    // 실행 뒤에는 entry null로 한 번 더 부른다(flag SpawnRequests일 때만). 기본은 아무것도 하지
    // 않는다.
    virtual void BeginSpawnRun(void* data, int32 emitter,
                               const PlumePortSpawnEntry* entry) const noexcept;

    // 함수 하나의 VM 결합이다(UE GetVMExternalFunction). data는 이 인스턴스의 데이터(크기 0이면
    // null)이고, 인스턴스 데이터 없는 Object 근원 시스템 스크립트 함수는 묶음이 한 번 null로
    // 부른다(공유 결합). 돌려준 userData는 함수가 context.UserData()로 받는다.
    // 오류: 모르는 함수·판·specifier·성분 수면 NotFound(묶음이 인스턴스를 끝내거나 Create가
    // 실패한다 — Error 로그).
    virtual Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                              void* data) const noexcept = 0;

    // tick 그룹 요구다(서술 flag TickGroups일 때만 부른다 — UE CalculateTickGroup, 9.10.8절).
    // 기본은 제한 없음이다.
    virtual PlumePortTickGroups TickGroups(const void* data) const noexcept;

    // GPU kernel 포트 구역 값이다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md
    // 8.28.5절 — PU9c가 근원마다 한 번 부른다). words(포트 GPU 서술 words칸)를 채우고 큰 값(커브
    // LUT 등)을 data 끝에 더한다. data에 이미 든 값은 다른 포트 것이라 자기 시작 번호를 word에
    // 적는다. instanceData는 이 인스턴스의 데이터(크기 0이면 null)다.
    // 오류: Unsupported(GPU 서술 없는 포트 — 기본), InvalidArgument(words 길이가 서술과 다름·
    // 포트 설정이 GPU를 받지 않음·데이터 번호가 uint32 밖 — Error 로그), OutOfMemory.
    virtual Result<void> WriteGpuWords(const void* instanceData, Span<uint32> words,
                                       Array<uint32>& data) const noexcept;
};

} // namespace rocks
