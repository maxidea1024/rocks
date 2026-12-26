#pragma once

#include "../Private/Inspector/AudioInspectorColumn.h"
#include "../Private/Inspector/AudioInspectorPanel.h"
#include "../Private/Inspector/AudioInspectorPlaybacksView.h"
#include "../Private/Inspector/AudioInspectorPreferences.h"
#include "../Private/Inspector/AudioInspectorSession.h"
#include "../Private/Inspector/AudioInspectorTableRow.h"
#include "EditorControlMixesTestSupport.h"

#include <UiFramework/Lists/HeaderRow.h>

// Audio Inspector 시험이 함께 쓰는 장면이다. 장치는 Null Manual이고 시각은 시험이 정한다.
namespace rocks::audio_inspector_test {

using namespace rocks::control_mix_test;
using editor::AudioInspectorColumn;
using editor::AudioInspectorSource;

// 스냅숏이 돌아와 줄이 되기까지 넉넉한 프레임 수다.
inline constexpr uint32 InspectorFrames = 8;
inline constexpr double FrameSeconds = 0.1;
inline constexpr uint64 HumId = 3701;
inline constexpr uint64 BuzzId = 3702;
inline constexpr float ToneLevel = 0.2f;

// 이 에셋의 이름으로 끝없이 재생하는 소리다.
inline SoundSourceRef Tone(Allocator& allocator, uint64 asset) noexcept {
    SoundPlayable playable;
    playable.pcm =
        engine_audio_test::MakeConstantPcm(allocator, ToneLevel, engine_audio_test::TestRate);
    playable.asset = FixedId(asset);
    playable.looping = true;
    auto made = SoundSourceRef::TryCreate(allocator, playable);
    return made ? made.Value() : SoundSourceRef{};
}

struct InspectorScene : MixScene {
    InspectorScene(const char* projectTag, const char* engineTag) noexcept
        : MixScene(projectTag, engineTag), session(allocator), preferences(allocator) {
        session.Attach(
            {.extensions = preview.extensions, .player = preview.player, .tryout = tryoutAudio});
        preferences.Attach(preview.extensions);
        auto inspector = SharedPtr<editor::AudioInspectorPanel>::TryMake(
            allocator, allocator,
            editor::AudioInspectorViewArgs{.session = session,
                                           .preferences = preferences,
                                           .shaper = SharedPtr<ui::TextShaper>(shaper)});
        if (!inspector) {
            return;
        }

        panel = inspector.Value();
        built = made && panel->Initialize().IsOk() && root->TryAddSlot(panel, 0).IsOk() && Paint();
    }

    ~InspectorScene() noexcept {
        if (panel) {
            (void)root->RemoveChild(*panel);
        }

        panel.Reset();
        session.Detach();
    }

    // 셸 프레임마다 등록이 하는 일이다. shown이 거짓이면 패널이 가려진 것처럼 한다.
    void Step(uint32 count = InspectorFrames, bool shown = true) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            Frames(1);
            seconds += FrameSeconds;
            if (session.Tick(seconds, shown ? panel->Shown() : editor::AudioInspectorShown{})) {
                panel->Refresh();
            }

            panel->UpdateOutput();

            REQUIRE(Paint());
        }
    }

    // Tryout에서 재생하고 그 줄의 키(순번)를 돌려준다.
    PlaybackHandle PlayInTryout(uint64 asset) noexcept {
        auto played = tryout.Audio()->Play2D(Tone(allocator, asset));
        return played ? played.Value() : PlaybackHandle{};
    }

    // 줄의 아이콘 칸을 누른다.
    bool Press(uint64 key, AudioInspectorColumn column) noexcept {
        editor::AudioInspectorTableRow* row = panel->Playbacks().FindShownRow(key);
        if (row == nullptr) {
            return false;
        }

        const ui::HeaderColumnLayout place =
            panel->Playbacks().Header()->ColumnLayout(static_cast<usize>(column));
        const ui::Geometry& geometry = row->GetGeometry();
        const Vec2 at =
            geometry.render.Apply({place.x + place.width * 0.5f, geometry.size.y * 0.5f});
        return row->OnPointerEvent({.type = ui::PointerEventType::Down, .position = at}).handled &&
               row->OnPointerEvent({.type = ui::PointerEventType::Up, .position = at}).handled;
    }

    editor::AudioInspectorSession session;
    editor::AudioInspectorPreferences preferences;
    SharedPtr<editor::AudioInspectorPanel> panel;
    double seconds = 0.0;
    bool built = false;
};

} // namespace rocks::audio_inspector_test
