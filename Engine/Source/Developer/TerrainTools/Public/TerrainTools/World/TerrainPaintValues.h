#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <TerrainTools/Paint/TerrainExclusivePaintMode.h>
#include <TerrainTools/Paint/TerrainPaintingRestriction.h>
#include <TerrainTools/World/TerrainSculptValues.h>

namespace rocks {

// 칠하기 도구들이 Sculpt와 따로 갖는 설정 값이다(Docs/Design/Terrain 8.10.2절 — 기본값과 범위는 UE
// ULandscapeEditorObject). 잡음, 평균 반경, Flatten 방식, 붓 모양, 선택 영역은
// TerrainSculptValues를 함께 쓴다.
//
// 사용 예:
//   TerrainPaintValues paint;
//   paint.brushRadius = 1000.0f;
//   auto changed = stroke.Apply(world, shared, paint, brush, positions, sink);
ROCKS_STRUCT()
struct ROCKS_TERRAINTOOLS_API TerrainPaintValues {
    ROCKS_GENERATED_BODY()

    static constexpr float MaxTargetValue = 10.0f;

    // 도구 세기다. 칠할 때는 프로젝트 설정 TerrainSettings::paintStrengthGamma만큼 거듭제곱한다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Tool Strength", Min = 0,
                   Max = 10, SliderMin = 0, SliderMax = 1,
                   Help = "Strength of the tool. If you're using a pen with pressure-sensing, the "
                          "pressure used affects the strength of the tool.")
    float strength = 0.3f;

    // 한없이 올리는 대신 targetValue에 맞춘다. 지울 때는 듣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", InlineToggle, DisplayName = "Use Target Value",
                   Help = "Enable to make tools blend towards a target value.")
    bool usesTargetValue = false;

    // 목표 weight다. 1이 255다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Use Target Value",
                   EnableIf = "usesTargetValue", Min = 0, Max = 10, SliderMin = 0, SliderMax = 1,
                   Help = "Enable to make tools blend towards a target value.")
    float targetValue = 1.0f;

    // 붓의 바깥 반경(cm)이다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Brush Size", Min = 1,
                   Max = 65536, SliderMin = 1, SliderMax = 8192, SliderExponent = 3,
                   Units = "Centimeters",
                   Help = "Radius of the paint brush. The maximum slider and input values can be "
                          "set in the Terrain project settings.")
    float brushRadius = 2048.0f;

    // 반경 가운데 줄어드는 바깥 부분의 비율이다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Brush Falloff", Min = 0,
                   Max = 1,
                   Help = "The falloff at the edge of the brush, as a fraction of the brush's "
                          "size. 0 = no falloff, 1 = all falloff.")
    float brushFalloff = 0.5f;

    ROCKS_PROPERTY(Edit, Category = "Target Layers", DisplayName = "Painting Restriction",
                   Help = "Limits painting to only the components that already have the selected "
                          "layer, or to the components that allow it.")
    TerrainPaintingRestriction restriction = TerrainPaintingRestriction::None;

    ROCKS_PROPERTY(Edit, Category = "Target Layers", DisplayName = "Exclusive Paint Mode",
                   Help = "When painting a layer that blends with others, determines whether the "
                          "other layers of its blend group are lowered at the same time.")
    TerrainExclusivePaintMode exclusiveMode = TerrainExclusivePaintMode::RequiresNoCtrl;

    // 모든 실수가 유한하고, 세기와 목표 값이 0 이상이고, 반경이 0보다 크고, 감쇠가 0–1인지다.
    bool IsValid() const noexcept;

    // 범위를 자른 값이다. 유한하지 않은 값은 그대로 둔다(IsValid가 거른다).
    TerrainPaintValues Clamped() const noexcept;

    // shared의 세기와 붓 크기, 감쇠를 이 값으로 바꾼 것이다. 붓을 그리고 계산하는 쪽이 두 도구
    // 모드를 같은 길로 다룬다.
    // 예: auto made = stroke.Evaluate(world, guid, paint.BrushValues(shared), brush, positions,
    // true);
    TerrainSculptValues BrushValues(const TerrainSculptValues& shared) const noexcept;

    // 같은 섞기 묶음의 다른 layer를 내리는 때인지다. isCtrlDown은 그때 Ctrl을 누르고 있는지다.
    bool IsExclusive(bool isCtrlDown) const noexcept;

    friend bool operator==(const TerrainPaintValues&, const TerrainPaintValues&) noexcept = default;
};

} // namespace rocks
