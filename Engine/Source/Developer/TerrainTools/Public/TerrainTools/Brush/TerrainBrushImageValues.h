#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>
#include <TerrainTools/Brush/TerrainImageChannel.h>

namespace rocks {

// Alpha와 Pattern 붓이 그림을 놓는 설정이다(Docs/Design/Terrain 8.9.4절 — 기본값과 범위는 UE
// ULandscapeEditorObject의 Alpha/Pattern Brush 묶음). 에디터의 도구 설정(TerrainToolSettings)과
// 사용자 설정이 필드로 갖고, 높이를 고치는 도구와 칠하는 도구가 함께 쓴다.
//
// 사용 예:
//   TerrainStrokeBrush brush;
//   brush.kind = TerrainBrushKind::Pattern;
//   brush.image = image;
//   brush.imageValues.scale = 0.25f;   // 정점 하나에 texel 넷
ROCKS_STRUCT()
struct ROCKS_TERRAINTOOLS_API TerrainBrushImageValues {
    ROCKS_GENERATED_BODY()

    static constexpr float MinScale = 0.005f;
    static constexpr float MaxScale = 5.0f;
    static constexpr float MaxRotation = 360.0f;
    static constexpr float MinRepeatSize = 1.0f;

    // 텍스처에 이 channel이 없으면 Red를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Texture Channel",
                   Help = "Channel of the brush texture to use.")
    TerrainImageChannel channel = TerrainImageChannel::Red;

    // Alpha 붓이 rotation 대신 끄는 방향으로 돈다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Auto-Rotate",
                   Help = "Rotate the brush to follow the pointer.")
    bool followsStroke = true;

    // Pattern 붓이 그림을 지형의 정점 대신 World의 자리와 크기로 깐다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Use World-Space",
                   Help = "Tile the pattern in world space. This only takes scale and position "
                          "into account, not rotation.")
    bool usesWorldSpace = false;

    // texel 하나의 정점 수다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Texture Scale", Min = 0.005,
                   Max = 5, SliderExponent = 3,
                   Help = "Scale of the brush texture. A scale of 1 maps the brush texture to the "
                          "terrain at a size of 1 pixel per vertex.")
    float scale = 0.5f;

    // 그림을 돌리는 각도다. World 자리의 Pattern은 worldRotation을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Texture Rotation", Min = -360,
                   Max = 360, SliderMin = -180, SliderMax = 180, Units = "Degrees",
                   Help = "Rotates the brush texture.")
    float rotation = 0.0f;

    // 그림 크기에 대한 비율이다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Texture Pan U", Min = 0,
                   Max = 1, Help = "Horizontally offsets the brush texture.")
    float panU = 0.5f;

    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Texture Pan V", Min = 0,
                   Max = 1, Help = "Vertically offsets the brush texture.")
    float panV = 0.5f;

    // 그림의 원점이 놓이는 World XY(cm)다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Origin", Units = "Centimeters",
                   Help = "World-space origin of the tiled brush texture.")
    Vec2d origin;

    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Rotation", Min = -360,
                   Max = 360, SliderMin = -180, SliderMax = 180, Units = "Degrees",
                   Help = "Rotation of the tiled brush texture around its origin.")
    float worldRotation = 0.0f;

    // 원점에 그림의 모서리 대신 가운데를 둔다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Center Texture on Origin",
                   Help = "If enabled, the texture is centered on the origin. If disabled, the "
                          "corner of the texture is at the origin.")
    bool centersOnOrigin = false;

    // 그림의 세로가 덮는 길이(cm)다. 가로는 그림의 비율을 따른다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Repeat Size", Min = 1,
                   SliderMin = 1, SliderMax = 25600, Units = "Centimeters",
                   Help = "The distance after which the brush texture repeats.")
    float repeatSize = 3200.0f;

    // 모든 실수가 유한하고 scale과 repeatSize가 0보다 큰지다.
    bool IsValid() const noexcept;

    // 범위를 자른 값이다. 유한하지 않은 값은 그대로 둔다(IsValid가 거른다).
    TerrainBrushImageValues Clamped() const noexcept;

    friend bool operator==(const TerrainBrushImageValues&,
                           const TerrainBrushImageValues&) noexcept = default;
};

} // namespace rocks
