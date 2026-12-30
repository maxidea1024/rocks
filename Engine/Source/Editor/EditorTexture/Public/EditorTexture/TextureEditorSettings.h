#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 텍스처를 viewport에 맞추는 방식이다(UE ETextureEditorZoomMode).
ROCKS_ENUM()
enum class TextureViewFit : uint8 {
    // 고른 배율로 보인다. 설정에 저장되면 다음 편집기는 100%로 연다.
    Custom ROCKS_ENUMERATOR(DisplayName = "Specific Zoom Level") = 0,
    // 다 보이게 줄인다. 작은 텍스처는 키우지 않는다.
    ScaleToFit ROCKS_ENUMERATOR(DisplayName = "Scale To Fit") = 1,
    // viewport를 채우게 줄이거나 키운다(비율은 지킨다).
    ScaleToFill ROCKS_ENUMERATOR(DisplayName = "Scale To Fill") = 2
};

// 텍스처 뒤의 배경이다(UE ETextureEditorBackgrounds).
ROCKS_ENUM()
enum class TextureViewBackground : uint8 {
    SolidColor ROCKS_ENUMERATOR(DisplayName = "Solid Color") = 0,
    // 텍스처 자리만 바둑판이고 밖은 배경색이다.
    Checkered ROCKS_ENUMERATOR(DisplayName = "Checkered") = 1,
    // viewport 전체가 바둑판이다.
    CheckeredFill ROCKS_ENUMERATOR(DisplayName = "Checkered (Fill)") = 2
};

// 확대했을 때 texel을 읽는 방식이다(UE ETextureEditorSampling).
ROCKS_ENUM()
enum class TextureViewSampling : uint8 {
    // 이웃 texel과 섞는다.
    Default ROCKS_ENUMERATOR(DisplayName = "Default Sampling") = 0,
    // 가장 가까운 texel을 읽는다 — texel이 네모로 보인다.
    NearestPoint ROCKS_ENUMERATOR(DisplayName = "Nearest-Point Sampling") = 1
};

// 바둑판 칸 크기(논리 픽셀)의 기본값과 범위다(UE CheckerSize).
inline constexpr int32 TextureCheckerDefaultSize = 16;
inline constexpr int32 TextureCheckerMinSize = 2;
inline constexpr int32 TextureCheckerMaxSize = 4096;

// 텍스처 편집기 사용자 설정이다(Docs/Design/TextureEditor.ko.md 3장 5 — UE UTextureEditorSettings).
// Editor branch의 설정 struct라 Editor Preferences의 Texture Editor 절에 서고, View 메뉴에서 바꾼
// 값도 사용자 층에 저장된다. 열려 있는 편집기 모두와 다음에 여는 편집기가 쓴다. 채널·mip·노출·층은
// 창마다라 여기 없다. EditorTexture 모듈이 등록한다.
//
// 사용 예:
//   const TextureEditorSettings* settings = config.Find<TextureEditorSettings>();
//   const bool nearest = settings->sampling == TextureViewSampling::NearestPoint;
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "TextureEditor"), DisplayName = "Texture Editor",
             Help = "How the texture editor displays textures.")
struct TextureEditorSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, UserConfig, Category = "View", DisplayName = "Zoom Mode",
                   Help = "How a texture is sized when its editor opens.")
    TextureViewFit fit = TextureViewFit::ScaleToFit;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "View", DisplayName = "Sampling Mode",
                   Help = "How texels are read when the texture is magnified.")
    TextureViewSampling sampling = TextureViewSampling::Default;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Background", DisplayName = "Background",
                   Help = "What is drawn behind the texture.")
    TextureViewBackground background = TextureViewBackground::Checkered;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Background", DisplayName = "Background Color")
    Color backgroundColor{0x24, 0x24, 0x24, 0xff};
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Background", DisplayName = "Checker Color One")
    Color checkerColorOne{128, 128, 128, 255};
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Background", DisplayName = "Checker Color Two")
    Color checkerColorTwo{64, 64, 64, 255};
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Background", DisplayName = "Checker Size", Min = 2,
                   Max = 4096, Help = "The width of one checker square, in pixels.")
    int32 checkerSize = TextureCheckerDefaultSize;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Texture Border", DisplayName = "Draw Border",
                   Help = "Draw a line around the texture.")
    bool drawBorder = true;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Texture Border", DisplayName = "Border Color")
    Color borderColor{255, 255, 255, 255};
};

} // namespace rocks::editor
