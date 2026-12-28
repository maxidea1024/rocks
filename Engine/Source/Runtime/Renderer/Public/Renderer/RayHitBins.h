#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/RayGeometryCache.h>

namespace rocks::render {

inline constexpr uint32 NoRayHitBin = NumericLimits<uint32>::Max();
inline constexpr uint32 NoRayHitRow = NumericLimits<uint32>::Max();

// 묶음 수의 상한이다. 넘는 구획은 히트의 표면이 없다.
inline constexpr uint32 MaxRayHitBins = 16384;

// 요청이 없는 묶음을 이만큼의 렌더러 프레임 동안 더 둔다.
inline constexpr uint64 RayHitBinKeepFrames = 120;

// 히트에서 함께 평가하는 구획들이다(Docs/Design/RayScene 8.3.1절).
struct RayHitBinKey {
    // 지형은 메시가 비었다.
    RenderMeshId mesh;
    uint32 section = 0;
    RenderMaterialId material;
    // 정점을 행마다 다르게 읽는 것(skinned 메시, 지형)만 채운다. row는 장면 테이블이나 지형
    // 테이블의 행이다.
    RenderSceneId scene;
    uint32 row = NoRayHitRow;
    // 지형만 채운다.
    ViewId view;
    // 스플라인 메시의 정점 입력으로 평가한다(4.10절). 곡선은 히트의 GPU Scene 행이 준다.
    bool splineMesh = false;

    bool operator==(const RayHitBinKey&) const noexcept = default;
};

struct RayHitBinKeyHash {
    uint64 operator()(const RayHitBinKey& key) const noexcept;
};

// 구획 하나가 받은 묶음이다. 요청하는 쪽이 들고 있는다.
struct RayHitBinRef {
    uint32 bin = NoRayHitBin;
    uint64 serial = 0;
};

struct RayHitBin {
    RayHitBinKey key;
    // 번호를 얻을 때마다 새 값이다. 0이면 빈 번호다.
    uint64 serial = 0;
    uint64 requestedFrame = 0;
    // 지형의 모양이다(지형이 아니면 빈 값). 요청할 때마다 바꾼다.
    RayTerrainGeometry terrain;
};

// 히트에서 머티리얼을 평가할 묶음의 번호를 준다(Docs/Design/RayScene 8.3.1절). 번호는 요청하는
// 동안 그대로다. RendererRayScenes가 하나를 갖는다.
//
// 사용 예(장면 적용 하나):
//   bins.BeginRequests(frame);
//   (void)bins.Request(ref, key);
//   const uint32 number = bins.NumberOf(ref);             // 구획 기록에 적는다
//   for (uint32 bin = 0; bin < bins.Count(); ++bin) {     // GPU 쪽
//       if (bins.IsRequested(bin)) { ... bins.Bin(bin).key ... }
//   }
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RayHitBins {
public:
    explicit RayHitBins(Allocator& allocator) noexcept;
    RayHitBins(const RayHitBins&) = delete;
    RayHitBins& operator=(const RayHitBins&) = delete;

    // 장면 적용 하나의 요청을 시작한다. 오래 요청이 없던 묶음을 놓는다.
    void BeginRequests(uint64 frame) noexcept;

    // 구획의 묶음을 요청하고 ref를 맞춘다. terrain은 지형의 모양이다. 번호가 다 찼으면 ref가 비고
    // 한 번 알린다. 오류: 할당 실패(ref는 비었다).
    Result<void> Request(RayHitBinRef& ref, const RayHitBinKey& key,
                         const RayTerrainGeometry& terrain = {}) noexcept;

    // ref의 번호다. 놓은 묶음이나 빈 ref면 NoRayHitBin이다.
    uint32 NumberOf(const RayHitBinRef& ref) const noexcept {
        return Holds(ref) ? ref.bin : NoRayHitBin;
    }

    void RemoveMesh(RenderMeshId id) noexcept;
    void Clear() noexcept;

    // 번호의 상한이다(빈 번호를 포함한다).
    uint32 Count() const noexcept {
        return static_cast<uint32>(bins_.Size());
    }

    const RayHitBin& Bin(uint32 bin) const noexcept {
        return bins_[bin];
    }

    // 이번 프레임에 요청받은 묶음인가다.
    bool IsRequested(uint32 bin) const noexcept {
        return bins_[bin].serial != 0 && bins_[bin].requestedFrame == frame_;
    }

private:
    bool Holds(const RayHitBinRef& ref) const noexcept;
    Result<uint32> Acquire(const RayHitBinKey& key) noexcept;
    void Release(uint32 bin) noexcept;

    Array<RayHitBin> bins_;
    Array<uint32> freeBins_;
    HashMap<RayHitBinKey, uint32, RayHitBinKeyHash> binOfKey_;
    uint64 nextSerial_ = 1;
    uint64 frame_ = NumericLimits<uint64>::Max();
    bool fullReported_ = false;
};

} // namespace rocks::render
