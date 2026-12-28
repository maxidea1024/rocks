#include "ShellTryoutPreferences.h"

#include <Config/ConfigContext.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>

namespace rocks::editor {

namespace {

// 설정 필드의 사용자 층 경로다(TryoutPlaySettings의 Settings 지정자와 같다).
constexpr StringView TryoutPlayModeTarget = "Editor.Tryout.lastPlayMode";
constexpr StringView TryoutPlayersTarget = "Editor.Tryout.numberOfPlayers";
constexpr StringView TryoutWindowWidthTarget = "Editor.Tryout.newWindowWidth";
constexpr StringView TryoutWindowHeightTarget = "Editor.Tryout.newWindowHeight";
constexpr StringView TryoutWindowXTarget = "Editor.Tryout.newWindowPosition.x";
constexpr StringView TryoutWindowYTarget = "Editor.Tryout.newWindowPosition.y";
// 32비트 정수의 십진 표기가 들어가는 크기다.
constexpr usize TryoutNumberBytes = 16;

// 정수의 십진 표기다(할당 없음).
struct TryoutNumberText {
    explicit TryoutNumberText(int32 value) noexcept {
        (void)text.TryAppendFormat("{}", value);
    }

    char storage[TryoutNumberBytes]{};
    FixedStringBuilder text{Span<char>(storage)};
};

StringView PlayModeName(TryoutPlayMode mode) noexcept {
    return mode == TryoutPlayMode::NewWindow ? StringView("NewWindow")
                                             : StringView("SelectedViewport");
}

} // namespace

void ShellTryoutPreferences::Attach(config::ConfigContext& settings,
                                    platform::FileSystem& files) noexcept {
    (void)writer_.Attach(settings, files, GeneratedType<TryoutPlaySettings>::Id());
}

TryoutPlaySettings ShellTryoutPreferences::Read() const noexcept {
    const void* found = settings_ != nullptr
                            ? settings_->FindSettings(GeneratedType<TryoutPlaySettings>::Id())
                            : nullptr;
    TryoutPlaySettings values =
        found != nullptr ? *static_cast<const TryoutPlaySettings*>(found) : TryoutPlaySettings{};
    if (mode_) {
        values.lastPlayMode = *mode_;
    }

    if (players_) {
        values.numberOfPlayers = *players_;
    }

    // 손으로 고친 설정 파일은 범위를 벗어날 수 있다.
    values.numberOfPlayers = math::Clamp(values.numberOfPlayers, 1, TryoutMaxPlayers);
    if (window_) {
        values.newWindowWidth = window_->size.x;
        values.newWindowHeight = window_->size.y;
        values.newWindowPosition = window_->position;
    }

    return values;
}

void ShellTryoutPreferences::SetPlayMode(TryoutPlayMode mode) noexcept {
    if (Read().lastPlayMode == mode) {
        return;
    }

    if (writer_.IsAttached()) {
        (void)writer_.Write(TryoutPlayModeTarget, PlayModeName(mode));
    }

    // 파일에 적지 못해도 문맥의 값은 바뀌었을 수 있다. 그때 따로 쥐면 뒤의 설정 창 편집이 가려진다.
    mode_ = {};
    if (Read().lastPlayMode != mode) {
        mode_ = mode;
    }
}

void ShellTryoutPreferences::SetNumberOfPlayers(int32 count) noexcept {
    const int32 players = math::Clamp(count, 1, TryoutMaxPlayers);
    if (Read().numberOfPlayers == players) {
        return;
    }

    if (writer_.IsAttached()) {
        const TryoutNumberText text(players);
        (void)writer_.Write(TryoutPlayersTarget, text.text.View());
    }

    players_ = {};
    if (Read().numberOfPlayers != players) {
        players_ = players;
    }
}

void ShellTryoutPreferences::StoreWindow(const TryoutWindowPlacement& placement) noexcept {
    const TryoutPlaySettings now = Read();
    if (now.centerNewWindow || placement.size.x <= 0 || placement.size.y <= 0) {
        return;
    }

    if (now.newWindowWidth == placement.size.x && now.newWindowHeight == placement.size.y &&
        now.newWindowPosition == placement.position) {
        return;
    }

    if (writer_.IsAttached()) {
        const TryoutNumberText width(placement.size.x);
        const TryoutNumberText height(placement.size.y);
        const TryoutNumberText x(placement.position.x);
        const TryoutNumberText y(placement.position.y);
        const UserSettingValue values[] = {{TryoutWindowWidthTarget, width.text.View()},
                                           {TryoutWindowHeightTarget, height.text.View()},
                                           {TryoutWindowXTarget, x.text.View()},
                                           {TryoutWindowYTarget, y.text.View()}};
        (void)writer_.Write(Span<const UserSettingValue>(values));
    }

    window_ = {};
    const TryoutPlaySettings stored = Read();
    if (stored.newWindowWidth != placement.size.x || stored.newWindowHeight != placement.size.y ||
        !(stored.newWindowPosition == placement.position)) {
        window_ = placement;
    }
}

} // namespace rocks::editor
