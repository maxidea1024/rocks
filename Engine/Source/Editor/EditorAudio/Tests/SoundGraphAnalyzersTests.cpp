#include "../Private/Analyzers/SoundAnalyzerFeed.h"
#include "../Private/Analyzers/SoundAnalyzers.h"
#include "../Private/Analyzers/SoundMeterView.h"
#include "../Private/Analyzers/SoundOscilloscopeView.h"
#include "../Private/Analyzers/SoundLoudnessView.h"
#include "../Private/Analyzers/SoundSpectrogramView.h"
#include "../Private/Analyzers/SoundSpectrumView.h"
#include "../Private/Analyzers/SoundVectorscopeView.h"
#include "SoundGraphLiveTestSupport.h"

#include <Base/Compiler.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Controls/Button.h>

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

    // 끝나지 않는 사인파 그래프를 연다. ramp는 직류에 가까워 Loudness가 거의 세지 않는다.
    bool OpenToneGraph() noexcept {
        SoundScene& sounds = preview.sounds;
        asset = FixedId(GraphId);
        const bool made = sounds.Make<SoundGraph>(
            GraphPath, GraphId, [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                return sounds.Fill(graph.document, [&](nodegraph::Graph& main) noexcept {
                    return sounds.AddNode(main, 1, "Sound.Oscillator.Sine") &&
                           sounds.AddNode(main, 2, "Sound.Output.Mono") &&
                           sounds.AddEdge(main, 1, "Audio", 2, "Out 0");
                });
            });
        return made && OpenWindow(asset, ObjectTypeIdOf<SoundGraph>());
    }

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

TEST(EditorAudio_SoundGraphAnalyzersMeasureLoudness) {
    AnalyzerScene scene("sound-graph-loudness", "sound-graph-loudness-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenToneGraph());
    const editor::SoundAnalyzersPanel& panel = scene.window->AnalyzersPanel();
    // 처음에는 숨어 있다.
    CHECK(!panel.IsShown(editor::SoundAnalyzerKind::Loudness) &&
          !panel.IsShown(editor::SoundAnalyzerKind::Vectorscope) &&
          !panel.IsShown(editor::SoundAnalyzerKind::Spectrogram));
    REQUIRE(scene.Toggle(editor::SoundGraphEditorShowLoudnessCommand) &&
            scene.Toggle(editor::SoundGraphEditorShowVectorscopeCommand) &&
            scene.Toggle(editor::SoundGraphEditorShowSpectrogramCommand));
    scene.Frames(1);
    CHECK(IsShown(*panel.Loudness().Root()) && IsShown(*panel.Vectorscope()) &&
          IsShown(*panel.Spectrogram()));
    // 낮은 칸에서 넘친 글이 다음 칸에 겹치지 않는다. 그림은 칸의 바로 아래 자식이다.
    CHECK(panel.Loudness().Root()->Parent()->GetClipping() == ui::ElementClipping::ClipToBounds);

    REQUIRE(scene.Play());
    uint32 frames = 0;
    while (!scene.Analyzers().Loudness().Values().integrated && frames < FallFrameLimit) {
        scene.Frames(1);
        ++frames;
    }

    REQUIRE(scene.Analyzers().Loudness().Values().integrated.HasValue());
    REQUIRE(scene.Paint());

    // 끝난 뒤에도 잰 값이 남는다.
    scene.Player().Stop();
    while (scene.Analyzers().Channels() != 0 && frames < FallFrameLimit * 2) {
        scene.Frames(1);
        ++frames;
    }

    CHECK(scene.Analyzers().Channels() == 0);
    CHECK(scene.Analyzers().Loudness().Values().integrated.HasValue());
    CHECK(!(panel.Loudness().IntegratedLabel()->GetText() == StringView("-")));

    // Reset 단추는 값을 지운다.
    ui::Button& reset = *panel.Loudness().ResetButton();
    (void)reset.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)reset.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
    scene.Frames(1);
    CHECK(!scene.Analyzers().Loudness().Values().integrated);
    CHECK(panel.Loudness().IntegratedLabel()->GetText() == StringView("-"));
}

TEST(EditorAudio_SoundGraphAnalyzersRestartAfterDrops) {
    AnalyzerScene scene("sound-graph-drops", "sound-graph-drops-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenToneGraph());
    // 창의 분석기 대신 링이 짧은 것으로 듣는다.
    REQUIRE(scene.Toggle(editor::SoundGraphEditorShowMeterCommand) &&
            scene.Toggle(editor::SoundGraphEditorShowOscilloscopeCommand) &&
            scene.Toggle(editor::SoundGraphEditorShowSpectrumCommand));
    auto analyzers = SharedPtr<editor::SoundAnalyzers>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(analyzers);
    editor::SoundAnalyzerFeed feed(scene.allocator);
    CHECK(!feed.Start({.player = &scene.Player(),
                       .analyzers = analyzers.Value(),
                       .asset = scene.asset,
                       .capacityFrames = 0}));
    REQUIRE(feed.Start({.player = &scene.Player(),
                        .analyzers = analyzers.Value(),
                        .asset = scene.asset,
                        .capacityFrames = PumpFrames * 4}));
    const editor::SoundLoudness& loudness = analyzers.Value()->Loudness();
    const auto measure = [&]() noexcept {
        for (uint32 frame = 0; frame < FallFrameLimit && !loudness.Values().integrated; ++frame) {
            scene.Frames(1);
            feed.Update(true);
        }

        return loudness.Values().integrated.HasValue();
    };

    REQUIRE(scene.Play());
    REQUIRE(measure());
    // 재는 중에 블록을 버리면 다시 잰다.
    scene.Frames(SettleFrames);
    feed.Update(true);
    CHECK(loudness.IsMeasuring() && !loudness.Values().integrated);

    // 다 잰 뒤에 버리면 값이 남는다.
    REQUIRE(measure());
    const Optional<float> integrated = loudness.Values().integrated;
    scene.Player().Stop();
    feed.Update(true);
    REQUIRE(feed.IsListening() && !loudness.IsMeasuring());
    scene.Frames(SettleFrames);
    feed.Update(true);
    CHECK(loudness.Values().integrated.HasValue() && integrated.HasValue());
    feed.Stop();
}

TEST(EditorAudio_SoundSpectrogramViewUploads) {
    SystemAllocator allocator;
    ui::NullUiRenderer renderer(allocator);
    auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
    auto analyzers = SharedPtr<editor::SoundAnalyzers>::TryMake(allocator, allocator);
    REQUIRE(shaper && analyzers);
    auto made = SharedPtr<editor::SoundSpectrogramView>::TryMake(
        allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()),
        SharedPtr<const editor::SoundAnalyzers>(analyzers.Value()));
    REQUIRE(made && made.Value()->Initialize(&renderer));
    editor::SoundSpectrogramView& view = *made.Value();
    // 이력이 없으면 텍스처도 없다.
    view.Upload();
    CHECK(view.Texture() == ui::NoUiTexture);

    REQUIRE(analyzers.Value()->Reset(1, 48000));
    view.Upload();
    REQUIRE(view.Texture() != ui::NoUiTexture);
    const auto desc = renderer.DescribeTexture(view.Texture());
    REQUIRE(desc);
    CHECK(desc.Value().width == editor::SpectrogramColumnCount &&
          desc.Value().height == editor::SpectrumBandCount);

    // 이력이 그대로면 다시 올리지 않는다.
    const uint64 updates = renderer.Statistics().textureUpdates;
    view.Upload();
    CHECK(renderer.Statistics().textureUpdates == updates);
    float samples[512] = {};
    float* const channels[] = {samples};
    analyzers.Value()->Process(channels, 512);
    view.Upload();
    CHECK(renderer.Statistics().textureUpdates == updates + 1);

    const ui::UiTextureId texture = view.Texture();
    view.Release();
    CHECK(view.Texture() == ui::NoUiTexture && !renderer.DescribeTexture(texture));
    view.Release();
    view.Upload();
    CHECK(view.Texture() == ui::NoUiTexture);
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
