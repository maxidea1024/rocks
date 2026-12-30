#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderSparseVolumeTextureStream.h>
#include <RenderData/RenderStreamSource.h>

// sparse volume texture(SVT) 기술이다(Docs/Design/Renderer 48.8절 2 — UE FStreamingManager::
// AddInternal의 입력). 게임 lane(다리 층)이 SVT 에셋의 프레임 쿠킹 데이터를 이 중립 desc로 넘기고
// 렌더러가 tile 풀·page table을 만든다. RenderData는 Texture 모듈에 의존하지 않으므로 배열은
// span이다. 다리 층은 Texture ValidateSparseVolumeTextureFrame으로 먼저 검증하고, 렌더러는 메모리
// 안전에 필요한 배열 검사(graphics::ValidateSparseVolumeTextureFrameLayout)만 다시 한다.
//
// 수명: span은 packet 동안만 빌린다(렌더러가 적용 때 복사한다).
//
// 사용 예(게임 lane):
//   render::RenderSparseVolumeTextureFrameDesc frames[1];
//   frames[0].pageTableResolution = frame.header.pageTableResolution;
//   frames[0].pageCoords = frame.topology.pageCoords.View();   // 나머지 배열도 같다
//   frames[0].rootData = frame.rootData.View();
//   render::RenderSparseVolumeTextureAdd add;
//   add.id = svtId;
//   add.desc.volumeResolution = svt.volumeResolution;
//   add.desc.formatA = graphics::PixelFormat::R16Float;
//   add.desc.frames = frames;
namespace rocks::render {

// mip 하나의 page 범위다(topology page 배열 안).
struct RenderSparseVolumeMipPages {
    uint32 pageOffset = 0;
    uint32 pageCount = 0;
};

// 프레임 하나다(Texture SparseVolumeTextureFrameData의 렌더 부분). mips는 mip 0부터다.
struct RenderSparseVolumeTextureFrameDesc {
    IntVec3 pageTableResolution;
    IntVec3 pageTableAabbMin;
    Span<const RenderSparseVolumeMipPages> mips;
    Span<const uint32> pageCoords;
    Span<const uint32> tileIndices;
    Span<const uint32> parentIndices;
    Span<const uint32> tileDataOffsets;
    Span<const uint16> voxelCountsA;
    uint32 firstStreamingTile = 0;
    // root tile 압축 바이트다(늘 올린다).
    Span<const uint8> rootData;
    // root 밖 tile의 압축 바이트 크기다(RootOnly는 SVT3 스트리밍이 읽는다).
    uint64 streamableBytes = 0;
    // AllMips일 때 root 밖 tile 바이트 전체다(크기 streamableBytes). RootOnly면 비운다.
    Span<const uint8> streamable;
};

// 상주 방식이다.
enum class RenderSparseVolumeTextureResidency : uint8 {
    // root tile만 추가 때 올리고 나머지는 스트리밍한다(UE와 같다 — SVT3).
    RootOnly,
    // 모든 tile을 추가 때 올린다(시험·에디터 미리보기). tile 풀은 null tile + 모든 프레임 tile이다.
    AllMips
};

struct RenderSparseVolumeTextureDesc {
    // 모든 프레임 voxel AABB 합집합의 해상도다(packed uniform의 page 해상도 — 각 축 ≥ 1).
    IntVec3 volumeResolution;
    graphics::PixelFormat formatA = graphics::PixelFormat::Unknown;
    graphics::PixelFormat formatB = graphics::PixelFormat::Unknown;
    // 양자화 전 fallback 값이다(렌더러가 속성 형식으로 양자화해 빈 voxel에 쓴다).
    Vec4 fallbackA{};
    Vec4 fallbackB{};
    // tile 풀 크기 계수다(UE StreamingPoolSizeFactor — 유한).
    float streamingPoolSizeFactor = 3.0f;
    RenderSparseVolumeTextureResidency residency = RenderSparseVolumeTextureResidency::RootOnly;
    // 프레임들이다(1개 이상).
    Span<const RenderSparseVolumeTextureFrameDesc> frames;
    // root 밖 tile 바이트 소스다(48.9절 1). RootOnly에서 streamableBytes가 0이 아닌 프레임이 있으면
    // 필수이고, AllMips에서는 null이어야 한다. 렌더러가 OnRendererReleased를 부를 때까지
    // 산다(추가가 거부돼도 부른다).
    RenderStreamSource* streamSource = nullptr;
    // 미리 받기 값이다(UE NumberOfPrefetchFrames·PrefetchPercentageStepSize·PrefetchPercentageBias
    // —
    // %, 48.9절 6).
    int32 prefetchFrameCount = 3;
    float prefetchPercentageStepSize = 20.0f;
    float prefetchPercentageBias = 20.0f;
};

struct RenderSparseVolumeTextureAdd {
    RenderSparseVolumeTextureId id;
    RenderSparseVolumeTextureDesc desc;
};

} // namespace rocks::render
