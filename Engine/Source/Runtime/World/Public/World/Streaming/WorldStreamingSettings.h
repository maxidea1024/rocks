#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <World/Streaming/StreamingGrid.h>
#include <World/Streaming/WorldLayerEntry.h>
#include <World/Streaming/WorldLayerOperator.h>

namespace rocks {

// 이름을 비운 주 격자의 이름이다.
inline constexpr StringView DefaultStreamingGridName = "Main";
// navigation tile 묶음 칸 한 변(cm)의 기본값과 하한이다.
inline constexpr int32 DefaultStreamingNavigationChunkSize = 102400;
inline constexpr int32 MinStreamingNavigationChunkSize = 100;

// 한 맵의 스트리밍 설정이다(UE UWorldPartition — Docs/Design/WorldStreaming 2.1절).
// WorldSettings::streaming이 담는다. enabled면 쿠킹이 맵을 셀로 나누고 게임 World가 셀을
// 스트리밍한다. 레벨 저장·쿠킹 검증(ValidateLevelForSave)이 enabled인 설정의 값을 검사한다
// (LevelDiagnosticCode::InvalidStreamingSettings).
//
// 격자 번호는 0이 mainGrid, i + 1이 additionalGrids[i]다. 예:
//   for (uint32 index = 0; index < streaming.GridCount(); ++index) {
//       const StreamingGrid& grid = streaming.Grid(index);
//   }
ROCKS_STRUCT()
struct WorldStreamingSettings {
    ROCKS_GENERATED_BODY()

    explicit WorldStreamingSettings(Allocator& allocator) noexcept
        : additionalGrids(allocator), layers(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "World Streaming", DisplayName = "Enable Streaming",
                   Help = "Splits this map into cells that load around the players.")
    bool enabled = false;
    // Actor가 격자를 고르지 않으면 쓰는 격자다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Grid of actors that do not pick a grid.")
    StreamingGrid mainGrid;
    // 이름으로 고르는 격자들이다. 이름이 비지 않고 서로 달라야 한다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "More grids. Each needs its own name.")
    Array<StreamingGrid> additionalGrids;
#if ROCKS_WITH_EDITOR_DATA
    // 함께 스트리밍할 navigation tile 묶음 칸의 한 변이다(UE NavigationDataChunkGridSize —
    // Docs/Design/Navigation 8.2절 ND63). 쿠킹과 Tryout이 셀을 나눌 때만 읽는다.
    ROCKS_PROPERTY(EditorOnly, Edit, Advanced, Category = "World Streaming", Units = "Centimeters",
                   Min = 100,
                   Help = "Edge length of the navmesh pieces that stream with the cells.")
    int32 navigationChunkSize = DefaultStreamingNavigationChunkSize;
#endif
    // 이 맵의 월드 층이다. 에셋이 서로 달라야 한다.
    ROCKS_PROPERTY(Edit, Category = "World Layers", Help = "World layers this map uses.")
    Array<WorldLayerEntry> layers;
    ROCKS_PROPERTY(Edit, Advanced, Category = "World Layers",
                   Help = "How the layers of a cell with several layers combine.")
    WorldLayerOperator layerOperator = WorldLayerOperator::Or;

    // 격자 수다(1 이상).
    uint32 GridCount() const noexcept {
        return static_cast<uint32>(additionalGrids.Size()) + 1;
    }

    // index 격자다. index는 GridCount()보다 작아야 한다.
    const StreamingGrid& Grid(uint32 index) const noexcept {
        return index == 0 ? mainGrid : additionalGrids[index - 1];
    }
};

} // namespace rocks
