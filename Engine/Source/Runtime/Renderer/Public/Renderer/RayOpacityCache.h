#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/RayGeometryCache.h>

namespace rocks::render {

inline constexpr uint32 NoRayOpacity = NumericLimits<uint32>::Max();

// 메시의 열쇠에는 행이 없다.
inline constexpr uint32 NoRayOpacityRow = NumericLimits<uint32>::Max();

// 요청이 없는 테이블을 이만큼의 렌더러 프레임 동안 더 둔다. BLAS와 같다.
inline constexpr uint64 RayOpacityKeepFrames = RayGeometryKeepFrames;

// 테이블 하나를 함께 쓰는 구획이다.
struct RayOpacityKey {
    // 지형은 메시가 비었다.
    RenderMeshId mesh;
    uint32 section = 0;
    RenderMaterialId material;
    // 지형과, 파라미터 컬렉션을 읽는 머티리얼만 채운다. 컬렉션의 값은 장면마다 다르다
    // (Docs/Design/MaterialSystem 9.9절).
    RenderSceneId scene = {};
    // 지형만 채운다(8.2.5절). 지형 테이블의 행이다.
    uint32 row = NoRayOpacityRow;
    ViewId view = {};
    // 반투명 구획의 투과 테이블이다(10.13.4절). 아니면 마스크의 불투명도 테이블이다.
    bool transmission = false;

    bool operator==(const RayOpacityKey&) const noexcept = default;
};

struct RayOpacityKeyHash {
    uint64 operator()(const RayOpacityKey& key) const noexcept;
};

// 구획 하나가 받은 칸이다. 요청하는 쪽이 들고 있는다.
struct RayOpacityRef {
    uint32 slot = NoRayOpacity;
    uint64 serial = 0;
};

// 구획 하나의 요청이다.
struct RayOpacityRequest {
    uint32 triangleCount = 0;
    // 물체의 값을 줄 GPU Scene 행이다.
    uint32 gpuRow = 0;
    // 지형의 격자와 모양의 해시(RayTerrainShapeStamp)다. 해시가 바뀌면 테이블이 낡은 것이다.
    RayTerrainGeometry terrain = {};
    uint64 stamp = 0;
};

// 구획 하나의 테이블이다.
struct RayOpacitySlot {
    RayOpacityKey key;
    // 칸을 얻을 때마다 새 값이다. 0이면 빈 칸이다.
    uint64 serial = 0;
    uint64 requestedFrame = 0;
    // 마지막으로 요청한 BeginRequests의 번호와 그 인스턴스의 GPU Scene 행이다.
    uint64 request = 0;
    uint32 gpuRow = 0;
    uint32 triangleCount = 0;
    RayTerrainGeometry terrain;
    // 마지막 요청, 지금 구하는 중인 것, 다 구한 내용의 해시다.
    uint64 stamp = 0;
    uint64 passStamp = 0;
    uint64 readyStamp = 0;
    // 머티리얼이 읽는 텍스처들의 지문(TextureContents)이다. 차례는 위의 셋과 같다.
    uint64 textures = 0;
    uint64 passTextures = 0;
    uint64 readyTextures = 0;
    // 다른 텍스처로 다 구할 때마다 새로 받는, 캐시에서 늘기만 하는 번호다.
    uint64 texturesSerial = 0;
    // 0이면 자리를 잡지 못했다. 구멍 없는 면이거나, 투과 테이블이면 빛을 막지 않는 면이다.
    uint32 level = 0;
    // 테이블의 첫 word(짝수)와 잡은 구간이다.
    uint32 firstWord = 0;
    ElementRange words;
    // 자리를 잡지 못한 때의 놓기 번호다. 그 뒤로 놓은 것이 있으면 다시 잡아 본다.
    uint64 deniedRelease = 0;
    // 다음에 평가할 삼각형과, 마지막으로 평가한 프레임이다.
    uint32 nextTriangle = 0;
    uint64 evaluatedFrame = NumericLimits<uint64>::Max();
    // 모든 삼각형을 한 번 이상 평가했다.
    bool ready = false;
    // 마지막으로 평가하려 했을 때 할 수 없었고, 기다려도 되지 않는다(쓸 셰이더가 없음, 읽을 수 없는
    // 정점). 다 구하지 않은 채로 둔다. 머티리얼이 바뀌면 될 수 있어 프레임마다 다시 해 본다.
    bool isUnevaluable = false;

    // 다 구했지만 그 뒤에 모양이나 텍스처의 mip이 바뀌었다.
    bool IsStale() const noexcept {
        return ready && (readyStamp != stamp || readyTextures != textures);
    }
};

// 이번 그래프에 평가할 삼각형 구간이다.
struct RayOpacityJob {
    uint32 slot = NoRayOpacity;
    RayOpacityKey key;
    uint32 gpuRow = 0;
    RayTerrainGeometry terrain;
    uint32 level = 0;
    // 구획 안의 구간이다.
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
    // 구간의 첫 word다.
    uint32 firstWord = 0;
};

// 마스크 구획의 불투명도 테이블과 반투명 구획의 투과 테이블을 언제 잡고 평가하고 놓을지 정한다
// (Docs/Design/RayScene 8.2.2절, 8.2.3절, 10.13.4절). 자리는 RayGeometryCache의 삼각형 테이블에서
// 얻고, 평가는 GPU 쪽(RaySceneGpu)이 맡는다.
//
// 사용 예(장면 적용 하나):
//   cache.BeginRequests(frame);
//   (void)cache.Request(ref, key, {triangleCount, gpuRow});   // 마스크 구획마다
//   cache.RefreshTextures([&](RenderMaterialId material) noexcept { return ...; });
//   RayOpacityJob job;
//   while (cache.NextJob(wordCapacity, job)) {                // GPU 쪽
//       if (... 평가할 수 있다 ...) { cache.Accept(job); } else { cache.Decline(job, false); }
//   }
//   const uint32 place = cache.PlaceOf(ref);                  // 구획 기록의 넷째 값
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RayOpacityCache {
public:
    // geometries는 이 객체보다 오래 산다.
    RayOpacityCache(Allocator& allocator, RayGeometryCache& geometries) noexcept;
    RayOpacityCache(const RayOpacityCache&) = delete;
    RayOpacityCache& operator=(const RayOpacityCache&) = delete;

    // 모든 테이블의 합의 상한(byte)과, 한 프레임에 평가하는 작은 삼각형 수의 상한이다. 이미 쓰는
    // 것이 상한을 넘으면 모두 놓고 다시 잡는다.
    void SetLimits(uint64 bytes, uint32 evaluationsPerFrame) noexcept;

    // 장면 적용 하나의 요청을 시작한다. 오래 요청이 없던 테이블을 놓는다.
    void BeginRequests(uint64 frame) noexcept;

    // 구획의 테이블을 요청하고 ref를 맞춘다. 자리가 없으면 level을 낮추고, 그래도 없으면 테이블
    // 없는 칸이고 한 번 알린다. 삼각형 수가 바뀌었으면 옛 자리를 바로 놓는다. 오류: 할당 실패(ref는
    // 비었거나 그대로다).
    Result<void> Request(RayOpacityRef& ref, const RayOpacityKey& key,
                         const RayOpacityRequest& request) noexcept;

    // 이번 BeginRequests 뒤에 요청받은 테이블마다 머티리얼이 읽는 텍스처의 지문을 새로 적는다.
    // contentsOf는 `uint64(RenderMaterialId)`다. 지문이 바뀐 테이블은 낡은 것이 되어, 텍스처
    // 스트리밍이 올린 mip이 순환의 차례를 기다리지 않고 반영된다. NextJob 전에 부른다.
    template <typename ContentsOf>
    void RefreshTextures(ContentsOf&& contentsOf) noexcept {
        for (RayOpacitySlot& slot : slots_) {
            if (slot.serial != 0 && slot.request == request_ && slot.level != 0) {
                SetTextures(slot, contentsOf(slot.key.material));
            }
        }
    }

    // 이번 BeginRequests 뒤에 요청받은 것 가운데 다음에 평가할 구간이다. 다 구하지 않은 것이
    // 먼저이고, 그다음은 낡은 것, 구한 것을 저마다 차례로 다시 구한다. 프레임의 상한을 다 썼으면
    // 거짓이다. 버퍼의 wordCapacity를 넘는 테이블은 건너뛴다. 프레임의 첫 평가는 상한보다 커도
    // 삼각형 하나를 준다.
    bool NextJob(uint32 wordCapacity, RayOpacityJob& out) noexcept;

    // NextJob이 준 구간을 평가하기로 했다. 그러지 않은 구간은 다음 프레임에 다시 나온다.
    void Accept(const RayOpacityJob& job) noexcept;

    // NextJob이 준 구간을 평가하지 못했다. isImpossible이면 기다려도 되지 않는 것이라, 그 테이블을
    // 기다리지 않게 표시한다. 거짓이면 표시를 지운다.
    void Decline(const RayOpacityJob& job, bool isImpossible) noexcept;

    // 테이블의 내용을 잃었다. 모두 다시 구한다.
    void ResetBuilds() noexcept;

    void RemoveMesh(RenderMeshId id) noexcept;
    void Clear() noexcept;

    // 구획 기록의 넷째 값이다. 다 구한 테이블이 없으면 0이다.
    uint32 PlaceOf(const RayOpacityRef& ref) const noexcept;

    // ref의 다 구한 테이블이다. 없거나 아직 다 구하지 않았으면 null이다.
    const RayOpacitySlot* FindReady(const RayOpacityRef& ref) const noexcept;

    // ref의 테이블을 더 기다릴 까닭이 없는가다: 다 구했거나, 자리를 잡지 못했거나, 평가할 수 없다.
    // 빈 ref면 거짓이다.
    bool IsSettled(const RayOpacityRef& ref) const noexcept;

    // 이번 BeginRequests 뒤에 요청받은 것 가운데 다음 프레임이 이어서 구할 테이블이 있는가다.
    // 평가할 수 없는 것과, 버퍼가 가질 수 있는 word 수 wordLimit 밖의 것은 세지 않는다.
    bool HasUnfinishedTables(uint32 wordLimit) const noexcept;

    // 칸 수(빈 칸을 포함한 번호 상한)와 칸이다.
    uint32 SlotCount() const noexcept {
        return static_cast<uint32>(slots_.Size());
    }

    const RayOpacitySlot& Slot(uint32 slot) const noexcept {
        return slots_[slot];
    }

    // 자리를 잡은 테이블, 그 가운데 아직 다 구하지 않은 것, 잡은 byte다.
    uint32 TableCount() const noexcept;
    uint32 WaitingCount() const noexcept;

    uint64 Bytes() const noexcept {
        return usedWords_ * sizeof(uint32);
    }

private:
    // 칸들을 차례로 도는 자리와, 이번 적용이 살핀 칸 수다.
    struct Sweep {
        uint32 cursor = 0;
        uint32 visited = 0;
    };

    enum class SweepStep : uint8 {
        Found,
        OutOfBudget,
        Finished
    };

    bool Holds(const RayOpacityRef& ref) const noexcept;
    Result<uint32> Acquire(const RayOpacityKey& key, uint32 triangleCount) noexcept;
    Result<void> TakeWords(RayOpacitySlot& slot) noexcept;
    void FreeWords(RayOpacitySlot& slot) noexcept;
    static void SetTextures(RayOpacitySlot& slot, uint64 contents) noexcept;
    static void RestartRefresh(RayOpacitySlot& slot) noexcept;
    SweepStep Advance(Sweep& sweep, bool staleOnly, uint32 wordCapacity,
                      RayOpacityJob& out) noexcept;
    bool Offer(uint32 slot, uint32 wordCapacity, RayOpacityJob& out) const noexcept;
    void Release(uint32 slot) noexcept;

    RayGeometryCache* geometries_;
    Array<RayOpacitySlot> slots_;
    Array<uint32> freeSlots_;
    HashMap<RayOpacityKey, uint32, RayOpacityKeyHash> slotOfKey_;
    // 이번 적용이 요청한, 다 구하지 않은 칸들이다(요청 순).
    Array<uint32> waiting_;
    usize waitingNext_ = 0;
    Sweep staleSweep_;
    Sweep readySweep_;
    uint64 nextSerial_ = 1;
    uint64 texturesSerial_ = 0;
    uint64 request_ = 0;
    uint64 releases_ = 1;
    uint64 frame_ = NumericLimits<uint64>::Max();
    uint64 limitWords_ = 0;
    uint64 usedWords_ = 0;
    uint32 evaluationLimit_ = 0;
    uint64 evaluated_ = 0;
    bool fullReported_ = false;
};

} // namespace rocks::render
