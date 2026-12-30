#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/SparseVolumeTexturePool.h>
#include <RendererShaders/RendererShaderTypes.h>

// sparse volume texture GPU 자원이다(Docs/Design/Renderer 48.8절 8·9). RendererGpu(렌더 lane)가
// 렌더러 전역 SVT 테이블(RenderSparseVolumeTextureTable)의 행마다 tile 텍스처(속성 A·B)와 프레임별
// page table을 만들어 내보내고, 다음 장면 그래프부터 들여 binding으로 낸다.
//
// 사용 예(소비 pass — 같은 장면 그래프 안):
//   SparseVolumeTextureBinding binding;
//   if (gpu.FindSparseVolumeTextureBinding(id, frame, binding)) {
//       parameters->pageTable.texture = binding.pageTable;
//   }
namespace rocks::render {

// SVT 엔진 CS 항목과 자원 지도다(48.8절 8). 올리기는 형식 퍼뮤테이션마다다(GLES는 core image 형식
// 넷만 — 없는 퍼뮤테이션은 지도가 null이고 그 형식 SVT는 만들지 않는다). page table 갱신은 하나다.
// 옛 쿠킹이면 열리지 않는다(IsOpen 거짓 — SVT를 만들지 않고 Warning 한 번).
struct SparseVolumeTextureShaders {
    uint32 uploadEntries[SparseVolumeTextureUploadFormatCount] = {};
    UniquePtr<ShaderResourceMap> uploadMaps[SparseVolumeTextureUploadFormatCount];
    uint32 pageTableEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> pageTableMap;
    // 표본 대조 CS(48.10절 5 — 시험·디버그용, 없으면 null이고 기록이 NotFound)다.
    uint32 sampleEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> sampleMap;

    bool IsOpen() const noexcept {
        return pageTableMap != nullptr;
    }
};

// SVT 엔진 CS를 연다. page table 갱신 CS가 집합에 없으면 비워 두고 NotFound다(올리기 퍼뮤테이션은
// 없어도 된다). 지도를 만들지 못하면 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenSparseVolumeTextureShaders(Allocator& allocator, ShaderSet& shaders,
                               SparseVolumeTextureShaders& out) noexcept;

// tile 텍스처 형식의 올리기 퍼뮤테이션이다(BGRA8Unorm은 Rgba8). SVT 형식이 아니면 거짓이다.
ROCKS_RENDERER_API bool
SparseVolumeTextureUploadFormatOf(graphics::PixelFormat attributeFormat,
                                  SparseVolumeTextureUploadFormat& out) noexcept;

// SVT 하나의 GPU 자원이다(행 slot index마다). revision이 행과 다르면 다시 만든다.
struct SparseVolumeTextureGpuEntry {
    explicit SparseVolumeTextureGpuEntry(Allocator& allocator) noexcept
        : pageTables(allocator), graphPageTables(allocator) {
    }

    // 행 slot index와 revision이다.
    uint32 index = 0;
    uint64 revision = 0;
    // 자원을 만든 렌더러 프레임이다. 그 프레임의 다른 장면은 그래프 자원을 그대로 쓴다(handle은
    // 그래프가 끝나야 Ready다).
    uint64 createdFrame = 0;
    // 만들지 않았다(형식·장치 능력·크기·셰이더 — 그 행에 Warning 한 번). 행이 바뀔 때까지 binding이
    // 없다.
    bool unavailable = false;
    // tile 텍스처 크기(tile 단위)와 voxel 해상도다.
    IntVec3 tileTextureTiles{1, 1, 1};
    IntVec3 tileTextureVoxels{1, 1, 1};
    // 속성 A·B tile 텍스처다(없는 속성은 null).
    RenderHandle tiles[graphics::SparseVolumeAttributeCount];
    // 프레임마다 page table(R32Uint 3D, mip 수 = 프레임 mip 수)이다.
    Array<RenderHandle> pageTables;
    // 마지막으로 준비한 장면 그래프의 자원이다(binding 조회가 읽는다).
    GraphTexture graphTiles[graphics::SparseVolumeAttributeCount];
    Array<GraphTexture> graphPageTables;
};

// 소비 셰이더가 묶는 SVT 자원이다(48.8절 9). 없는 속성의 tile은 내장 검정 3D 텍스처다. packed는
// MakeSparseVolumeTexturePackedUniforms 값이다.
struct SparseVolumeTextureBinding {
    GraphTexture pageTable;
    GraphTexture tileA;
    GraphTexture tileB;
    SparseVolumeTexturePackedUniforms packed;
};

} // namespace rocks::render
