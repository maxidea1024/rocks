#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 자막 화면 설정이다(UE USubtitlesSettings::SubtitleWidgetToUse —
// Docs/Design/AudioSystem 3.59.4절). Game branch의 SubtitleUi 절이고, SubtitleDisplaySubsystem이
// World를 시작할 때 읽는다. 실행 중에 바꾸려면 SubtitleDisplaySubsystem::SetWidget을 쓴다. 설정
// struct는 강한 참조를 담지 못해 Widget은 패키지 경로다(InputIconSettings와 같다).
//
// 사용 예(Game.json5):
//   { "SubtitleUi": { "widget": "/Game/UI/CinematicSubtitles" } }
ROCKS_STRUCT(Settings(Branch = "Game", Section = "SubtitleUi"), DisplayName = "Subtitles",
             Help = "The widget that draws subtitles in the game viewport.")
struct SubtitleUiSettings {
    ROCKS_GENERATED_BODY()

    explicit SubtitleUiSettings(Allocator& allocator) noexcept : widget(allocator) {
    }

    // SubtitleWidget을 컨트롤러로 쓰는 WidgetAsset 패키지 경로다(`/Game/...`). 비어 있으면 기본
    // 자막 화면을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Display", DisplayName = "Subtitle Widget",
                   Help = "Package path of the widget asset whose controller is a Subtitle Widget. "
                          "Empty uses the built-in subtitle layout.")
    String widget;
};

// 설정을 문맥에 등록한다(SubtitleUi 모듈의 RegisterSettings가 부른다 — 시험은 직접 부른다). 오류:
// 문맥 등록 오류(봉인 뒤·중복).
ROCKS_SUBTITLEUI_API Result<void>
RegisterSubtitleUiSettings(config::ConfigContext& context) noexcept;

// context의 설정 값이다. context가 null이거나 등록되지 않았으면 null이다(부르는 쪽은 기본값을
// 쓴다). 포인터는 다음 Sync 전까지 유효하다.
ROCKS_SUBTITLEUI_API const SubtitleUiSettings*
FindSubtitleUiSettings(const config::ConfigContext* context) noexcept;

} // namespace rocks
