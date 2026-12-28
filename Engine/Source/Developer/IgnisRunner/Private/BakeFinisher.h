#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <IgnisCore/Backend/BakeShadowUnitData.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Lightmap/BakedAllocation.h>
#include <IgnisCore/Lightmap/LightmapLayers.h>
#include <IgnisCore/Lightmap/LightmapTexelValue.h>
#include <IgnisCore/Scene/BakeScene.h>

#include "BakeDenoiser.h"
#include "BakeUnitStore.h"
#include "FinishedAllocation.h"
#include "StoredBakeUnit.h"

namespace rocks::ignis {

// 진행률에서 후처리가 texel 하나에 세는 일이다(누적은 texel × 표본 수).
inline constexpr uint64 BakeFinishWorkPerTexel = 64;

// 단위 파일들을 할당마다 하나의 할당 파일로 바꾼다(Docs/Design/Ignis 14.15.2절): 누적 값 → texel
// 값 → denoise → 여백 → 인코딩. 작은 할당은 여럿을 함께, 큰 할당은 하나씩 안쪽을 나눠 처리한다.
// 결과는 나누는 방법과 관계없이 같다.
//
// 예:
//   BakeFinisher finisher(input, pool, allocator);
//   while (!finisher.IsDone()) {
//       if (const ErrorCode error = finisher.FinishBatch(); error != ErrorCode::None) { ... }
//   }
//   finisher.Allocations(); // 할당 번호 순서
//
// 시험이 이 클래스만 따로 돌리므로 export한다.
class BakeFinisher {
public:
    // 가리키는 것은 finisher보다 오래 살아야 한다.
    struct Input {
        const BakeScene& scene;
        const ContentHash& sceneRevision;
        Span<const BakeWorkUnit> units;
        // units마다의 해시다.
        Span<const StoredBakeUnit> stored;
        BakeDenoiser& denoiser;
        BakeUnitStore& store;
        const CancelToken& cancel;
        uint32 threads = 1;
    };

    ROCKS_IGNISRUNNER_API BakeFinisher(const Input& input, BakeWorkSplitter& pool,
                                       Allocator& allocator) noexcept;

    // 할당과 단위를 잇고, 조건이 같은 파일이 이미 있는 할당을 가려낸다. 한 번 부른다.
    //
    // 실패: OutOfMemory, Cancelled.
    ROCKS_IGNISRUNNER_API ErrorCode Prepare() noexcept;

    bool IsDone() const noexcept {
        return next_ == pending_.Size();
    }

    // 다시 쓸 파일이 없는 다음 할당 한 묶음을 처리해 파일로 쓴다.
    //
    // 실패: CorruptData(단위 파일이 없거나 계산한 것과 다름), OutOfMemory, Cancelled, 쓰기 오류.
    ROCKS_IGNISRUNNER_API ErrorCode FinishBatch() noexcept;

    // 이번 실행이 쓴 할당 파일 수다. 다시 쓴 파일은 세지 않는다.
    uint32 WrittenCount() const noexcept {
        return writtenCount_.Load<platform::MemoryOrder::Relaxed>();
    }

    // 마지막 실패가 할당 파일이나 그 texel 상태 파일을 쓰다 난 것인지다.
    bool HasWriteFailed() const noexcept {
        return hasWriteFailed_.Load<platform::MemoryOrder::Relaxed>();
    }

    Span<const FinishedAllocation> Allocations() const noexcept {
        return finished_.View();
    }

private:
    // 할당 하나의 단위들이다.
    struct Sources {
        uint32 firstLightmap = 0;
        uint32 lightmapCount = 0;
        uint32 shadow = BakeNoIndex;
    };

    // 할당 하나를 처리하는 상태다.
    struct Work {
        uint32 allocation = 0;
        BakeWorkSplitter& splitter;
        Array<LightmapTexelValue> texels;
        // texel마다 LightmapTexelMark다.
        Array<uint8> marks;
        BakedAllocation baked;
    };

    void ConnectUnits() noexcept;
    ErrorCode FindReusable() noexcept;
    // 다음 count개 할당을 거를 준비를 하고 함께 처리할 수 있는 수를 돌려준다. 할당 하나를 안쪽에서
    // 나누면 isSplit이 참이다.
    Result<uint32> PrepareDenoiser(uint32 count, bool isSplit) noexcept;
    ErrorCode Finish(uint32 allocation, BakeWorkSplitter& splitter) noexcept;
    ErrorCode Build(Work& work) noexcept;
    ErrorCode MakeKey(uint32 allocation, BakedAllocationKey& out) const noexcept;
    LightmapLayers LayersOf() const noexcept;
    ErrorCode Resolve(Work& work) noexcept;
    ErrorCode ResolveUnit(Work& work, uint32 unit, uint32& covered, uint32& invalid) noexcept;
    // 할당 파일의 해시가 allocation인 texel 상태 파일을 쓴다.
    ErrorCode WriteMarks(Work& work, const ContentHash& allocation) noexcept;
    ErrorCode Denoise(Work& work) noexcept;
    ErrorCode DenoiseTiles(Work& work) noexcept;
    ErrorCode ReadShadows(Work& work, BakeShadowUnitData& out) noexcept;
    ErrorCode Encode(Work& work) noexcept;
    ErrorCode EncodeShadows(Work& work, BakeShadowUnitData& shadows) noexcept;
    // 라이트맵을 두는 조건이다(UE bNeedsLightMap).
    bool NeedsLightmap(const Work& work, const BakeShadowUnitData& shadows) const noexcept;
    // 단위 파일을 읽는다. 크기는 그 단위에서 나올 수 있는 만큼까지다.
    ErrorCode ReadUnitBytes(uint32 unit, Array<uint8>& bytes) noexcept;
    uint64 TexelCountOf(uint32 allocation) const noexcept;

    Input input_;
    BakeWorkSplitter& pool_;
    Allocator& allocator_;
    ContentHash denoiserHash_;
    Array<Sources> sources_;
    Array<FinishedAllocation> finished_;
    // 새로 만들 할당의 번호다(오름차순). next_는 이 배열의 번호다.
    Array<uint32> pending_;
    uint32 next_ = 0;
    platform::Atomic<uint32> writtenCount_{0};
    platform::Atomic<bool> hasWriteFailed_{false};
};

} // namespace rocks::ignis
