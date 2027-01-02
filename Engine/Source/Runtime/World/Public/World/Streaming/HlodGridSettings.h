#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// HLOD 격자 한 변(cm)과 로드 범위(cm)의 기본값이다.
inline constexpr int32 DefaultHlodCellSize = 25600;
inline constexpr int32 DefaultHlodLoadingRange = 51200;
// 셀의 이름에서 소스 격자와 HLOD 격자를 가르는 글자다. 격자 이름에는 쓸 수 없다.
inline constexpr char HlodGridNameSeparator = ':';

// HLOD 셀을 담을 격자 하나의 설정이다(UE URuntimePartition의 HLODSetups — Docs/Design/Hlod 2.2절).
// WorldStreamingSettings::hlodGrids의 원소다. 여기 없는 층은 자동 격자에 담긴다. 자동 격자의
// 크기와 범위는 앞 단계의 두 배다. 굽기만 읽는다.
//
// 예(먼 단계를 더 멀리 보이기):
//   HlodGridSettings grid(allocator);
//   grid.name = farName;
//   (void)grid.layers.TryPushBack(farLayer);
//   grid.cellSize = 102400;
//   grid.loadingRange = 409600;
//   (void)settings.streaming.hlodGrids.TryPushBack(Move(grid));
ROCKS_STRUCT()
struct HlodGridSettings {
    ROCKS_GENERATED_BODY()

    explicit HlodGridSettings(Allocator& allocator) noexcept : layers(allocator) {
    }

    // 소스 격자 안에서 서로 달라야 한다. 자동 격자의 이름("Hlod<숫자>")은 쓸 수 없다.
    ROCKS_PROPERTY(Edit, Category = "HLOD",
                   Help = "Name of this HLOD grid. It must be unique for the source grid.")
    Name name;
    // 비면 주 격자다.
    ROCKS_PROPERTY(Edit, Category = "HLOD",
                   Help = "Streaming grid whose cells this grid stands in for. Empty uses the main "
                          "grid of the map.")
    Name sourceGrid;
    // HLOD 층 에셋(HlodLayerAsset — Hlod 모듈)이다. World는 그 타입을 모르므로 형은 Object다. 한
    // 소스 격자에서 한 층은 격자 하나에만 든다.
    ROCKS_PROPERTY(Edit, LazyLoad, Category = "HLOD",
                   Help = "HLOD layers whose results go into this grid.")
    Array<SoftObjectRef<Object>> layers;
    ROCKS_PROPERTY(Edit, Category = "HLOD", Units = "Centimeters", Min = 1,
                   Help = "Edge length of the smallest HLOD cell.")
    int32 cellSize = DefaultHlodCellSize;
    // 앞 단계의 범위보다 커야 보일 때가 있다. 굽기가 본다.
    ROCKS_PROPERTY(Edit, Category = "HLOD", Units = "Centimeters", Min = 1,
                   EnableIf = "spatiallyLoaded",
                   Help = "HLOD cells closer than this to a streaming source are loaded.")
    int32 loadingRange = DefaultHlodLoadingRange;
    // 거짓이면 이 격자의 대신은 거리와 상관없이 늘 올라와 있다.
    ROCKS_PROPERTY(Edit, Category = "HLOD", DisplayName = "Is Spatially Loaded",
                   Help = "Loads HLOD cells only near streaming sources. When off, they are always "
                          "loaded.")
    bool spatiallyLoaded = true;
    // 셀 정렬 값이다(작을수록 먼저).
    ROCKS_PROPERTY(Edit, Advanced, Category = "HLOD",
                   Help = "Cells of a grid with a lower value load first.")
    int32 priority = 0;
};

} // namespace rocks
