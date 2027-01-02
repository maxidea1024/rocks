#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Streaming/HlodGridSettings.h>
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
        : additionalGrids(allocator), layers(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          baseNavigationLayers(allocator), defaultHlodLayer(allocator), hlodGrids(allocator)
#endif
    {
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
#if ROCKS_WITH_EDITOR_DATA
    // 저장하는 navmesh에 넣을 층이다(WorldLayerAsset — UE BaseNavmeshDataLayers, Docs/Design/
    // Navigation 8.8절). 층에 든 Actor는 그 층 하나라도 여기 있어야 navmesh에 들고, 층이 없는
    // Actor는 늘 든다. 모두 layers에 있는 층이어야 한다. 저장·쿠킹·Tryout만 읽는다.
    ROCKS_PROPERTY(EditorOnly, Edit, LazyLoad, Advanced, Category = "World Layers",
                   Help =
                       "World layers whose actors are part of the saved navmesh. Actors in other "
                       "layers are left out of it.")
    Array<SoftObjectRef<Object>> baseNavigationLayers;
#endif
    ROCKS_PROPERTY(Edit, Advanced, Category = "World Layers",
                   Help = "How the layers of a cell with several layers combine.")
    WorldLayerOperator layerOperator = WorldLayerOperator::Or;
#if ROCKS_WITH_EDITOR_DATA
    // 층을 고르지 않은 Actor의 HLOD 층(HlodLayerAsset — UE UWorldPartition::DefaultHLODLayer,
    // Docs/Design/Hlod 2.2절)이다. 비면 그런 Actor는 HLOD가 없다. 굽기만 읽는다. 레벨 인스턴스로
    // 넣은 안쪽 레벨의 값은 쓰지 않는다.
    ROCKS_PROPERTY(EditorOnly, Edit, LazyLoad, Category = "HLOD",
                   DisplayName = "Default HLOD Layer",
                   Help = "HLOD layer of actors that do not pick one. Empty gives them no HLOD.")
    SoftObjectRef<Object> defaultHlodLayer;
    // HLOD 셀의 격자를 바꾼다. 없는 층은 자동 격자에 담긴다.
    ROCKS_PROPERTY(EditorOnly, Edit, Advanced, Category = "HLOD", DisplayName = "HLOD Grids",
                   Help = "Cell sizes and ranges for chosen HLOD layers. Other layers use twice "
                          "the values of the grid they stand in for.")
    Array<HlodGridSettings> hlodGrids;
#endif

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
