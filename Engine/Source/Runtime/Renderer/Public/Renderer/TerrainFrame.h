#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

class RenderTerrainTable;

// 레코드가 없는(그리지 않는) 행의 표시다.
inline constexpr uint32 NoTerrainRecord = NumericLimits<uint32>::Max();

// 지형 프레임 자료다(Docs/Design/Renderer 45.2.9절 TNR1b3 — Renderer::Terrain()). 장면 자원
// terrainData(RGBA32Float typed — TerrainDataSlot)에 올리는 float4 원소를 갖는다: [LOD 영역 — view
// 블록을 view 순서로, 그 뒤 voxel 단계 블록(Renderer::TerrainVoxelLods)을 단계 순서로 잇고 float
// 넷을 원소 하나에 담는다, 남는 칸 −1] + [레코드 — TerrainRecordFloat4Count씩, 행 오름차순]. 블록
// b의 시작(float 번호)은 b × LodCellCount다.
//
// 사용 예(GPU 기록):
//   const TerrainFrame& frame = renderer.Terrain();
//   const uint32 record = frame.recordOfRow[item.row];
//   const uint32 blockStart = viewIndex * frame.lodCellCount;
struct TerrainFrame {
    explicit TerrainFrame(Allocator& allocator) noexcept : data(allocator), recordOfRow(allocator) {
    }

    void Clear() noexcept {
        data.Clear();
        recordOfRow.Clear();
        lodCellCount = 0;
        lodElementCount = 0;
        overLimit = false;
    }

    // LOD 영역 + 레코드다(비었으면 그릴 지형이 없다).
    Array<shader::ShaderFloat4> data;
    // 행마다 레코드 시작(float4 번호 — 레코드가 없으면 NoTerrainRecord)이다(테이블 행 수).
    Array<uint32> recordOfRow;
    // LOD 블록 하나의 칸 수(table.LodCellCount())와 LOD 영역 float4 원소 수다.
    uint32 lodCellCount = 0;
    uint32 lodElementCount = 0;
    // 원소 수가 장치 typed buffer 상한을 넘어 이번 프레임 지형을 그리지 않는다(data는 비었다).
    bool overLimit = false;
};

// LOD 블록 blockCount개를 실은 프레임 자료의 float4 원소 수다(레코드가 없으면 0 —
// BuildTerrainFrame과 같은 식).
ROCKS_RENDERER_API uint64 TerrainFrameElementCount(const RenderTerrainTable& table,
                                                   usize blockCount) noexcept;

// 지형 프레임 자료를 만든다(45.2.9절). lodBlocks는 블록 번호 순서의 LOD 블록(각
// table.LodCellCount() 칸)이다. 레코드는 살아 있고 GPU 행과 LOD 칸이 있는 행마다
// PackTerrainRecord(desc, group, GPU 행)다. 원소 수가 maxElements를 넘으면 overLimit을 세우고
// data·레코드를 비운다(로그는 부르는 쪽 — 결정 R18). 오류: 할당 실패(out은 비었다).
ROCKS_RENDERER_API Result<void> BuildTerrainFrame(const RenderTerrainTable& table,
                                                  Span<const Span<const float>> lodBlocks,
                                                  uint32 maxElements, TerrainFrame& out) noexcept;

} // namespace rocks::render
