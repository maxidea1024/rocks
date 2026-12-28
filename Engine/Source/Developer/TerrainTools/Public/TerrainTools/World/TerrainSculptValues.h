#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <TerrainTools/Display/TerrainBrushShape.h>
#include <TerrainTools/Sculpt/TerrainFlattenMode.h>
#include <TerrainTools/Sculpt/TerrainNoiseMode.h>
#include <TerrainTools/Sculpt/TerrainRainMode.h>

namespace rocks {

// Sculpt 도구들의 설정 값이다(Docs/Design/Terrain 7.5절, 8.9.2절, 8.9.5절 — 기본값과 범위는 UE
// ULandscapeEditorObject). 에디터의 도구 설정(TerrainToolSettings)과 사용자 설정이 필드로 갖고,
// 시험과 명령줄은 바로 쓴다.
//
// 사용 예:
//   TerrainSculptValues values;
//   values.brushRadius = 1000.0f;
//   auto changed = stroke.Apply(world, values, positions, seconds, sink);
ROCKS_STRUCT()
struct ROCKS_TERRAINTOOLS_API TerrainSculptValues {
    ROCKS_GENERATED_BODY()

    static constexpr float MaxStrength = 10.0f;
    static constexpr float MinBrushRadius = 1.0f;
    static constexpr float MaxBrushRadius = 65536.0f;
    static constexpr int32 MinSmoothRadius = 1;
    static constexpr int32 MaxSmoothRadius = 31;
    static constexpr float MaxDetailScale = 0.99f;
    static constexpr float MinNoiseScale = 1.0f;
    static constexpr float MaxNoiseScale = 512.0f;
    static constexpr int32 MaxErosionThreshold = 256;
    static constexpr int32 MinErosionIterations = 1;
    static constexpr int32 MaxErosionIterations = 300;
    static constexpr int32 MinRainAmount = 1;
    static constexpr int32 MaxRainAmount = 512;
    static constexpr float MinSedimentCapacity = 0.1f;
    static constexpr float MaxSedimentCapacity = 1.0f;
    static constexpr float MinRampWidth = 1.0f;

    // 도구 세기다. 펜 압력을 쓰는 쪽은 곱해서 넣는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Tool Strength", Min = 0,
                   Max = 10, SliderMin = 0, SliderMax = 1,
                   Help = "Strength of the tool. If you're using a pen with pressure-sensing, the "
                          "pressure used affects the strength of the tool.")
    float strength = 0.3f;

    // Smooth, Flatten, 침식, Ramp가 아래 layer까지 합친 높이로 계산한다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Combined Layers Operation",
                   Help = "Use the combined result of the underlying layers as input to the "
                          "operation. When not checked, it will use only the data in the "
                          "currently selected layer as input.")
    bool combinesLayers = true;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Flatten Mode",
                   Help = "Whether to flatten by lowering, raising, both or terracing.")
    TerrainFlattenMode flattenMode = TerrainFlattenMode::Both;

    // 처음 누른 자리의 기울기를 따른다. usesFlattenHeight면 듣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Use Slope Flatten",
                   Help = "Flattens to the angle of the clicked point, instead of horizontal.")
    bool followsSlope = false;

    // 적용할 때마다 기준 높이를 다시 읽는다. usesFlattenHeight면 듣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Pick Value Per Apply",
                   Help = "Constantly picks new values to flatten towards when dragging around, "
                          "instead of only using the first clicked point.")
    bool picksEachTime = false;

    // 누른 자리 대신 flattenHeight(World Z, cm)에 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", InlineToggle,
                   DisplayName = "Use Flatten Target",
                   Help = "Enable to flatten towards a target height.")
    bool usesFlattenHeight = false;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Flatten Target",
                   EnableIf = "usesFlattenHeight", SliderMin = -32768, SliderMax = 32768,
                   Units = "Centimeters", Help = "Target height to flatten towards.")
    float flattenHeight = 0.0f;

    // 목표 높이를 격자로 보인다. 편집 화면만 쓰고 계산은 보지 않는다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Tool Settings", DisplayName = "Show Preview Grid",
                   EnableIf = "usesFlattenHeight", NoInlineToggle,
                   Help = "Whether to show the preview grid for the flatten target height.")
    bool showsFlattenPreview = true;

    // 계단 사이의 World 높이(cm)와 모서리를 둥글리는 정도다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Tool Settings", DisplayName = "Terrace Interval",
                   SliderMin = 1, SliderMax = 32768, Units = "Centimeters",
                   Help = "Height of the terrace intervals, for the terrace flatten mode.")
    float terraceInterval = 1.0f;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Tool Settings", DisplayName = "Terrace Smoothing",
                   SliderMin = 0.0001, SliderMax = 1,
                   Help = "Smoothing value for the terrace flatten mode.")
    float terraceSmoothness = 0.0001f;

    // Smooth가 평균하는 둘레의 정점 수다. smoothsDetail이면 대신 detailScale로 고주파를 없앤다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Filter Kernel Radius", Min = 1,
                   Max = 31, SliderMin = 1, SliderMax = 7,
                   Help = "The radius smoothing is performed over. Higher values smooth out bigger "
                          "details, lower values only smooth out smaller details.")
    int32 smoothRadius = 4;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", InlineToggle,
                   DisplayName = "Use Detail Smooth",
                   Help = "If checked, performs a detail preserving smooth using the specified "
                          "detail smoothing value.")
    bool smoothsDetail = false;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Detail Smooth",
                   EnableIf = "smoothsDetail", Min = 0, Max = 0.99,
                   Help = "Larger detail smoothing values remove more details, while smaller "
                          "values preserve more details.")
    float detailScale = 0.3f;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Noise Mode",
                   Help = "Whether to apply noise that raises, lowers, or both.")
    TerrainNoiseMode noiseMode = TerrainNoiseMode::Both;

    // 무늬 하나의 정점 수다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Noise Scale", Min = 1,
                   Max = 512, SliderMin = 1.1, SliderMax = 256,
                   Help = "The size of the noise pattern, in vertices.")
    float noiseScale = 128.0f;

    // Erosion: 이웃과의 낙차가 이보다 커야 깎인다(16 bit 높이 단위).
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Threshold", Min = 0, Max = 256,
                   SliderMin = 0, SliderMax = 128,
                   Help = "The minimum height difference necessary for the erosion effects to be "
                          "applied. Smaller values will result in more erosion being applied.")
    int32 erosionThreshold = 64;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Iterations", Min = 1, Max = 300,
                   SliderMin = 1, SliderMax = 150,
                   Help = "Number of erosion iterations, more means more erosion but is slower.")
    int32 erosionIterations = 28;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Noise Mode",
                   Help = "Whether to erode by lowering, raising, or both.")
    TerrainNoiseMode erosionNoiseMode = TerrainNoiseMode::Subtract;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Noise Scale", Min = 1,
                   Max = 512, SliderMin = 1.1, SliderMax = 256,
                   Help = "The size of the noise pattern, in vertices.")
    float erosionNoiseScale = 60.0f;

    // 칠 layer의 단단함(TerrainLayerInfo::hardness)만큼 덜 깎는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Use Layer Hardness",
                   Help = "Whether the erosion tool should take into account the paint layer's "
                          "hardness parameter (a hardness of 0 means the layer is fully affected "
                          "by erosion, while 1 means fully unaffected).")
    bool usesLayerHardness = false;

    // Hydro Erosion: 비의 양(16 bit 높이 단위)이다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Rain Amount", Min = 1,
                   Max = 512, SliderMin = 1, SliderMax = 256,
                   Help = "The amount of rain to apply to the surface. Larger values will result "
                          "in more erosion.")
    int32 rainAmount = 128;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Sediment Capacity", Min = 0.1,
                   Max = 1,
                   Help = "The amount of sediment that the water can carry. Larger values will "
                          "result in more erosion.")
    float sedimentCapacity = 0.3f;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Iterations", Min = 1, Max = 300,
                   SliderMin = 1, SliderMax = 150,
                   Help = "Number of erosion iterations, more means more erosion but is slower.")
    int32 hydroIterations = 75;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Initial Rain Distribution",
                   Help = "Selects how rain is distributed over the brush area for hydro erosion.")
    TerrainRainMode rainMode = TerrainRainMode::Scattered;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Rain Distribution Scale",
                   Min = 1, Max = 512, SliderMin = 1.1, SliderMax = 256,
                   Help = "The size of the noise filter for applying initial rain to the surface.")
    float rainScale = 60.0f;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", InlineToggle,
                   DisplayName = "Use Detail Smooth",
                   Help = "If checked, performs a detail-preserving smooth to the erosion effect "
                          "using the specified detail smoothing value.")
    bool smoothsHydro = true;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Detail Smooth",
                   EnableIf = "smoothsHydro", Min = 0, Max = 0.99,
                   Help = "Larger detail smoothing values remove more details, while smaller "
                          "values preserve more details.")
    float hydroDetailScale = 0.01f;

    // Ramp: 경사로의 폭(cm)과, 폭 가운데 옆으로 낮아지는 부분의 비율이다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Ramp Width", Min = 1,
                   SliderMin = 1, SliderMax = 8192, SliderExponent = 3, Units = "Centimeters",
                   Help = "Width of the ramp.")
    float rampWidth = 2000.0f;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Side Falloff", Min = 0, Max = 1,
                   Help = "Falloff on the side of the ramp.")
    float rampSideFalloff = 0.4f;

    // 붓의 바깥 반경(cm)이다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Brush Size", Min = 1,
                   Max = 65536, SliderMin = 1, SliderMax = 8192, SliderExponent = 3,
                   Units = "Centimeters",
                   Help = "Radius of the sculpt brush. The maximum slider and input values can be "
                          "set in the Terrain project settings.")
    float brushRadius = 2048.0f;

    // 반경 가운데 줄어드는 바깥 부분의 비율이다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Brush Falloff", Min = 0,
                   Max = 1,
                   Help = "The falloff at the edge of the brush, as a fraction of the brush's "
                          "size. 0 = no falloff, 1 = all falloff.")
    float brushFalloff = 0.5f;

    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Brush Falloff Type",
                   Help = "The shape of the falloff at the edge of the brush.")
    TerrainBrushShape brushShape = TerrainBrushShape::Smooth;

    // Sculpt가 평균 평면을 채운다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Use Clay Brush",
                   Help = "Fills the terrain up to a plane, like adding clay.")
    bool usesClay = false;

    // 선택 영역의 mask를 붓에 곱한다. invertsRegion이면 고른 곳을 뺀 나머지에 듣는다.
    ROCKS_PROPERTY(Edit, Category = "Select Mask", DisplayName = "Use Region as Mask",
                   Help = "Uses the selected region as a mask for other tools.")
    bool usesRegion = true;

    ROCKS_PROPERTY(Edit, Category = "Select Mask", DisplayName = "Negative Mask",
                   Help = "If enabled, protects the selected region from changes. If disabled, "
                          "only allows changes in the selected region.")
    bool invertsRegion = true;

    // 모든 실수가 유한하고, 반경과 경사로의 폭이 0보다 크고, 감쇠가 0–1이고, 잡음의 크기가 1
    // 이상인지다.
    bool IsValid() const noexcept;

    // 범위를 자른 값이다. 유한하지 않은 값은 그대로 둔다(IsValid가 거른다).
    TerrainSculptValues Clamped() const noexcept;

    friend bool operator==(const TerrainSculptValues&,
                           const TerrainSculptValues&) noexcept = default;
};

} // namespace rocks
