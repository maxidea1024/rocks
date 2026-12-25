#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GraphicsTypes/SparseVolumeTextureFormat.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderSparseVolumeTextureDesc.h>

// sparse volume texture 표다(Docs/Design/Renderer 48.8절 2·3·9). 렌더 lane 소유의 렌더러 전역
// 표이고(머티리얼 표와 같다) 행은 id의 slot index다. 추가는 desc의 배열을 복사하고 메모리 안전
// 검사(graphics::ValidateSparseVolumeTextureFrameLayout와 desc 규칙)를 한다. GPU 자원은
// RendererGpu가 행의 revision으로 만들고 지운다(같은 id를 지웠다 다시 넣으면 revision이 바뀐다).
//
// 사용 예(렌더러 적용 중):
//   if (auto added = table.Add(change.id, change.desc); !added) { ... }
//   if (const RenderSparseVolumeTexture* svt = table.Find(id)) { ... svt->frames[0].View() ... }
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

// 복사한 프레임 하나다.
struct RenderSparseVolumeTextureFrame {
    explicit RenderSparseVolumeTextureFrame(Allocator& allocator) noexcept;

    IntVec3 pageTableResolution;
    IntVec3 pageTableAabbMin;
    Array<uint32> mipPageOffsets;
    Array<uint32> mipPageCounts;
    Array<uint32> pageCoords;
    Array<uint32> tileIndices;
    Array<uint32> parentIndices;
    Array<uint32> tileDataOffsets;
    Array<uint16> voxelCountsA;
    uint32 firstStreamingTile = 0;
    Array<uint8> rootData;
    uint64 streamableBytes = 0;
    // AllMips일 때만 채운다.
    Array<uint8> streamable;

    uint32 MipCount() const noexcept {
        return uint32(mipPageOffsets.Size());
    }

    uint32 TileCount() const noexcept {
        return uint32(voxelCountsA.Size());
    }

    // root tile이 있는가다(맨 위 mip page가 하나).
    bool HasRoot() const noexcept {
        return firstStreamingTile > 0;
    }

    // 배열을 빌려 보는 view다(형식은 SVT의 것).
    graphics::SparseVolumeTextureFrameView View(graphics::PixelFormat formatA,
                                                graphics::PixelFormat formatB) const noexcept;
};

// 표 행 하나다.
struct RenderSparseVolumeTexture {
    explicit RenderSparseVolumeTexture(Allocator& allocator) noexcept;

    RenderSparseVolumeTextureId id;
    // 같은 표 안에서 추가마다 늘어나는 번호다(GPU 자원 식별).
    uint64 revision = 0;
    IntVec3 volumeResolution;
    graphics::PixelFormat formatA = graphics::PixelFormat::Unknown;
    graphics::PixelFormat formatB = graphics::PixelFormat::Unknown;
    Vec4 fallbackA{};
    Vec4 fallbackB{};
    float streamingPoolSizeFactor = 3.0f;
    int32 prefetchFrameCount = 3;
    float prefetchPercentageStepSize = 20.0f;
    float prefetchPercentageBias = 20.0f;
    // 스트리밍 소스다(빌린다 — 렌더러의 스트리밍 관리자가 OnRendererReleased를 부른다).
    RenderSparseVolumeTextureStreamSource* streamSource = nullptr;
    RenderSparseVolumeTextureResidency residency = RenderSparseVolumeTextureResidency::RootOnly;
    Array<RenderSparseVolumeTextureFrame> frames;

    graphics::SparseVolumeTextureFrameView FrameView(uint32 frame) const noexcept {
        return frames[frame].View(formatA, formatB);
    }
};

class ROCKS_RENDERER_API RenderSparseVolumeTextureTable {
public:
    explicit RenderSparseVolumeTextureTable(Allocator& allocator) noexcept;
    RenderSparseVolumeTextureTable(const RenderSparseVolumeTextureTable&) = delete;
    RenderSparseVolumeTextureTable& operator=(const RenderSparseVolumeTextureTable&) = delete;

    // adds를 넣을 행 용량을 확보한다(RenderIdIndexLimit를 넘는 index는 세지 않는다). 오류: 할당
    // 실패(표는 그대로).
    Result<void> Reserve(Span<const RenderSparseVolumeTextureAdd> adds) noexcept;

    // SVT를 복사해 넣는다. 오류:
    // - InvalidArgument: null id, RenderIdIndexLimit 이상 index, 프레임 없음, volumeResolution 축 <
    // 1,
    //   streamingPoolSizeFactor·미리 받기 값이 유한하지 않거나 prefetchFrameCount < 0, 형식이 SVT
    //   형식이 아니거나 둘 다 Unknown, 프레임 page table 축이 1..2048 밖, RootOnly인데 streamable
    //   바이트가 있고 streamSource가 null, AllMips인데 streamSource가 있음.
    // - CorruptData: 프레임 배열 검사 실패(ValidateSparseVolumeTextureFrameLayout), rootData 크기가
    //   root tile 크기와 다름, AllMips인데 streamable 크기가 streamableBytes와 다름, page table
    //   offset이 11|11|10 bit에 담기지 않음.
    // - AlreadyExists(같은 index가 살아 있음), StaleHandle(그 index의 지난 generation 이하), 할당
    //   실패(표는 그대로).
    Result<void> Add(RenderSparseVolumeTextureId id,
                     const RenderSparseVolumeTextureDesc& desc) noexcept;

    // 추가를 받지 못한 id를 기억한다(48.9절 10). 자원은 없고 Find는 null이지만 IsKnown은 참이라, 그
    // id를 참조하는 머티리얼은 추가되고 없음 binding(0)을 읽는다(UE는 잘못된 SVT를 쓰는 머티리얼이
    // 검정 볼륨을 읽는다). 보낸 쪽은 거부를 모르므로 마지막에 Remove를 보낸다. 오류:
    // InvalidArgument(null id, RenderIdIndexLimit 이상 index), AlreadyExists(같은 index가 살아
    // 있음), StaleHandle(그 index의 지난 generation보다 작음), 할당 실패.
    //
    // 사용 예:
    //   if (auto added = table.Add(add.id, add.desc); !added) {
    //       (void)table.Refuse(add.id);
    //   }
    Result<void> Refuse(RenderSparseVolumeTextureId id) noexcept;

    // 살아 있거나 거부된 id인가다(머티리얼 참조 검사).
    bool IsKnown(RenderSparseVolumeTextureId id) const noexcept;

    // 지운다(거부된 id도 받는다). 오류: StaleHandle(살아 있지도 거부되지도 않은 id).
    Result<void> Remove(RenderSparseVolumeTextureId id) noexcept;

    // 살아 있는 id의 행이다(아니면 null).
    const RenderSparseVolumeTexture* Find(RenderSparseVolumeTextureId id) const noexcept;

    // slot index의 살아 있는 행이다(아니면 null — RendererGpu가 index로 훑는다).
    const RenderSparseVolumeTexture* AtIndex(uint32 index) const noexcept;

    // 행 수(쓴 index 중 마지막 + 1)다.
    uint32 IndexCount() const noexcept {
        return uint32(rows_.Size());
    }

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

private:
    Allocator* allocator_;
    Result<void> ReserveIds(usize ids) noexcept;

    Array<uint32> generations_;
    // 거부된 id의 generation이다(0이면 없음 — Refuse).
    Array<uint32> refusedGenerations_;
    Array<UniquePtr<RenderSparseVolumeTexture>> rows_;
    uint64 nextRevision_ = 1;
    uint32 liveCount_ = 0;
};

} // namespace rocks::render
