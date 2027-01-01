#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <TextLayout/GlyphGeometry.h>

// face 하나의 거리장 래스터 설정과 기기 정책이다(Docs/Design/Font 4.2·6.5절, Docs/Design/UiToolkit
// 49.2절 UO1b1 — UE UFontFace 거리장 필드·FFontFacePlatformRasterizationOverrides·
// UpdateDeviceRasterizationSettings). 설정은 FontFaceDesc가 들고(FT3 FontFace 자산이 채운다),
// 정책은 호스트가 CVar(ui.font.distance_field_*)에서 읽어 글자 경로에 넘긴다.
//
// 사용 예:
//   text::FontDistanceFieldSettings settings;
//   settings.enabled = true;
//   const text::FontFaceRaster raster = text::ResolveFontFaceRaster(
//       settings, {.enabled = true, .mode = text::FontRasterMode::Msdf, .level = 2});
//   // raster.mode == Msdf, raster.distanceFieldPpem == 40
namespace rocks::text {

// ppem 표 값의 범위다(UE ClampMin 8·ClampMax 256).
inline constexpr uint32 MinFontDistanceFieldPpem = 8;
inline constexpr uint32 MaxFontDistanceFieldPpem = 256;

// 해상도 등급이다(UE UI.SlateSDFText.ResolutionLevel — 1 이하 low, 3 이상 high, 나머지 medium).
inline constexpr int32 LowFontDistanceFieldLevel = 1;
inline constexpr int32 DefaultFontDistanceFieldLevel = 2;
inline constexpr int32 HighFontDistanceFieldLevel = 3;

// 등급별 거리장 해상도(em당 화소)다.
struct FontDistanceFieldPpem {
    uint32 low = 0;
    uint32 medium = 0;
    uint32 high = 0;

    friend constexpr bool operator==(const FontDistanceFieldPpem&,
                                     const FontDistanceFieldPpem&) noexcept = default;
};

// 기기 모드를 이 face에서 바꿔 쓰는 표다(UE FFontFacePlatformRasterizationOverrides).
struct FontRasterModeOverride {
    FontRasterMode msdf = FontRasterMode::Msdf;
    FontRasterMode sdf = FontRasterMode::Sdf;
    FontRasterMode sdfApproximation = FontRasterMode::SdfApproximation;

    friend constexpr bool operator==(const FontRasterModeOverride&,
                                     const FontRasterModeOverride&) noexcept = default;
};

// face 하나의 최종 래스터 방식이다(GlyphKey::mode·distanceFieldPpem에 넣는다).
struct FontFaceRaster {
    FontRasterMode mode = FontRasterMode::Bitmap;
    // Bitmap이면 0이다.
    uint32 distanceFieldPpem = 0;

    friend constexpr bool operator==(const FontFaceRaster&,
                                     const FontFaceRaster&) noexcept = default;
};

// face의 거리장 설정이다(글꼴 설계 4.2절 FontDistanceFieldSettings — 기본값은 UE UFontFace).
struct FontDistanceFieldSettings {
    // 거짓이면 이 face는 늘 비트맵이다(UE bEnableDistanceFieldRendering).
    bool enabled = false;
    // 한 채널 거리장(Sdf·SdfApproximation) 해상도다(UE Min/Mid/MaxDistanceFieldPpem).
    FontDistanceFieldPpem sdfPpem{32, 48, 64};
    // MTSDF 해상도다(UE Min/Mid/MaxMultiDistanceFieldPpem).
    FontDistanceFieldPpem msdfPpem{32, 40, 56};
    // 참이면 기기 모드를 modeOverride 표로 바꾼다(UE PlatformRasterizationModeOverrides 있음).
    bool overrideModes = false;
    FontRasterModeOverride modeOverride{};
    // 참이면 기기 정책과 위의 값을 보지 않고 fixedRaster로만 그린다(글꼴 설계 17.9절 — 글꼴
    // 편집기가 방식과 해상도를 나란히 비교한다). 에셋에는 저장하지 않는다.
    bool isFixed = false;
    FontFaceRaster fixedRaster{};

    friend constexpr bool operator==(const FontDistanceFieldSettings&,
                                     const FontDistanceFieldSettings&) noexcept = default;
};

// 기기 정책이다(ui.font.distance_field_enable·_mode·_level — UE UI.SlateSDFText.Enable·
// RasterizationMode·ResolutionLevel).
struct FontRasterPolicy {
    bool enabled = true;
    FontRasterMode mode = FontRasterMode::Bitmap;
    int32 level = DefaultFontDistanceFieldLevel;

    friend constexpr bool operator==(const FontRasterPolicy&,
                                     const FontRasterPolicy&) noexcept = default;
};

// 설정이 쓸 수 있는 값인지다(ppem이 8–256, 재정의 표가 아는 모드). enabled가 거짓이어도 본다(저장
// 값 검사 — 꺼진 설정도 켜는 순간 쓰인다). isFixed면 fixedRaster도 본다: 아는 모드이고, ppem은
// Bitmap이면 0, 아니면 8–256이다.
ROCKS_TEXTLAYOUT_API bool
IsValidFontDistanceFieldSettings(const FontDistanceFieldSettings& settings) noexcept;

// face 설정과 기기 정책으로 최종 방식을 정한다(UE UFontFace::UpdateDeviceRasterizationSettings).
// isFixed면 정책과 enabled를 보지 않고 fixedRaster다. 아래는 그 밖의 규칙이다.
// face 설정이 꺼졌거나 정책이 꺼졌거나 정책 모드가 Bitmap이면 Bitmap이다. 아니면 정책 모드를
// (overrideModes면 재정의 표로 바꿔) 쓰고, ppem은 최종 모드가 Msdf면 msdfPpem, 아니면 sdfPpem에서
// level로 고른다. 재정의가 Bitmap이면 Bitmap이다. 잘못된 설정(IsValidFontDistanceFieldSettings
// 거짓)은 Bitmap이다(검사는 조합 글꼴을 만들 때 한다).
ROCKS_TEXTLAYOUT_API FontFaceRaster ResolveFontFaceRaster(const FontDistanceFieldSettings& settings,
                                                          const FontRasterPolicy& policy) noexcept;

// 모드 이름 표다(UE EFontRasterizationMode 이름 — 값 0부터 차례). enum CVar
// (ui.font.distance_field_mode)가 ADL로 찾는다(Docs/Design/CVarSystem/README.ko.md 4.4절 — 이름
// 입력은 대소문자를 무시하고 모르는 이름은 쓰기 때 거절된다).
constexpr Span<const StringView> CVarEnumNames(FontRasterMode) noexcept {
    static constexpr StringView Names[] = {"Bitmap", "Msdf", "Sdf", "SdfApproximation"};
    return Names;
}

// 모드의 이름이다(모르는 값은 "Unknown").
ROCKS_TEXTLAYOUT_API StringView FontRasterModeName(FontRasterMode mode) noexcept;

} // namespace rocks::text
