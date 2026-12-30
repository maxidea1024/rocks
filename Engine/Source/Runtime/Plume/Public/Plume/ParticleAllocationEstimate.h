#pragma once

#include <Base/Types.h>
#include <Platform/Sync.h>

namespace rocks {

// AutomaticEstimate 모드의 할당 추정이다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.8.3절, UE
// FVersionedNiagaraEmitterData::AddRuntimeAllocation·GetMaxParticleCountEstimate). 이미터 자산
// 데이터에 하나 두고, 그 이미터의 인스턴스들이 자기 최대 할당을 보고한다.
//
// 사용 예:
//   estimate.Report(instanceKey, allocationThisFrame);   // 최대치가 커졌을 때
//   auto plan = ComputeParticleAllocation(ParticleAllocationMode::AutomaticEstimate, 0,
//                                         estimate.Estimate(), required);
//   estimate.Forget(instanceKey);                        // 인스턴스가 없어질 때
//
// 규칙: reporter마다 최대치 하나를 기록한다. 기록이 MaxReports를 넘으면 가장 오래 갱신되지 않은
// 기록을 지운다(UE는 무작위로 지운다 — 결정성을 위해 바꿈). 추정은 기록을 내림차순으로 놓고
// (n − 1) / 2번째 값(중앙값, 튀는 큰 값을 피한다 — UE와 같다)이고 기록이 없으면 0이다.
// 스레드: 모든 함수가 어느 스레드에서든 된다(내부 mutex).
class ROCKS_PLUME_API ParticleAllocationEstimate {
public:
    static constexpr int32 MaxReports = 10;

    ParticleAllocationEstimate() noexcept = default;

    ParticleAllocationEstimate(const ParticleAllocationEstimate&) = delete;
    ParticleAllocationEstimate& operator=(const ParticleAllocationEstimate&) = delete;

    // reporter의 최대치를 count로 올린다(작으면 무시). 기록 수를 돌려준다.
    int32 Report(uint64 reporter, int32 count) noexcept;

    // reporter의 기록을 지운다.
    void Forget(uint64 reporter) noexcept;

    // 기록을 모두 지운다(이미터를 다시 컴파일했을 때).
    void Clear() noexcept;

    int32 Estimate() const noexcept;

    int32 ReportCount() const noexcept;

private:
    struct Record {
        uint64 reporter = 0;
        int32 count = 0;
        uint64 updated = 0; // 갱신 순번
    };

    mutable platform::Mutex mutex_;
    Record records_[MaxReports];
    int32 recordCount_ = 0;
    uint64 sequence_ = 0;
};

} // namespace rocks
