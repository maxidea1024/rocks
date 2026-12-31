#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <Platform/Sync.h>

#include "BakeImageSize.h"
#include "OidnFilterSet.h"

namespace rocks::ignis {

// 함께 도는 denoise가 하나씩 빌려 쓰는 OidnFilterSet들이다. 묶음을 시작하기 전에 메모리 상한 안에서
// 몇 개까지 둘지 정하고, 다 빌려 갔으면 돌려받을 때까지 기다리게 한다(Docs/Design/Ignis 14.15.6절).
//
// 스레드: PrepareBatch·Release는 빌려 간 것이 없을 때 한 스레드가, Lend·Return은 여러 스레드가
// 부른다.
class OidnFilterPool {
public:
    OidnFilterPool(BakeMemoryBudget& budget, Allocator& allocator) noexcept
        : budget_(budget), allocator_(allocator), sets_(allocator), idle_(allocator) {
    }

    ~OidnFilterPool();
    OidnFilterPool(const OidnFilterPool&) = delete;
    OidnFilterPool& operator=(const OidnFilterPool&) = delete;

    struct Demand {
        // 필터에 넣는 가장 넓은 그림이다.
        BakeImageSize image;
        // 필터 묶음 수의 상한이다(1 이상).
        uint32 parallel = 1;
        // 필터 밖에서 잡을 메모리(byte)다. 앞의 것은 도는 수와 관계없고 뒤의 것은 도는 그림마다다.
        uint64 fixedBytes = 0;
        uint64 bytesPerImage = 0;
    };

    // demand의 그림을 거를 필터 묶음을 1..demand.parallel개 마련하고 그 메모리를 상한에 센다.
    //
    // 실패: OutOfMemory(하나도 둘 수 없음 — 상한에 거절이 남는다), DependencyFailed(OIDN의 오류).
    ErrorCode PrepareBatch(const Demand& demand) noexcept;

    // 필터를 모두 버리고 그 메모리를 상한에 돌려준다. 빌려 간 것이 없을 때 부른다.
    void Release() noexcept;

    // 쉬는 것 하나를 빌린다. 없으면 기다린다. PrepareBatch가 성공한 뒤에만 부른다.
    OidnFilterSet& Lend() noexcept;
    void Return(OidnFilterSet& set) noexcept;

    uint32 SetCount() const noexcept {
        return static_cast<uint32>(sets_.Size());
    }

private:
    // 첫 묶음으로 demand의 그림 하나가 쓰는 메모리를 잰다.
    ErrorCode Measure(const Demand& demand, uint64& bytes) noexcept;
    // imageBytes짜리 그림을 count개까지 함께 거를 때 상한 안에 드는 수다. needed는 그 수의 필터
    // 메모리다.
    uint32 CountWithinBudget(const Demand& demand, uint64 imageBytes,
                             uint64& needed) const noexcept;
    // 전에 거른 더 큰 그림의 메모리를 가진 묶음이 있는지다.
    bool HasLargerThan(uint64 imageBytes) const noexcept;
    ErrorCode AddSet() noexcept;
    // 앞에서부터 count개만 남긴다.
    void Shrink(usize count) noexcept;
    ErrorCode Reserve(uint64 bytes) noexcept;

    BakeMemoryBudget& budget_;
    Allocator& allocator_;
    Array<UniquePtr<OidnFilterSet>> sets_;
    uint64 reserved_ = 0;
    platform::Mutex mutex_;
    platform::ConditionVariable returned_;
    Array<OidnFilterSet*> idle_ ROCKS_GUARDED_BY(mutex_);
};

} // namespace rocks::ignis
