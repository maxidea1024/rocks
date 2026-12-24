#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// 천 칠하기의 사용자 설정이다(Docs/Design/MeshEditor 14.6절 3 — UE UClothPainterSettings·
// UPaintBrushSettings·도구별 설정 객체를 하나로 모은 것). Editor branch의 설정 struct라 Editor
// Preferences에도 "Cloth Paint" 절로 서고 바꾼 값은 사용자 층에 저장된다. EditorMesh 모듈이
// 등록한다. 고치는 전용 화면은 스킨 메시 편집기 Clothing 탭의 칠하기 설정이고, 거기서는 고른
// 도구의 Tool Settings만 보인다. 범위와 기본값은 UE와 같다.
//
// 사용 예(칠하기가 지금 값을 읽는다):
//   const auto* paint = static_cast<const ClothPaintSettings*>(
//       config.FindSettings(GeneratedType<ClothPaintSettings>::Id()));
//   const float radius = paint != nullptr ? paint->radius : ClothPaintSettings{}.radius;
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "ClothPaint"), DisplayName = "Cloth Paint",
             Help = "Brush, tools and mask view of cloth painting in the skeletal mesh editor.")
struct ClothPaintSettings {
    ROCKS_GENERATED_BODY()

    // 마스크 값을 색으로 옮기는 범위다(ClothPaintViewRange).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "View", DisplayName = "View Min", Min = 0,
                   Max = 100000, EnableIf = "!autoViewRange",
                   Help = "The mask value that is shown as black.")
    float viewMin = 0.0f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "View", DisplayName = "View Max", Min = 0,
                   Max = 100000, EnableIf = "!autoViewRange",
                   Help = "The mask value that is shown as white.")
    float viewMax = 100.0f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "View", DisplayName = "Auto View Range",
                   Help = "Take the view range from the values of the selected mask.")
    bool autoViewRange = false;
    // 색을 입힌 시뮬레이션 메시의 모양이다.
    ROCKS_PROPERTY(Edit, UserConfig, Advanced, Category = "View", DisplayName = "Flip Normal",
                   Help = "Flip the normals of the mesh preview.")
    bool flipNormal = false;
    ROCKS_PROPERTY(Edit, UserConfig, Advanced, Category = "View", DisplayName = "Cull Backface",
                   Help = "Hide the back-facing triangles of the mesh preview.")
    bool cullBackface = false;
    ROCKS_PROPERTY(Edit, UserConfig, Advanced, Category = "View", DisplayName = "Opacity", Min = 0,
                   Max = 1, Help = "Opacity of the mesh preview.")
    float opacity = 1.0f;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Visualization",
                   DisplayName = "Vertex Preview Size", Min = 0, SliderMin = 0, SliderMax = 10,
                   Help = "Size of the vertex points that are drawn while painting.")
    float vertexPreviewSize = 3.0f;

    // Brush 도구다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Tool Settings", DisplayName = "Paint Value",
                   Min = 0, Max = 100000, SliderMin = 0, SliderMax = 100,
                   Help = "Brush tool: the value to paint onto the mask.")
    float paintValue = 100.0f;
    // Gradient 도구다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Tool Settings",
                   DisplayName = "Gradient Start Value", Min = 0, Max = 100000, SliderMin = 0,
                   SliderMax = 100, Help = "Gradient tool: the value at the start points.")
    float gradientStartValue = 0.0f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Tool Settings", DisplayName = "Gradient End Value",
                   Min = 0, Max = 100000, SliderMin = 0, SliderMax = 100,
                   Help = "Gradient tool: the value at the end points.")
    float gradientEndValue = 100.0f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Tool Settings", DisplayName = "Use Regular Brush",
                   Help = "Gradient tool: select the points with the brush instead of one by one.")
    bool gradientUsesBrush = false;
    // Smooth 도구다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Tool Settings", DisplayName = "Strength", Min = 0,
                   Max = 1, Help = "Smooth tool: strength of the smoothing effect.")
    float smoothStrength = 0.2f;
    // Fill 도구다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Tool Settings", DisplayName = "Threshold", Min = 0,
                   Max = 100000, SliderMin = 0, SliderMax = 100,
                   Help = "Fill tool: keep filling while the values are within this range of the "
                          "value under the cursor.")
    float fillThreshold = 0.0f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Tool Settings", DisplayName = "Fill Value",
                   Min = 0, Max = 100000, SliderMin = 0, SliderMax = 100,
                   Help = "Fill tool: the value to fill with.")
    float fillValue = 100.0f;

    // 브러시 크기다(cm).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Brush", DisplayName = "Radius", Min = 0.01,
                   Max = 250000, SliderMin = 0.01, SliderMax = 2048, Help = "Radius of the brush.")
    float radius = 128.0f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Brush", DisplayName = "Strength", Min = 0, Max = 1,
                   Help = "Strength of the brush.")
    float strength = 0.5f;
    // 세기가 줄지 않는 안쪽 원의 비율이다(14.3절 4 — 1이면 가장자리까지 같다).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Brush", DisplayName = "Falloff", Min = 0, Max = 1,
                   Help = "Amount of falloff to apply.")
    float falloff = 0.5f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Brush", DisplayName = "Enable Brush Flow",
                   Help = "Keep painting every frame while the mouse button is down.")
    bool enableFlow = true;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Brush", DisplayName = "Ignore Back-Facing",
                   Help = "Do not paint the triangles that face away from the camera.")
    bool ignoreBackFacing = false;
};

} // namespace rocks::editor
