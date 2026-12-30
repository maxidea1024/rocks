#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks {

class AssetManager;

namespace config {
class ConfigContext;
} // namespace config

// 용도별 엔진 글꼴 하나의 지정이다(UE UEngine의 TinyFontName 등).
ROCKS_STRUCT(DisplayName = "Engine Font", Help = "One engine font: the font asset, the typeface "
                                                 "in it and the size.")
struct EngineFontEntry {
    ROCKS_GENERATED_BODY()

    explicit EngineFontEntry(Allocator& allocator) noexcept : font(allocator), typeface(allocator) {
    }

    // 글꼴 에셋의 패키지 경로다(`/Game/...`). 비면 게임의 기본 글꼴이다(defaultFont).
    ROCKS_PROPERTY(Edit, Category = "Font", DisplayName = "Font",
                   Help = "Package path of the font asset. Empty uses the default font.")
    String font;
    // 글꼴 안의 typeface 이름이다(예: "Bold"). 비면 용도의 기본 이름이다(EngineFontKind).
    ROCKS_PROPERTY(Edit, Category = "Font", DisplayName = "Typeface",
                   Help = "Typeface name in the font, such as Bold. Empty uses the default of the "
                          "engine font.")
    String typeface;
    // 96 DPI 포인트 크기다(ui::FontStyle과 같은 단위). 0이면 용도의 기본 크기다.
    ROCKS_PROPERTY(Edit, Category = "Font", DisplayName = "Size", Min = 0.0,
                   Help = "Font size in points at 96 DPI. Zero uses the default of the engine "
                          "font.")
    float size = 0.0f;
};

// 게임의 기본 글꼴과 용도별 엔진 글꼴이다(UE `[SlateStyle] DefaultFontName`과 UEngine의 글꼴 설정 —
// Docs/Design/Font 15.5절). Game branch의 EngineFonts 절이고 UiWorld 모듈의 RegisterSettings가
// 등록한다. 설정 struct는 강한 참조를 담지 못해 글꼴은 패키지 경로다(InputIconSettings와 같다).
// 프로젝트의 글꼴은 다른 에셋이 가리키지 않을 수 있으므로 쿠킹 설정의 alwaysCook에 넣는다.
//
// 엔진을 시작할 때 읽는다. 바꾼 값은 다음 실행부터 쓴다.
//
// 사용 예(Game.json5):
//   { "EngineFonts": { "defaultFont": "/Game/UI/Fonts/Body",
//                      "subtitle": { "typeface": "Bold", "size": 24 } } }
ROCKS_STRUCT(Settings(Branch = "Game", Section = "EngineFonts"), DisplayName = "Engine Fonts",
             Help = "Default font of the game and the fonts of the engine text.")
struct EngineFontSettings {
    ROCKS_GENERATED_BODY()

    explicit EngineFontSettings(Allocator& allocator) noexcept
        : defaultFont(allocator), tiny(allocator), small(allocator), medium(allocator),
          large(allocator), subtitle(allocator), monospace(allocator), additional(allocator) {
    }

    // 글꼴을 고르지 않은 게임 글자의 글꼴이다. 비면 EngineFontPath(`/Engine/Fonts/Roboto`)다.
    ROCKS_PROPERTY(Edit, RestartRequired, Category = "Default", DisplayName = "Default Font",
                   Help = "Package path of the font of game text that picks no font. Empty uses "
                          "/Engine/Fonts/Roboto.")
    String defaultFont;
    // 용도별 글꼴이다(EngineFontKind).
    ROCKS_PROPERTY(Edit, RestartRequired, Category = "Engine Text", DisplayName = "Tiny Font")
    EngineFontEntry tiny;
    ROCKS_PROPERTY(Edit, RestartRequired, Category = "Engine Text", DisplayName = "Small Font",
                   Help = "Font of debug text. Debug text keeps its own size.")
    EngineFontEntry small;
    ROCKS_PROPERTY(Edit, RestartRequired, Category = "Engine Text", DisplayName = "Medium Font")
    EngineFontEntry medium;
    ROCKS_PROPERTY(Edit, RestartRequired, Category = "Engine Text", DisplayName = "Large Font")
    EngineFontEntry large;
    ROCKS_PROPERTY(Edit, RestartRequired, Category = "Engine Text", DisplayName = "Subtitle Font")
    EngineFontEntry subtitle;
    ROCKS_PROPERTY(Edit, RestartRequired, Category = "Engine Text", DisplayName = "Monospace Font")
    EngineFontEntry monospace;
    // 프로젝트가 번호로 쓰는 글꼴이다(UE AdditionalFonts). 빈 칸의 기본값은 Small과 같다.
    ROCKS_PROPERTY(Edit, RestartRequired, Category = "Engine Text",
                   DisplayName = "Additional Fonts",
                   Help = "More fonts that the project uses by index.")
    Array<EngineFontEntry> additional;
};

// 용도별 엔진 글꼴이다(UE UEngine::GetTinyFont 등). 지정하지 않은 칸의 기본값은 기본 글꼴의 Light
// 8(Tiny), Mono 10(Monospace), Regular 10(나머지)이다.
enum class EngineFontKind : uint8 {
    Tiny,
    Small,
    Medium,
    Large,
    Subtitle,
    Monospace
};

// EngineFontSettings를 설정 문맥에 등록한다(UiWorld 모듈의 RegisterSettings가 부른다 — 시험은 직접
// 부른다). 오류: 문맥 등록 오류(봉인 뒤 등·중복).
ROCKS_UIWORLD_API Result<void> RegisterEngineFontSettings(config::ConfigContext& context) noexcept;

// context의 EngineFontSettings 값이다. context가 null이거나 등록되지 않았으면 null이고, 아래
// 함수들은 null을 기본값으로 본다. 게임 스레드(문맥 소유 스레드). 포인터는 다음 Sync 전까지
// 유효하다.
ROCKS_UIWORLD_API const EngineFontSettings*
FindEngineFontSettings(const config::ConfigContext* context) noexcept;

// 게임의 기본 글꼴 에셋이다. defaultFont가 비었으면 EngineFontId다. 경로에 에셋이 없으면 경로를
// Warning으로 남기고 EngineFontId다(에셋의 타입은 보지 않는다 — 글꼴이 아니면 읽을 때 실패한다).
// assets의 소유 스레드에서 부른다.
ROCKS_UIWORLD_API AssetId DefaultGameFont(const EngineFontSettings* settings,
                                          const AssetManager& assets) noexcept;

// 용도에 맞는 글꼴 지정이다. 기본 글꼴을 쓰면 font 키가 비어 있다. 셰이퍼가 게임의 기본 글꼴로
// 그린다. 에셋이 없는 경로, 쓸 수 없는 typeface 이름, 음수 크기는 Warning을 남기고 그 칸만 기본값이
// 된다. 모르는 kind는 Fatal이다. 경로를 찾으므로 프레임마다 부르지 않고 화면을 만들 때 불러
// 간직한다. assets의 소유 스레드에서 부른다.
//
// 사용 예:
//   const auto* settings = FindEngineFontSettings(engine.Settings());
//   debugFont_ = EngineFontStyle(settings, EngineFontKind::Small, assets);
//   ...
//   (void)ui::ShowDebugTexts(world, viewport, shaper, debugFont_);
ROCKS_UIWORLD_API ui::FontStyle EngineFontStyle(const EngineFontSettings* settings,
                                                EngineFontKind kind,
                                                const AssetManager& assets) noexcept;

// 추가 글꼴 목록의 index번째 지정이다(UE UEngine::GetAdditionalFont). 나머지는 EngineFontStyle과
// 같다. 오류: 목록에 없는 번호는 NotFound(로그 없음).
ROCKS_UIWORLD_API Result<ui::FontStyle> AdditionalFontStyle(const EngineFontSettings* settings,
                                                            usize index,
                                                            const AssetManager& assets) noexcept;

} // namespace rocks
