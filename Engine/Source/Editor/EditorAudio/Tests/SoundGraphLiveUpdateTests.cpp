#include "SoundGraphLiveTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <GraphView/GraphSessionModel.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>

// 재생 중인 그래프에 편집을 반영하는 시험이다(Docs/Design/AudioSystem 3.60b.3절): 값·연결·되돌리기·
// Patch·새 clip은 이어 바꾸고, 노드 이동은 바꾸지 않고, 오류는 앞 소리를 유지하고, 채널 수가 바뀌면
// 다시 재생한다. 장치는 Null Manual이라 시간을 기다리지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_graph_live_update_tests_file {

using namespace rocks;
using namespace rocks::sound_graph_editor_test;

namespace {

constexpr StringView BrokenPath = "/Game/Sounds/Broken";
constexpr uint64 BrokenId = 3698;
constexpr StringView BankPath = "/Game/Sounds/Bank";
constexpr uint64 BankId = 3699;

} // namespace

// 값을 바꾸고 되돌리면 재생이 이어진 채 소리만 바뀐다. 노드 이동은 교체가 아니다.
TEST(EditorAudio_SoundGraphLiveValue) {
    LiveScene scene("sound-graph-live-value", "sound-graph-live-value-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph() && scene.Play());
    const PlaybackHandle handle = scene.Player().Handle();
    scene.Frames(SettleFrames * 4);
    const float before = scene.Level();
    REQUIRE(before > 0.0f);

    REQUIRE(scene.SetGain(0.5f));
    scene.Frames(SettleFrames);
    const float halved = scene.Level();
    CHECK(scene.Replacements() == 1 && scene.Player().Handle() == handle);
    // 처음부터 다시 냈으면 앞 위치의 절반보다 작다.
    CHECK(halved > before * 0.5f && halved < before);

    REQUIRE(scene.Canvas().UndoEdit());
    scene.Frames(SettleFrames);
    CHECK(scene.Replacements() == 2 && scene.Level() > before);

    nodegraph::GraphCommandList move(scene.allocator);
    nodegraph::NodeLayout layout(scene.allocator);
    layout.node = GainNode;
    layout.position = {640, 320};
    REQUIRE(move.SetLayout(SoundMainGraph, GainNode, layout) && scene.Edit(move));
    scene.Frames(SettleFrames);
    CHECK(scene.Replacements() == 2 && scene.Player().Handle() == handle);
    CHECK(scene.list->Count() == 0);
}

// 끄는 중인 값도 반영한다. 페이드 중에 온 편집은 마지막 것만 보낸다.
TEST(EditorAudio_SoundGraphLiveDrag) {
    LiveScene scene("sound-graph-live-drag", "sound-graph-live-drag-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph() && scene.Play());
    scene.Frames(SettleFrames * 4);
    const float before = scene.Level();
    editor::GraphViewModel& model = scene.Model();
    REQUIRE(model.BeginInteraction(Text(Invariant("Drag")), &scene).IsSuccess());
    constexpr uint32 Steps = 40;
    for (uint32 step = 1; step <= Steps; ++step) {
        nodegraph::GraphCommandList list(scene.allocator);
        REQUIRE(scene.GainList(list, 1.0f + static_cast<float>(step) / Steps));
        REQUIRE(model.UpdateInteraction(&scene, list).IsSuccess());
        scene.Frames(1);
    }

    const uint64 during = scene.Replacements();
    CHECK(during >= 2 && during < Steps);
    REQUIRE(model.CommitInteraction(&scene).IsSuccess());
    scene.Frames(SettleFrames);
    // 마지막 값(이득 2)이 남는다.
    CHECK(scene.Level() > before * 2.0f);
    CHECK(!scene.Player().Audio()->IsReplacingGraph(scene.Player().Handle()));
}

// 오류가 있는 동안은 앞 소리가 이어지고, 고치면 그사이의 편집까지 반영한다.
TEST(EditorAudio_SoundGraphLiveErrors) {
    LiveScene scene("sound-graph-live-errors", "sound-graph-live-errors-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph() && scene.Play());
    const PlaybackHandle handle = scene.Player().Handle();
    scene.Frames(SettleFrames * 4);
    const float before = scene.Level();
    REQUIRE(scene.AddFromMenu("Stereo Output"));
    // 만든 노드가 선택되어 있다.
    REQUIRE(scene.Canvas().Selection().Count() == 1);
    const Guid stray = *scene.Canvas().Selection().begin();
    REQUIRE(scene.SetGain(0.25f));
    scene.Frames(SettleFrames);
    CHECK(scene.window->Checker().State() == editor::SoundGraphCheckState::Errors);
    CHECK(scene.Replacements() == 0 && scene.Player().Handle() == handle);
    CHECK(scene.Level() > before);
    // 오류가 있는 채 값을 끌어도 앞 소리가 이어지고, 놓은 뒤 밀린 일이 남지 않는다.
    editor::GraphViewModel& model = scene.Model();
    REQUIRE(model.BeginInteraction(Text(Invariant("Drag")), &scene).IsSuccess());
    nodegraph::GraphCommandList drag(scene.allocator);
    REQUIRE(scene.GainList(drag, 0.125f) && model.UpdateInteraction(&scene, drag).IsSuccess());
    scene.Frames(2);
    REQUIRE(model.CommitInteraction(&scene).IsSuccess());
    scene.Frames(SettleFrames);
    CHECK(scene.Replacements() == 0 && scene.Player().Handle() == handle);
    CHECK(!scene.window->LiveUpdater().IsPending() && !scene.window->Checker().NeedsUpdate());

    // 잘못 만든 노드를 지우면 오류 중에 바꾼 이득까지 반영한다.
    nodegraph::GraphCommandList remove(scene.allocator);
    REQUIRE(remove.RemoveNodes(SoundMainGraph, Span<const Guid>(&stray, 1)) && scene.Edit(remove));
    scene.Frames(SettleFrames);
    CHECK(scene.Replacements() == 1 && scene.Player().Handle() == handle);
    CHECK(scene.Level() < before);
    CHECK(scene.list->Count() == 0);
}

// 오디오 쪽에서 실패한 교체는 알림 한 번이다. 앞 소리가 이어지고, 앞과 같은 결과의 편집도 다시
// 보낸다.
TEST(EditorAudio_SoundGraphLiveRejected) {
    LiveScene scene("sound-graph-live-rejected", "sound-graph-live-rejected-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph() && scene.Play());
    const PlaybackHandle handle = scene.Player().Handle();
    scene.Frames(SettleFrames * 4);
    // bank 칸은 있고 스냅숏에 bank가 없는 그래프라 제어 쪽이 거절한다.
    const auto reject = [&]() noexcept {
        soundgraph::SoundGraphBuilder builder(scene.allocator);
        soundgraph::SoundGraphBuildError error;
        const bool made = builder.AddWaveTableBankSlot().IsOk() &&
                          builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk();
        auto program = builder.Build(scene.allocator, error);
        if (!made || !program) {
            return false;
        }

        auto factory = SharedPtr<soundgraph::SoundGraphGeneratorFactory>::TryMake(
            scene.allocator, scene.allocator, program.Value(), audio::DefaultMixSampleRate);
        if (!factory) {
            return false;
        }

        SoundPlayable playable;
        playable.generator = SharedPtr<SoundGeneratorFactory>(rocks::Move(factory.Value()));
        auto sound = SoundSourceRef::TryCreate(scene.allocator, playable);
        return sound && scene.Player().Audio()->ReplaceGraph(handle, sound.Value(), 0.02f);
    };
    REQUIRE(reject());
    scene.Frames(SettleFrames);
    CHECK(scene.Player().Audio()->ControlStats().graphReplaceFailures == 1);
    CHECK(scene.list->Count() == 1);
    CHECK(scene.Player().Handle() == handle && scene.Level() > 0.0f);

    // 재료를 놓았으므로 소리가 같은 편집도 전체 준비를 거쳐 보낸다.
    REQUIRE(scene.SetGain(1.0f));
    scene.Frames(SettleFrames);
    CHECK(scene.Replacements() == 1 && scene.Player().Handle() == handle);
    CHECK(scene.list->Count() == 1);
}

// 재생 중인 그래프의 핀 값을 읽는다: 노드 출력, 고정 값, clip 이름, 편집 뒤 이어짐, 재생이 끝난 뒤.
TEST(EditorAudio_SoundGraphLivePins) {
    LiveScene scene("sound-graph-live-pins", "sound-graph-live-pins-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph());
    // 창이 거는 감시가 시험의 감시를 바꾸지 않게 한다.
    scene.window->PinValues().Stop();
    SoundScene& sounds = scene.preview.sounds;
    // 원본 소리가 없어 준비하지 못하는 clip이다. 색인에 있으므로 자동 검사는 지나간다.
    REQUIRE(sounds.Make<SoundClip>(BrokenPath, BrokenId,
                                   [](ObjectRegistry&, ObjectHandle, SoundClip& clip) noexcept {
                                       clip.source.format = SoundSourceStorage::Int16;
                                       clip.channelCount = 1;
                                       clip.sampleRate = audio::DefaultMixSampleRate;
                                       clip.frameCount = RampFrames;
                                       return true;
                                   }));
    editor::SoundPreviewPlayer& player = scene.Player();
    const editor::SoundPreviewPin pins[] = {{PlayerNode, sounds.Intern("Out 0")},
                                            {GainNode, sounds.Intern("Out")},
                                            {PlayerNode, sounds.Intern("Missing")}};
    // 재생하지 않으면 할 일도 값도 없다.
    player.WatchPins(scene.asset, pins);
    CHECK(!player.ReadPin(scene.asset, 0).hasValue);
    REQUIRE(scene.Play());
    player.WatchPins(scene.asset, pins);
    scene.Frames(SettleFrames * 4);
    const auto read = [&](usize index) noexcept { return player.ReadPin(scene.asset, index); };
    const double source = read(0).number;
    CHECK(source > 0.0 && math::Abs(read(1).number - source) < source * 0.01);
    CHECK(!read(2).hasValue && !read(3).hasValue);
    CHECK(player.IsPinMissing(scene.asset, 2) && !player.IsPinMissing(scene.asset, 0) &&
          !player.IsPinMissing(scene.asset, 3));
    CHECK(!player.ReadPin(FixedId(RampId), 0).hasValue);

    // 편집이 프로그램을 바꿔도 창이 다시 부르면 이어진다.
    REQUIRE(scene.SetGain(0.5f));
    scene.Frames(SettleFrames);
    player.WatchPins(scene.asset, pins);
    scene.Frames(SettleFrames);
    (void)read(0);
    (void)read(1);
    scene.Frames(4);
    const double after = read(0).number;
    CHECK(after > source && math::Abs(read(1).number - after * 0.5) < after * 0.01);

    // 준비에 실패한 편집 뒤에도 도는 그래프의 값이 이어진다. 알림은 한 번이다.
    REQUIRE(scene.SetClip(BrokenId));
    scene.Frames(SettleFrames);
    player.WatchPins(scene.asset, pins);
    CHECK(scene.list->Count() == 1);
    (void)read(0);
    scene.Frames(4);
    CHECK(read(0).number > after);
    REQUIRE(scene.SetClip(RampId));
    scene.Frames(SettleFrames);
    player.WatchPins(scene.asset, pins);
    scene.Frames(SettleFrames);
    CHECK(read(0).number > after && scene.list->Count() == 1);

    player.WatchPins(scene.asset, {});
    CHECK(!read(0).hasValue);
    player.WatchPins(scene.asset, pins);
    scene.Frames(SettleFrames);
    CHECK(read(0).hasValue);
    player.Stop();
    CHECK(!read(0).hasValue);
}

// 상수의 고정 값과 에셋(Clip·WaveTable bank), Reroute 앞뒤가 나눠 쓰는 감시, 노드만 옮긴 편집 뒤의
// 이어짐이다.
TEST(EditorAudio_SoundGraphLivePinKinds) {
    LiveScene scene("sound-graph-live-kinds", "sound-graph-live-kinds-engine");
    REQUIRE(scene.ready && scene.Register() && scene.MakeRamp());
    SoundScene& sounds = scene.preview.sounds;
    soundgraph::SoundConstantProperties clip(sounds.ObjectAllocator());
    clip.clipAsset = FixedId(RampId);
    soundgraph::SoundConstantProperties half(sounds.ObjectAllocator());
    half.floatValue = 0.5f;
    // 직선 테이블 하나다. 단극이라 넣은 값이 그대로 나온다(양극은 0.5가 0이다).
    REQUIRE(sounds.Make<WaveTableBank>(
        BankPath, BankId, [](ObjectRegistry& objects, ObjectHandle asset, WaveTableBank& bank) {
            bank.bipolar = false;
            return objects.AddElement(objects.OwnerAccess(), asset, bank.entries).IsOk();
        }));
    soundgraph::SoundConstantProperties bank(sounds.ObjectAllocator());
    bank.waveTableBankAsset = FixedId(BankId);
    scene.asset = FixedId(GraphId);
    const auto fill = [&](nodegraph::Graph& main) noexcept {
        return sounds.AddNode(main, 1, "Sound.OnPlay") &&
               sounds.AddNode(main, 2, "Sound.ClipPlayer.Mono") &&
               sounds.AddNode(main, 3, "Sound.Gain") &&
               sounds.AddNode(main, 4, "Sound.Output.Mono") &&
               sounds.AddNode(main, 5, "Sound.Constant.Clip", sounds.Record(clip).View()) &&
               sounds.AddNode(main, 6, "Sound.Constant.Float", sounds.Record(half).View()) &&
               sounds.AddNode(main, 7, nodegraph::RerouteNodeTypeName) &&
               sounds.AddNode(main, 8, "Sound.Constant.WaveTableBank",
                              sounds.Record(bank).View()) &&
               sounds.AddNode(main, 9, "Sound.WaveTableBankEvaluate") &&
               sounds.AddEdge(main, 1, "On Play", 2, "Play") &&
               sounds.AddEdge(main, 5, "Value", 2, "Clip") &&
               sounds.AddEdge(main, 2, "Out 0", 7, "In") &&
               sounds.AddEdge(main, 7, "Out", 3, "In") &&
               sounds.AddEdge(main, 8, "Value", 9, "WaveTableBank") &&
               sounds.AddEdge(main, 6, "Value", 9, "Input") &&
               sounds.AddEdge(main, 9, "Output", 3, "Gain") &&
               sounds.AddEdge(main, 3, "Out", 4, "Out 0");
    };
    REQUIRE(sounds.Make<SoundGraph>(GraphPath, GraphId,
                                    [&](ObjectRegistry&, ObjectHandle, SoundGraph& graph) noexcept {
                                        return sounds.Fill(graph.document, fill);
                                    }));
    REQUIRE(scene.OpenWindow(scene.asset, ObjectTypeIdOf<SoundGraph>()) && scene.Play());
    // 창이 거는 감시가 시험의 감시를 바꾸지 않게 한다.
    scene.window->PinValues().Stop();
    editor::SoundPreviewPlayer& player = scene.Player();
    const editor::SoundPreviewPin pins[] = {
        {Guid{SoundNodeHigh, 5}, sounds.Intern("Value")},
        {Guid{SoundNodeHigh, 6}, sounds.Intern("Value")},
        {PlayerNode, sounds.Intern("Out 0")},
        {Guid{SoundNodeHigh, 7}, sounds.Intern("Out")},
        {Guid{SoundNodeHigh, 8}, sounds.Intern("Value")},
        {Guid{SoundNodeHigh, 9}, sounds.Intern("Output")},
    };
    player.WatchPins(scene.asset, pins);
    scene.Frames(SettleFrames * 4);
    const auto read = [&](usize index) noexcept { return player.ReadPin(scene.asset, index); };
    CHECK(read(0).hasValue && player.PinAsset(read(0)) == FixedId(RampId));
    CHECK(read(1).number == 0.5 && player.PinAsset(read(1)).IsNull());
    CHECK(read(4).hasValue && player.PinAsset(read(4)) == FixedId(BankId));
    // 직선이라 넣은 0.5 둘레가 나온다. 테이블을 읽지 못했으면 0이다.
    CHECK(read(5).number > 0.4 && read(5).number < 0.6);
    const double source = read(2).number;
    CHECK(source > 0.0 && read(3).number == source);

    // 노드만 옮기면 감시를 다시 걸지 않는다. 바로 읽어도 값이 있다.
    nodegraph::GraphCommandList move(scene.allocator);
    nodegraph::NodeLayout layout(scene.allocator);
    layout.node = GainNode;
    layout.position = {640, 320};
    REQUIRE(move.SetLayout(SoundMainGraph, GainNode, layout) && scene.Edit(move));
    scene.registration.Tick();
    player.WatchPins(scene.asset, pins);
    CHECK(read(2).hasValue && scene.Replacements() == 0);
}

// 새 clip은 읽어서 잇고, 읽지 못하면 알림 한 번으로 앞 소리를 유지한다. 쓰던 clip으로 돌아가면
// 다시 이어진다.
TEST(EditorAudio_SoundGraphLiveClip) {
    LiveScene scene("sound-graph-live-clip", "sound-graph-live-clip-engine");
    REQUIRE(scene.ready && scene.Register() &&
            scene.preview.sounds.MakeClip(LongPath, LongId, LongFrames) && scene.OpenRampGraph() &&
            scene.Play());
    const PlaybackHandle handle = scene.Player().Handle();
    scene.Frames(SettleFrames);
    const usize opened = scene.preview.sounds.Packages().Count();
    REQUIRE(scene.SetClip(LongId));
    scene.Frames(SettleFrames);
    CHECK(scene.Replacements() == 1 && scene.Player().Handle() == handle);
    // 준비가 연 패키지는 남지 않는다.
    CHECK(scene.preview.sounds.Packages().Count() == opened);
    REQUIRE(scene.SetClip(RampId));
    scene.Frames(SettleFrames);
    CHECK(scene.Replacements() == 2 && scene.Player().Handle() == handle);
    CHECK(scene.list->Count() == 0);
}

// 저장하지 않은 Patch 편집도 부르는 그래프의 재생에 닿는다.
TEST(EditorAudio_SoundGraphLivePatch) {
    LiveScene scene("sound-graph-live-patch", "sound-graph-live-patch-engine");
    SoundScene& sounds = scene.preview.sounds;
    REQUIRE(scene.ready && scene.Register() && sounds.MakeGraph());
    // 시험이 도는 동안 끝나지 않는 clip을 쓴다.
    REQUIRE(sounds.MakeClip(LongPath, LongId, LongFrames));
    scene.asset = FixedId(GraphId);
    REQUIRE(scene.OpenWindow(scene.asset, ObjectTypeIdOf<SoundGraph>()) && scene.SetClip(LongId));
    REQUIRE(scene.Play());
    const PlaybackHandle handle = scene.Player().Handle();
    scene.Frames(SettleFrames);
    const float before = scene.Level();
    REQUIRE(before > 0.0f);
    const uint64 replaced = scene.Replacements();

    REQUIRE(sounds.Packages().Open(FixedId(PatchId)));
    REQUIRE(sounds.Write<SoundGraphPatch>(
        PatchId, [&](ObjectRegistry&, ObjectHandle, SoundGraphPatch& patch) noexcept {
            return sounds.FillPatch(patch.document, 0.25f, InnerPatchId);
        }));
    scene.Frames(SettleFrames);
    CHECK(scene.Replacements() == replaced + 1 && scene.Player().Handle() == handle);
    CHECK(math::Abs(scene.Level() - before * 0.5f) < before * 0.01f);
}

// 출력 채널 수가 바뀌면 처음부터 다시 재생한다.
TEST(EditorAudio_SoundGraphLiveChannels) {
    LiveScene scene("sound-graph-live-channels", "sound-graph-live-channels-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph() && scene.Play());
    const PlaybackHandle handle = scene.Player().Handle();
    scene.Frames(SettleFrames);
    nodegraph::GraphCommandList remove(scene.allocator);
    REQUIRE(remove.RemoveNodes(SoundMainGraph, Span<const Guid>(&OutputNode, 1)) &&
            scene.Edit(remove));
    REQUIRE(scene.AddFromMenu("Stereo Output"));
    scene.Frames(SettleFrames);
    CHECK(scene.Player().IsPlaying(scene.asset) && !(scene.Player().Handle() == handle));
    CHECK(scene.Replacements() == 0);
}

// 재생하지 않을 때의 편집은 버리고, 다음 재생이 지금 문서를 쓴다. 창을 닫으면 재생도 끝난다.
TEST(EditorAudio_SoundGraphLiveOnlyWhilePlaying) {
    LiveScene scene("sound-graph-live-idle", "sound-graph-live-idle-engine");
    REQUIRE(scene.ready && scene.Register() && scene.OpenRampGraph());
    REQUIRE(scene.SetGain(0.5f));
    scene.Frames(2);
    CHECK(!scene.registration.NeedsFrames() && scene.Player().Audio() == nullptr);
    REQUIRE(scene.Play());
    scene.Frames(SettleFrames);
    CHECK(scene.Replacements() == 0);

    REQUIRE(scene.SetGain(1.0f));
    scene.content.release.Execute();
    scene.content.release = {};
    scene.Frames(2);
    CHECK(!scene.Player().IsPlaying(scene.asset));
    CHECK(scene.Replacements() == 0);
}

} // namespace sound_graph_live_update_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
