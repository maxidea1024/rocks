#include "../Private/Analyzers/SoundAnalyzers.h"
#include "../Private/Analyzers/SoundMeterView.h"
#include "../Private/Analyzers/SoundOscilloscopeView.h"
#include "../Private/Analyzers/SoundSpectrumView.h"
#include "SoundGraphLiveTestSupport.h"

#include <ToolElements/Docking/DockManager.h>

// SoundGraph 창 Analyzers 탭의 시험이다(Docs/Design/AudioSystem 3.60c.6절): 재생을 들음, 다시 재생,
// 끝난 뒤 그만둠, 탭이나 분석기를 숨김, 다른 에셋, Patch 창. 장치는 Null Manual이다.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_analyzers_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;

namespace {

// 머무는 최대(4초)와 완만하게 내려오는 값이 모두 끝날 프레임 상한이다.
constexpr uint32 FallFrameLimit = 1200;

struct AnalyzerScene : LiveScene {
    using LiveScene::LiveScene;

    const editor::SoundAnalyzers& Analyzers() const noexcept {
        return *window->Analyzers();
    }

    bool Hears() const noexcept {
        const Span<const editor::SoundMeterLevel> levels = Analyzers().Meter().Levels();
        return levels.Size() == 1 && levels[0].heldPeak > 0.0f;
    }

    uint32 Listeners() noexcept {
        return Player().Audio()->ControlStats().signalBusListeners;
    }

    bool Toggle(Guid command) noexcept {
        return content.commands->IsEnabled(command) && content.commands->Execute(command);
    }
};

bool IsShown(const ui::Element& view) noexcept {
    for (const ui::Element* at = &view; at != nullptr; at = at->Parent()) {
        if (at->GetVisibility() == ui::Visibility::Collapsed) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(EditorAudio_SoundGraphAnalyzersHearPreview) {
    AnalyzerScene scene("sound-graph-analyzers", "sound-graph-analyzers-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph());
    REQUIRE(scene.window->Analyzers() != nullptr);
    scene.Frames(SettleFrames);
    CHECK(scene.Analyzers().Channels() == 0);

    REQUIRE(scene.Play());
    scene.Frames(SettleFrames);
    CHECK(scene.Listeners() == 1 && scene.Hears());
    CHECK(scene.Analyzers().Oscilloscope().WindowFrames() != 0);
    REQUIRE(scene.Paint());

    // 다시 재생하면 듣던 버스로 이어 온다.
    REQUIRE(scene.Play());
    scene.Frames(SettleFrames);
    CHECK(scene.Listeners() == 1 && scene.Hears());

    // 멈추면 값이 다 내려온 뒤 듣기를 그만두고 프레임도 멈춘다.
    scene.Player().Stop();
    scene.Frames(1);
    CHECK(scene.registration.NeedsFrames());
    uint32 frames = 0;
    while (scene.Analyzers().Channels() != 0 && frames < FallFrameLimit) {
        scene.Frames(1);
        ++frames;
    }

    CHECK(frames < FallFrameLimit && !scene.registration.NeedsFrames());
    REQUIRE(scene.Play());
    scene.Frames(SettleFrames);
    CHECK(scene.Hears());
}

TEST(EditorAudio_SoundGraphAnalyzersFollowTheTab) {
    AnalyzerScene scene("sound-graph-analyzer-tab", "sound-graph-analyzer-tab-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph());
    const editor::SoundAnalyzersPanel& panel = scene.window->AnalyzersPanel();
    REQUIRE(scene.Play());
    scene.Frames(SettleFrames);
    REQUIRE(scene.Hears());
    CHECK(IsShown(*panel.Meter()) && IsShown(*panel.Oscilloscope()) && IsShown(*panel.Spectrum()));

    // 모두 숨기면 듣지 않는다.
    REQUIRE(scene.Toggle(editor::SoundGraphEditorShowMeterCommand));
    scene.Frames(1);
    CHECK(!IsShown(*panel.Meter()) && scene.Analyzers().Channels() == 1);
    REQUIRE(scene.Toggle(editor::SoundGraphEditorShowOscilloscopeCommand) &&
            scene.Toggle(editor::SoundGraphEditorShowSpectrumCommand));
    CHECK(!scene.content.commands->IsChecked(editor::SoundGraphEditorShowSpectrumCommand));
    scene.Frames(SettleFrames);
    CHECK(scene.Analyzers().Channels() == 0 && scene.Listeners() == 0);
    REQUIRE(scene.Paint());

    // 하나라도 보이면 재생하던 소리를 다시 듣는다.
    REQUIRE(scene.Toggle(editor::SoundGraphEditorShowSpectrumCommand));
    scene.Frames(SettleFrames);
    CHECK(IsShown(*panel.Spectrum()) && scene.Hears());

    // 탭을 닫으면 그만두고, 열면 다시 듣는다.
    ui::DockManager& docks = *scene.window->Docks();
    REQUIRE(docks.CloseTab(editor::SoundGraphEditorAnalyzersTab));
    scene.Frames(SettleFrames);
    CHECK(scene.Analyzers().Channels() == 0 && scene.Listeners() == 0);
    REQUIRE(docks.OpenTab(editor::SoundGraphEditorAnalyzersTab) && scene.Paint());
    scene.Frames(SettleFrames);
    CHECK(scene.Hears());

    // 다른 에셋을 재생하면 그 소리는 듣지 않는다.
    scene.Player().Play(FixedId(RampId));
    uint32 frames = 0;
    while (scene.Analyzers().Channels() != 0 && frames < FallFrameLimit) {
        scene.Frames(1);
        ++frames;
    }

    CHECK(frames < FallFrameLimit && scene.Player().IsPlaying(FixedId(RampId)));
}

TEST(EditorAudio_SoundGraphAnalyzersEndWithTheWindow) {
    AnalyzerScene scene("sound-graph-analyzer-end", "sound-graph-analyzer-end-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph());
    REQUIRE(scene.Play());
    scene.Frames(SettleFrames);
    REQUIRE(scene.Hears());
    // 엔진이 먼저 사라져도 듣기를 정리한다.
    scene.Player().CloseSession();
    scene.registration.Tick();
    CHECK(scene.Analyzers().Channels() == 0);
    REQUIRE(scene.Play());
    scene.Frames(SettleFrames);
    REQUIRE(scene.Hears());
    scene.content.release.Execute();
    CHECK(scene.Analyzers().Channels() == 0);
}

TEST(EditorAudio_SoundGraphPatchHasNoAnalyzers) {
    AnalyzerScene scene("sound-patch-analyzers", "sound-patch-analyzers-engine");
    REQUIRE(scene.ready && scene.Register() && scene.preview.sounds.MakeGraph());
    REQUIRE(scene.OpenWindow(FixedId(PatchId), ObjectTypeIdOf<SoundGraphPatch>()));
    CHECK(scene.window->Analyzers() == nullptr && !scene.window->AnalyzersPanel().Root());
    CHECK(!scene.window->Docks()->IsOpen(editor::SoundGraphEditorAnalyzersTab));
    CHECK(!scene.content.commands->IsEnabled(editor::SoundGraphEditorShowMeterCommand));
}

} // namespace sound_graph_analyzers_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
