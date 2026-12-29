#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Platform/Atomics.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

struct CollisionQueryPortInstanceData;

// CollisionQueryPort 실행 객체다(Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md
// 9.22.5·9.22.6절). 인스턴스 데이터(CollisionQueryPortInstanceData)에 비동기 질의·결과를 둔다.
// - 앞 tick·프레임 끝: 지난 step이 쌓은 질의가 남았으면 돌린다(먼저 오는 쪽).
// - VM: 동기 함수는 행마다 World 질의를 하고, 비동기 함수는 쌓고 지난 결과를 읽는다(둘 다
//   RequiresSerial — 한 스레드).
// - 뒤 tick: 남은 질의가 있으면 먼저 돌리고, 이번 step이 쌓은 질의를 다음 돌리기 몫으로 넘긴다.
// allocator는 인스턴스 데이터의 배열을 잡는 데 쓰고 이 객체보다 오래 산다(MakeRuntime은 모듈
// allocator — 시험이 실패 allocator를 넣는다). 경고는 이 객체마다 종류마다 한 번이다(9.22.6절 알림
// 규칙 — 인스턴스들이 같이 쓴다).
//
// 스레드: 만든 스레드(World 게임 스레드)를 기억한다. 동기 함수는 그 스레드에서만 World를 질의하고,
// 다른 스레드에서 불리면 VM 오류 WrongContext다(PUD398). 다른 호출은 묶음 소유 스레드에서 온다.
class ROCKS_ENGINEPLUME_API CollisionQueryPortRuntime final : public PlumePortRuntime {
public:
    explicit CollisionQueryPortRuntime(Allocator& allocator) noexcept;

    // 빈 데이터를 만든다(늘 성공 — UE InitPerInstanceData도 참).
    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;
    // 쌓은 질의·결과를 놓는다.
    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override;
    // 남은 질의를 돌린다(UE PerInstanceTick의 CollectResults 자리 — 늘 거짓).
    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override;
    // 이번 step의 질의를 넘긴다(UE PerInstanceTickPostSimulate의 DispatchQueries 자리 — 늘 거짓).
    bool TickInstancePostSimulate(void* data, const PlumePortInstanceContext& context,
                                  float deltaSeconds) const noexcept override;
    // 남은 질의를 돌린다(UE FinishAsyncTrace 자리).
    void FrameEndInstance(void* data,
                          const PlumePortInstanceContext& context) const noexcept override;
    // 두 함수(판 6, 성분 수 — 9.22.2절)를 결합한다. 오류: 모르는 함수·판·성분 수, specifier가 있음,
    // 데이터 없음 NotFound.
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

    // 이 객체를 만든 스레드에서 부르는가다(동기 질의 검사).
    bool OnOwnerThread() const noexcept;
    // 경고 종류 bit를 처음 켜면 참이다(종류마다 한 번 — 9.22.6절 알림 규칙).
    bool TakeFirstWarning(uint32 kind) const noexcept;

private:
    Allocator* allocator_;
    uint64 ownerThread_;
    mutable platform::Atomic<uint32> warned_{0};
};

} // namespace rocks
