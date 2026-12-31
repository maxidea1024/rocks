#include "../../AssetRuntime/Tests/ManagerTestSupport.h"
#include "AudioEngineTestSupport.h"
#include "CookedClipTestSupport.h"
#include "SidecarTestSupport.h"

#include <Audio/AudioMixerTypes.h>
#include <Audio/Panner.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/BusConvolutionReverbPreset.generated.h>
#include <AudioAssets/BusConvolutionReverbPreset.h>
#include <AudioAssets/BusEffectPreset.generated.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/DialogueLine.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/ImpulseResponse.h>
#include <AudioAssets/MixBus.generated.h>
#include <AudioAssets/MixBus.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/SoundStreamData.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <AudioAssets/WaveTableBankData.h>
#include <AudioTools/AudioEncoder.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <AudioTools/OpusAudioEncoder.h>
#include <Localization/CultureTag.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphModuleTypes.h>
#include <SoundGraph/SoundGraphProgramFormat.h>

#include <string.h>

// AU10h1 사운드 준비 시험이다(Docs/Design/AudioSystem 3.60.4절): 쿠킹한 사운드 패키지를 실제
// AssetManager로 읽어, PrepareAudioData가 Hard로 닿는 clip·bank·임펄스 응답을 올리는지,
// MakeLoadedPlayable로 만든 스냅숏에서 소리가 나는지, 언어가 바뀐 뒤에도 로드할 때의 판을
// 준비하는지, 다시 부를 때·다시 로드한 뒤·참조를 바꾼 뒤·손상 데이터·Pump callback 안을 본다.
// sidecar clip, 대사 음성, 버스 효과의 임펄스 응답, 디코더 없는 codec, 사운드와 무관한 에셋도 본다.
// 시간 대기 없음.
using namespace rocks;

namespace audio_data_preparation_tests_file {

using namespace rocks::asset_test;
using namespace rocks::soundgraph;
using engine_audio_test::AudioEngine;
using engine_audio_test::DeterministicOptions;

namespace {

constexpr uint64 ClipAsset = 1;
constexpr uint64 BankAsset = 2;
constexpr uint64 GraphAsset = 3;
constexpr uint64 ImpulseAsset = 4;
// 사운드가 아닌 에셋이다(clip과 임펄스 응답을 Hard로 가리킨다).
constexpr uint64 HolderAsset = 5;
// ClipAsset의 ko 판이다.
constexpr uint64 KoreanClipAsset = 6;
constexpr uint64 BrokenAsset = 7;
// payload가 sidecar에 있는 clip과 그것을 쓰는 그래프다.
constexpr uint64 StreamClipAsset = 8;
constexpr uint64 StreamGraphAsset = 9;
// ClipAsset을 음성으로 쓰는 대사다.
constexpr uint64 LineAsset = 10;
// 버스 → 컨볼루션 효과 → ImpulseAsset 사슬과 그 버스로 나가는 clip이다.
constexpr uint64 PresetAsset = 11;
constexpr uint64 BusAsset = 12;
constexpr uint64 RoutedClipAsset = 13;
// 엔진에 디코더가 없는 codec(Opus)의 clip이다.
constexpr uint64 OpusClipAsset = 14;
// 필드의 frame 수가 데이터와 다른 clip이다(고치면 준비된다).
constexpr uint64 MismatchedAsset = 15;
// 아무것도 Hard로 가리키지 않는 사운드가 아닌 에셋이다(손상 clip을 Soft로 가리킨다).
constexpr uint64 PlainAsset = 16;
// 정상 clip과 손상 clip을 이 차례로 가리키는 에셋이다.
constexpr uint64 MixedAsset = 17;
constexpr uint64 LastAsset = MixedAsset;
constexpr uint32 PreparationClipFrames = 4800;
// 첫 청크(audio::StreamStartFrames)보다 훨씬 긴 clip이다.
constexpr uint32 StreamClipFrames = 48000;
// sidecar 청크까지 재생하는 엔진 프레임 수다.
constexpr uint32 StreamPlayFrames = 40;
constexpr uint32 PreparationImpulseFrames = 64;
constexpr float PreparationClipLevel = 0.5f;
// 소리가 난다고 볼 출력 하한이다(mono 2D 업믹스 이득을 곱한 값의 90%).
constexpr float PreparationAudibleLevel = PreparationClipLevel * audio::MonoUpmixLinearGain * 0.9f;

// 무음 mono Opus 플랫폼 데이터다(실패면 빈 배열).
Array<uint8> OpusPlatformData(Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    Array<float> samples(allocator);
    if (!samples.TryResize(PreparationClipFrames)) {
        return bytes;
    }

    audio::PlanarConstView view;
    view.channelCount = 1;
    view.frameCount = PreparationClipFrames;
    view.channels[0] = samples.Data();
    audio::OpusAudioEncoder encoder(allocator);
    audio::EncodedAudio encoded(allocator);
    if (!encoder.Encode(view, audio::OpusPlatformSampleRate, audio::DefaultAudioChannelMask(1), {},
                        encoded) ||
        !audio::WriteAudioPlatformData(encoded, {}, bytes)) {
        bytes.Clear();
    }

    return bytes;
}

// OnPlay → Clip Player(clip 칸 0) → mono 출력, bank 칸 하나인 프로그램 byte다.
Array<uint8> PreparationProgram(Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    auto player = builder.AddNode("Sound.ClipPlayer", mono);
    auto slot = builder.AddClipSlot();
    if (!player || !slot) {
        return bytes;
    }

    SoundValue clip = SoundValue::Of(SoundPinType::Clip);
    clip.intValue = static_cast<int32>(slot.Value());
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0).IsOk() &&
                    builder.SetDefault(player.Value(), 2, clip).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, player.Value(), 10).IsOk() &&
                    builder.ConnectFinished(player.Value(), 1).IsOk() &&
                    builder.AddWaveTableBankSlot().IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built || !WriteSoundGraphProgram(*built.Value(), bytes)) {
        bytes.Clear();
    }

    return bytes;
}

// 쿠킹 사운드 패키지와 AssetManager, 결정적 엔진 오디오 한 벌이다. 준비한 데이터는 엔진 allocator에
// 만들어져 AssetManager의 에셋에 남으므로, 엔진은 AssetManager보다 오래 사는 env의 allocator를
// 쓴다.
struct PreparationScene {
    explicit PreparationScene(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), io(sceneEnv.allocator), rig(sceneEnv),
          audio(DeterministicOptions(true), nullptr, &sceneEnv.allocator),
          files(sceneEnv.allocator), sidecars(sceneEnv.allocator) {
    }

    bool Prepare() noexcept {
        if (!audio.initialized || !env.Ready() || !RegisterAudioAssetsTypes(env.modules) ||
            !RegisterSoundGraphTypes(env.modules)) {
            return false;
        }

        if (!Author() || !rig.Cook()) {
            return false;
        }

        for (usize index = 0; index < rig.scene.FileCount(); ++index) {
            if (!rig.scene.SidecarAt(index).IsEmpty() &&
                !io.Add(rig.scene.SidecarPathAt(index), rig.scene.SidecarAt(index).View())) {
                return false;
            }
        }

        rig.config.streamedIo = &io;
        CookedManifest& manifest = rig.scene.manifest;
        return AddLocalizedVariant(manifest, ClipAsset, "ko", KoreanClipAsset) &&
               ValidateCookedManifest(manifest, env.allocator).IsOk() && rig.Start();
    }

    // id의 새 쿠킹 패키지에 T 하나를 만든다(패키지는 packages가 쥔다).
    template <class T>
    ObjectHandle Make(uint64 id, TypeId type) noexcept {
        ObjectRegistry& source = *env.source;
        auto made = NewPackage(source, source.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!made) {
            return ObjectHandle{};
        }

        packages[id] = Move(made.Value());
        return asset_test::Make<T>(source, type, packages[id].Handle(), "");
    }

    bool WriteFile(uint64 id, PackageBulkSource* bulk) noexcept {
        PackageWriteOptions options = CookedOptions();
        MemoryPackageSink sidecar(env.allocator);
        options.bulkSource = bulk;
        options.sidecar = &sidecar;
        Array<uint8> bytes = Write(env.allocator, *env.source, packages[id].Handle(), options);
        if (bytes.IsEmpty() || !files.TryPushBack(Move(bytes)) ||
            !sidecars.TryPushBack(sidecar.Take())) {
            return false;
        }

        written[id] = files.Size() - 1;
        return true;
    }

    // platform을 쿠킹 데이터로 가진 clip을 쓴다. frames는 필드에 적을 값이다. bus가 있으면 그
    // 버스로 나간다.
    bool MakeClip(uint64 id, Span<const uint8> platform, uint32 frames = PreparationClipFrames,
                  ObjectHandle bus = {}) noexcept {
        ObjectRegistry& source = *env.source;
        const ObjectHandle asset = Make<SoundClip>(id, TypeIdOf<SoundClip>());
        SoundClip* clip = Pointer<SoundClip>(source, asset);
        if (clip == nullptr || platform.IsEmpty() ||
            (!bus.IsNull() &&
             !source.SetReference(source.OwnerAccess(), asset, clip->bus, bus).IsOk())) {
            return false;
        }

        TestBulkSource bulk;
        clip->platformData = bulk.Add(1, platform);
        clip->channelCount = 1;
        clip->sampleRate = engine_audio_test::TestRate;
        clip->frameCount = frames;
        objects[id] = asset;
        return WriteFile(id, &bulk);
    }

    // 메타와 청크 0은 패키지에, payload는 sidecar에 둔 clip이다(쿠킹 결과와 같은 배치 — 3.46.2절).
    bool MakeStreamClip() noexcept {
        const Array<uint8> platform = engine_audio_test::ConstantPlatformData(
            env.allocator, PreparationClipLevel, StreamClipFrames, true);
        const engine_audio_test::PlatformSplit split = engine_audio_test::SplitOf(platform.View());
        const ObjectHandle asset = Make<SoundClip>(StreamClipAsset, TypeIdOf<SoundClip>());
        SoundClip* clip = Pointer<SoundClip>(*env.source, asset);
        if (clip == nullptr || split.prefixBytes == 0 || split.prefixBytes >= platform.Size()) {
            return false;
        }

        TestBulkSource bulk;
        clip->platformData = bulk.Add(1, platform.View().Slice(0, split.prefixBytes));
        clip->streamedPayload =
            bulk.Add(2, platform.View().Slice(split.metaBytes, platform.Size() - split.metaBytes),
                     PackageBulkPlacement::Sidecar);
        clip->channelCount = 1;
        clip->sampleRate = engine_audio_test::TestRate;
        clip->frameCount = StreamClipFrames;
        objects[StreamClipAsset] = asset;
        return WriteFile(StreamClipAsset, &bulk);
    }

    bool MakeLine() noexcept {
        ObjectRegistry& source = *env.source;
        const ObjectHandle asset = Make<DialogueLine>(LineAsset, TypeIdOf<DialogueLine>());
        const bool linked = WithBorrow<DialogueLine>(source, asset, [&](DialogueLine& line) {
            return source.AddElement(source.OwnerAccess(), asset, line.contexts).IsOk() &&
                   source
                       .SetElementReference(source.OwnerAccess(), asset, line.contexts, 0,
                                            line.contexts[0].clip, objects[ClipAsset])
                       .IsOk();
        });
        return linked && WriteFile(LineAsset, nullptr);
    }

    bool MakeBus() noexcept {
        ObjectRegistry& source = *env.source;
        const ObjectHandle preset =
            Make<BusConvolutionReverbPreset>(PresetAsset, TypeIdOf<BusConvolutionReverbPreset>());
        const bool impulse = WithBorrow<BusConvolutionReverbPreset>(
            source, preset, [&](BusConvolutionReverbPreset& value) {
                return source
                    .SetReference(source.OwnerAccess(), preset, value.impulseResponse,
                                  objects[ImpulseAsset])
                    .IsOk();
            });
        const ObjectHandle bus = Make<MixBus>(BusAsset, TypeIdOf<MixBus>());
        const bool effect = WithBorrow<MixBus>(source, bus, [&](MixBus& value) {
            return source.AddReference(source.OwnerAccess(), bus, value.effects, preset).IsOk();
        });
        objects[BusAsset] = bus;
        return impulse && effect && WriteFile(PresetAsset, nullptr) && WriteFile(BusAsset, nullptr);
    }

    bool MakePlain() noexcept {
        const ObjectHandle asset = Make<TestAsset>(PlainAsset, TestAssetType());
        const bool linked = WithBorrow<TestAsset>(*env.source, asset, [&](TestAsset& plain) {
            return plain.soft.TryAssign(FixedId(BrokenAsset), StringView()).IsOk();
        });
        return linked && WriteFile(PlainAsset, nullptr);
    }

    bool MakeBank() noexcept {
        const ObjectHandle asset = Make<WaveTableBank>(BankAsset, TypeIdOf<WaveTableBank>());
        WaveTableBank* bank = Pointer<WaveTableBank>(*env.source, asset);
        WaveTableBankData data(env.allocator);
        Array<uint8> bytes(env.allocator);
        if (bank == nullptr || !EncodeWaveTableBankTables(data, bytes)) {
            return false;
        }

        TestBulkSource bulk;
        bank->tables = bulk.Add(1, bytes.View());
        objects[BankAsset] = asset;
        return WriteFile(BankAsset, &bulk);
    }

    bool MakeImpulse() noexcept {
        const ObjectHandle asset = Make<ImpulseResponse>(ImpulseAsset, TypeIdOf<ImpulseResponse>());
        ImpulseResponse* impulse = Pointer<ImpulseResponse>(*env.source, asset);
        if (impulse == nullptr) {
            return false;
        }

        float samples[PreparationImpulseFrames] = {1.0f};
        uint8 bytes[sizeof(samples)];
        memcpy(bytes, samples, sizeof(samples));
        TestBulkSource bulk;
        impulse->samples = bulk.Add(1, Span<const uint8>(bytes, sizeof(bytes)));
        impulse->channelCount = 1;
        impulse->sampleRate = engine_audio_test::TestRate;
        impulse->frameCount = PreparationImpulseFrames;
        objects[ImpulseAsset] = asset;
        return WriteFile(ImpulseAsset, &bulk);
    }

    // clipId와 bank를 쓰는 그래프다.
    bool MakeGraph(uint64 id, uint64 clipId) noexcept {
        ObjectRegistry& source = *env.source;
        const ObjectHandle asset = Make<SoundGraph>(id, TypeIdOf<SoundGraph>());
        const Array<uint8> program = PreparationProgram(env.allocator);
        TestBulkSource bulk;
        const bool linked =
            !program.IsEmpty() && WithBorrow<SoundGraph>(source, asset, [&](SoundGraph& graph) {
                graph.program = bulk.Add(1, program.View());
                return source
                           .AddReference(source.OwnerAccess(), asset, graph.clips, objects[clipId])
                           .IsOk() &&
                       source
                           .AddReference(source.OwnerAccess(), asset, graph.waveTableBanks,
                                         objects[BankAsset])
                           .IsOk();
            });
        return linked && WriteFile(id, &bulk);
    }

    // first와 second를 Hard로 가리키는, 사운드가 아닌 에셋이다.
    bool MakeHolder(uint64 id, ObjectHandle first, ObjectHandle second) noexcept {
        ObjectRegistry& source = *env.source;
        const ObjectHandle asset = Make<TestAsset>(id, TestAssetType());
        const bool linked = WithBorrow<TestAsset>(source, asset, [&](TestAsset& holder) {
            return source.AddReference(source.OwnerAccess(), asset, holder.hardList, first)
                       .IsOk() &&
                   source.AddReference(source.OwnerAccess(), asset, holder.hardList, second).IsOk();
        });
        return linked && WriteFile(id, nullptr);
    }

    bool Author() noexcept {
        const Array<uint8> platform = engine_audio_test::ConstantPlatformData(
            env.allocator, PreparationClipLevel, PreparationClipFrames);
        const Array<uint8> korean = engine_audio_test::ConstantPlatformData(
            env.allocator, -PreparationClipLevel, PreparationClipFrames);
        const Array<uint8> opus = OpusPlatformData(env.allocator);
        const uint8 garbage[64] = {1, 2, 3};
        if (!MakeClip(ClipAsset, platform.View()) || !MakeClip(KoreanClipAsset, korean.View()) ||
            !MakeClip(BrokenAsset, Span<const uint8>(garbage, sizeof(garbage))) ||
            !MakeClip(OpusClipAsset, opus.View()) ||
            !MakeClip(MismatchedAsset, platform.View(), PreparationClipFrames - 1) ||
            !MakeStreamClip() || !MakeBank() || !MakeImpulse() || !MakeBus() ||
            !MakeClip(RoutedClipAsset, platform.View(), PreparationClipFrames, objects[BusAsset]) ||
            !MakeGraph(GraphAsset, ClipAsset) || !MakeGraph(StreamGraphAsset, StreamClipAsset) ||
            !MakeLine() || !MakeHolder(HolderAsset, objects[ClipAsset], objects[ImpulseAsset]) ||
            !MakeHolder(MixedAsset, objects[ClipAsset], objects[BrokenAsset]) || !MakePlain()) {
            return false;
        }

        for (uint64 id = 1; id <= LastAsset; ++id) {
            LoaderNode& node = rig.scene.Add(id);
            node.cookedPackage = files[written[id]].View();
            node.cookedSidecar = sidecars[written[id]].View();
        }

        // 장면이 같은 id의 패키지를 다시 만들므로 원본을 놓는다.
        for (RootRef<Package>& package : packages) {
            package.Reset();
        }

        return true;
    }

    AssetLease Load(uint64 id) noexcept {
        AssetRequest request;
        request.id = FixedId(id);
        auto lease = rig.manager->LoadBlocking(request, "AudioDataPreparationTests");
        return lease ? Move(lease.Value()) : AssetLease();
    }

    template <class T>
    T* Loaded(uint64 id) noexcept {
        return Pointer<T>(rig.manager->Registry(), rig.AssetObject(id));
    }

    AssetEnv& env;
    // rig보다 오래 산다(AssetManager가 파괴될 때 파일을 닫는다).
    engine_audio_test::GateStreamedIo io;
    ManagerRig rig;
    AudioEngine audio;
    Array<Array<uint8>> files;
    Array<Array<uint8>> sidecars;
    usize written[LastAsset + 1] = {};
    RootRef<Package> packages[LastAsset + 1];
    // 다른 에셋이 가리키는 원본 객체다(만든 것만).
    ObjectHandle objects[LastAsset + 1];
};

// sound를 2D로 재생해 frames 프레임을 돌린다. 출력(왼쪽)의 최댓값과 마지막 프레임 값을 준다(실패면
// 음수).
struct PlayedLevels {
    float peak = -1.0f;
    float last = -1.0f;
};

PlayedLevels PlayFrames(AudioEngine& fixture, const SoundSourceRef& sound,
                        uint32 frames = 8) noexcept {
    PlayedLevels levels;
    Array<float> chunk(fixture.allocator);
    if (!chunk.TryResize(static_cast<usize>(engine_audio_test::PumpFrames) * 2) ||
        !fixture.audio->Play2D(sound)) {
        return levels;
    }

    for (uint32 frame = 0; frame < frames; ++frame) {
        levels.last = engine_audio_test::CapturePeak(fixture, chunk).left;
        levels.peak = levels.last > levels.peak ? levels.last : levels.peak;
    }

    // chunk가 없어지기 전에 캡처를 끈다.
    fixture.audio->Device()->NullOutput()->CaptureTo(Span<float>());
    return levels;
}

// OnPlay → Clip Player(clip = 입력 "Clip", loop면 clip 전체를 되풀이) → mono 출력 그래프의 재생
// 스냅숏이다(실패면 무효).
SoundSourceRef ClipParameterSound(Allocator& allocator, bool loop = false) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    auto player = builder.AddNode("Sound.ClipPlayer", mono);
    auto clip = builder.AddInput("Clip", SoundPinType::Clip, SoundValue::Of(SoundPinType::Clip));
    if (!player || !clip) {
        return SoundSourceRef{};
    }

    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0).IsOk() &&
                    builder.ConnectInput(clip.Value(), player.Value(), 2).IsOk() &&
                    builder.SetDefault(player.Value(), 5, SoundValue::Bool(loop)).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, player.Value(), 10).IsOk() &&
                    builder.ConnectFinished(player.Value(), 1).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(
        allocator, allocator, Move(built.Value()), engine_audio_test::TestRate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

} // namespace

// 그래프 하나를 준비하면 그 프로그램과 clip·bank가 함께 올라온다. 준비 전에는 재생 스냅숏이
// NotReady이고, 준비 뒤에는 만들어져 소리가 난다. 다시 불러도 같은 데이터다.
TEST(EngineAudio_PrepareGraphReachesClipsAndBanks) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetLease lease = scene.Load(GraphAsset);
    REQUIRE(lease.IsValid());
    AssetManager& assets = *scene.rig.manager;
    ObjectRegistry& registry = assets.Registry();
    SoundGraph* graph = scene.Loaded<SoundGraph>(GraphAsset);
    SoundClip* clip = scene.Loaded<SoundClip>(ClipAsset);
    WaveTableBank* bank = scene.Loaded<WaveTableBank>(BankAsset);
    REQUIRE(graph != nullptr && clip != nullptr && bank != nullptr);
    CHECK(graph->MakePlayable(env.allocator, registry, registry.OwnerAccess()).Error() ==
          ErrorCode::NotReady);

    auto sound = scene.audio.audio->MakeLoadedPlayable(assets, lease, env.allocator);
    REQUIRE(sound);
    CHECK(clip->HasCookedData() && bank->Data() && !graph->ProgramBytes().IsEmpty());
    CHECK(PlayFrames(scene.audio, sound.Value()).peak > PreparationAudibleLevel);

    const uint64 revision = clip->PcmRevision();
    const WaveTableBankData* tables = bank->Data().Get();
    REQUIRE(scene.audio.audio->PrepareAudioData(assets, lease));
    CHECK(clip->PcmRevision() == revision && bank->Data().Get() == tables);
    {
        // 준비 기록이 있는 재생은 의존을 다시 보지 않는다: 쓸 수 없게 고정한 clip이 있어도 만든다.
        // 준비를 직접 부르면 다시 보므로 Busy다.
        auto pin = registry.PinForEncode(registry.OwnerAccess(), scene.rig.AssetObject(ClipAsset));
        REQUIRE(pin);
        CHECK(scene.audio.audio->MakeLoadedPlayable(assets, lease, env.allocator));
        CHECK(scene.audio.audio->PrepareAudioData(assets, lease).Error() == ErrorCode::Busy);
    }

    REQUIRE(scene.audio.audio->PrepareAudioData(assets, lease));
    CHECK(clip->PcmRevision() == revision && bank->Data().Get() == tables);
    // 그래프를 거치지 않고 clip을 준비해도 이미 올린 데이터를 다시 올리지 않는다.
    AssetLease direct = scene.Load(ClipAsset);
    REQUIRE(direct.IsValid());
    REQUIRE(scene.audio.audio->PrepareAudioData(assets, direct));
    CHECK(clip->PcmRevision() == revision);
}

// 준비한 뒤에 그래프의 clip을 바꾸면, 다음 Pump 뒤의 재생이 새 clip을 준비해 소리가 난다. Pump
// 전에는 새 참조가 의존 목록에 없어 NotReady다.
TEST(EngineAudio_PrepareAgainAfterAReferenceChange) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    const AssetLease lease = scene.Load(GraphAsset);
    const AssetLease next = scene.Load(KoreanClipAsset);
    REQUIRE(lease.IsValid() && next.IsValid());
    AssetManager& assets = *scene.rig.manager;
    ObjectRegistry& registry = assets.Registry();
    AudioEngineSubsystem& audio = *scene.audio.audio;
    REQUIRE(audio.MakeLoadedPlayable(assets, lease, env.allocator));
    SoundClip* clip = scene.Loaded<SoundClip>(KoreanClipAsset);
    REQUIRE(clip != nullptr);
    CHECK(!clip->HasCookedData());

    REQUIRE(WithBorrow<SoundGraph>(registry, lease.Object(), [&](SoundGraph& graph) {
        return registry
            .SetReferenceAt(registry.OwnerAccess(), lease.Object(), graph.clips, 0, next.Object())
            .IsOk();
    }));
    CHECK(audio.MakeLoadedPlayable(assets, lease, env.allocator).Error() == ErrorCode::NotReady);
    CHECK(!clip->HasCookedData());

    REQUIRE(scene.rig.Settle());
    auto sound = audio.MakeLoadedPlayable(assets, lease, env.allocator);
    REQUIRE(sound);
    CHECK(clip->HasCookedData());
    CHECK(PlayFrames(scene.audio, sound.Value()).peak > PreparationAudibleLevel);

    // 다시 준비한 기록이 남아 다음 재생은 데이터를 다시 올리지 않는다.
    const uint64 revision = clip->PcmRevision();
    CHECK(audio.MakeLoadedPlayable(assets, lease, env.allocator));
    CHECK(clip->PcmRevision() == revision);
}

// 재생 값을 스스로 만드는 코드(행동 트리)는 준비만 부른다. 준비한 뒤에 바꾼 참조도 다음 Pump 뒤에
// 다시 부르면 새 clip이 올라와 스냅숏을 만들 수 있다.
TEST(EngineAudio_PrepareFollowsCurrentReferences) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    const AssetLease lease = scene.Load(GraphAsset);
    const AssetLease next = scene.Load(KoreanClipAsset);
    REQUIRE(lease.IsValid() && next.IsValid());
    AssetManager& assets = *scene.rig.manager;
    ObjectRegistry& registry = assets.Registry();
    AudioEngineSubsystem& audio = *scene.audio.audio;
    REQUIRE(audio.PrepareAudioData(assets, lease));
    SoundGraph* graph = scene.Loaded<SoundGraph>(GraphAsset);
    SoundClip* clip = scene.Loaded<SoundClip>(KoreanClipAsset);
    REQUIRE(graph != nullptr && clip != nullptr);

    REQUIRE(WithBorrow<SoundGraph>(registry, lease.Object(), [&](SoundGraph& asset) {
        return registry
            .SetReferenceAt(registry.OwnerAccess(), lease.Object(), asset.clips, 0, next.Object())
            .IsOk();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(!clip->HasCookedData());
    CHECK(graph->MakePlayable(env.allocator, registry, registry.OwnerAccess()).Error() ==
          ErrorCode::NotReady);

    REQUIRE(audio.PrepareAudioData(assets, lease));
    CHECK(clip->HasCookedData());
    auto sound = graph->MakePlayable(env.allocator, registry, registry.OwnerAccess());
    REQUIRE(sound);
    CHECK(PlayFrames(scene.audio, sound.Value()).peak > PreparationAudibleLevel);
}

// 다시 준비해도 데이터가 없으면 NotReady이고, 다시 준비하다 실패하면 그 오류다. 어느 쪽이든 고치면
// 다음 재생이 된다.
TEST(EngineAudio_PrepareAgainFails) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    const AssetLease lease = scene.Load(ClipAsset);
    REQUIRE(lease.IsValid());
    AssetManager& assets = *scene.rig.manager;
    AudioEngineSubsystem& audio = *scene.audio.audio;
    SoundClip* clip = scene.Loaded<SoundClip>(ClipAsset);
    REQUIRE(clip != nullptr);

    // 데이터가 없는 clip은 처음 재생할 때도 NotReady이고, 데이터가 생기면 다음 재생이 된다.
    const BulkDataRef cooked = clip->platformData;
    clip->platformData = BulkDataRef{};
    CHECK(audio.MakeLoadedPlayable(assets, lease, env.allocator).Error() == ErrorCode::NotReady);
    clip->platformData = cooked;
    REQUIRE(audio.MakeLoadedPlayable(assets, lease, env.allocator));

    // 필드가 올린 데이터와 어긋나면 재생 값이 NotReady이고, 다시 올리면 CorruptData다.
    clip->frameCount = PreparationClipFrames - 1;
    CHECK(audio.MakeLoadedPlayable(assets, lease, env.allocator).Error() == ErrorCode::CorruptData);
    CHECK(audio.PrepareAudioData(assets, lease).Error() == ErrorCode::CorruptData);

    // 쿠킹 데이터가 없는 clip은 준비할 것이 없다. 되풀이해 불러도 같다.
    clip->platformData = BulkDataRef{};
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(audio.MakeLoadedPlayable(assets, lease, env.allocator).Error() ==
              ErrorCode::NotReady);
    }

    clip->platformData = cooked;
    clip->frameCount = PreparationClipFrames;
    CHECK(audio.MakeLoadedPlayable(assets, lease, env.allocator));
}

// 사운드가 아닌 에셋을 준비하면 그것이 가리키는 clip과 임펄스 응답이 올라온다. 그 에셋으로 재생하려
// 하면 TypeMismatch다. 무효 lease는 StaleHandle이다.
TEST(EngineAudio_PrepareNonSoundAsset) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetLease lease = scene.Load(HolderAsset);
    REQUIRE(lease.IsValid());
    AssetManager& assets = *scene.rig.manager;
    CHECK(scene.audio.audio->MakeLoadedPlayable(assets, lease, env.allocator).Error() ==
          ErrorCode::TypeMismatch);
    SoundClip* clip = scene.Loaded<SoundClip>(ClipAsset);
    ImpulseResponse* impulse = scene.Loaded<ImpulseResponse>(ImpulseAsset);
    REQUIRE(clip != nullptr && impulse != nullptr);
    CHECK(!clip->HasCookedData());

    REQUIRE(scene.audio.audio->PrepareAudioData(assets, lease));
    CHECK(clip->HasCookedData() && impulse->Samples());
    CHECK(scene.audio.audio->PrepareAudioData(assets, AssetLease()).Error() ==
          ErrorCode::StaleHandle);
}

// 언어별 판: ko로 로드한 그래프는 ko 판 clip을 가리킨다. 로드 뒤 언어를 바꿔도 준비는 그 판에 하고
// 재생된다(원본 clip은 로드되지 않는다).
TEST(EngineAudio_PrepareKeepsLoadedCulture) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetManager& assets = *scene.rig.manager;
    auto korean = CultureTag::Parse("ko");
    auto english = CultureTag::Parse("en");
    REQUIRE(korean && english);
    REQUIRE(assets.SetAssetCulture(korean.Value()));
    AssetLease lease = scene.Load(GraphAsset);
    REQUIRE(lease.IsValid());
    REQUIRE(assets.SetAssetCulture(english.Value()));
    CHECK(!scene.rig.IsLoaded(ClipAsset));

    Array<AssetLease> direct(env.allocator);
    REQUIRE(assets.AppendLoadedHardDependencies(lease, direct));
    REQUIRE(direct.Size() == 2);
    CHECK(direct[0].Asset() == FixedId(KoreanClipAsset) ||
          direct[1].Asset() == FixedId(KoreanClipAsset));
    direct.Clear();

    auto sound = scene.audio.audio->MakeLoadedPlayable(assets, lease, env.allocator);
    REQUIRE(sound);
    SoundClip* clip = scene.Loaded<SoundClip>(KoreanClipAsset);
    REQUIRE(clip != nullptr);
    CHECK(clip->HasCookedData() && !scene.rig.IsLoaded(ClipAsset));
    CHECK(PlayFrames(scene.audio, sound.Value()).peak > PreparationAudibleLevel);
}

// 손상 데이터는 그 오류이고 준비한 것으로 적지 않는다(다시 불러도 같은 오류). 다른 에셋의 준비에는
// 영향이 없다.
TEST(EngineAudio_PrepareCorruptClipFails) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetManager& assets = *scene.rig.manager;
    AssetLease broken = scene.Load(BrokenAsset);
    AssetLease good = scene.Load(ClipAsset);
    REQUIRE(broken.IsValid() && good.IsValid());
    for (uint32 attempt = 0; attempt < 2; ++attempt) {
        CHECK(scene.audio.audio->MakeLoadedPlayable(assets, broken, env.allocator).Error() ==
              ErrorCode::CorruptData);
    }

    CHECK(scene.audio.audio->MakeLoadedPlayable(assets, good, env.allocator));
}

// 의존 가운데 하나가 손상이면 그 오류이고, 먼저 올린 의존의 데이터는 그대로 둔다.
TEST(EngineAudio_PrepareKeepsEarlierDataOnFailure) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetLease lease = scene.Load(MixedAsset);
    REQUIRE(lease.IsValid());
    CHECK(scene.audio.audio->PrepareAudioData(*scene.rig.manager, lease).Error() ==
          ErrorCode::CorruptData);
    SoundClip* clip = scene.Loaded<SoundClip>(ClipAsset);
    SoundClip* broken = scene.Loaded<SoundClip>(BrokenAsset);
    REQUIRE(clip != nullptr && broken != nullptr);
    CHECK(clip->HasCookedData() && !broken->HasCookedData());
}

// 데이터를 고친 뒤 다시 부르면 성공한다(실패를 준비한 것으로 적지 않는다).
TEST(EngineAudio_PrepareSucceedsAfterFix) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetManager& assets = *scene.rig.manager;
    AssetLease lease = scene.Load(MismatchedAsset);
    REQUIRE(lease.IsValid());
    CHECK(scene.audio.audio->PrepareAudioData(assets, lease).Error() == ErrorCode::CorruptData);
    SoundClip* clip = scene.Loaded<SoundClip>(MismatchedAsset);
    REQUIRE(clip != nullptr);
    CHECK(!clip->HasCookedData());
    clip->frameCount = PreparationClipFrames;
    CHECK(scene.audio.audio->PrepareAudioData(assets, lease));
    CHECK(clip->HasCookedData());
}

// 그 codec의 디코더가 없는 실행이면 NotFound다(AudioOpus 등록부가 없다).
TEST(EngineAudio_PrepareWithoutDecoder) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(!scene.audio.audio->DecoderTable().Contains(audio::AudioCodecId::Opus));
    AssetLease lease = scene.Load(OpusClipAsset);
    REQUIRE(lease.IsValid());
    CHECK(scene.audio.audio->PrepareAudioData(*scene.rig.manager, lease).Error() ==
          ErrorCode::NotFound);
}

// 스트리밍 clip: sidecar를 열고, 첫 청크 뒤의 소리도 나온다.
TEST(EngineAudio_PrepareStreamedClip) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetLease lease = scene.Load(StreamClipAsset);
    REQUIRE(lease.IsValid());
    auto sound = scene.audio.audio->MakeLoadedPlayable(*scene.rig.manager, lease, env.allocator);
    REQUIRE(sound);
    SoundClip* clip = scene.Loaded<SoundClip>(StreamClipAsset);
    REQUIRE(clip != nullptr && clip->Stream());
    CHECK(clip->Stream()->Streamed());
    const PlayedLevels levels = PlayFrames(scene.audio, sound.Value(), StreamPlayFrames);
    CHECK(levels.last > PreparationAudibleLevel);
    const AudioChunkCacheStats stats = scene.audio.audio->ChunkCacheStats();
    CHECK(stats.reads > 0 && stats.readFailures == 0);
}

// 스트리밍 clip을 쓰는 그래프: 의존의 sidecar를 그 의존의 lease로 열어 준비하고, 청크 0 너머까지
// 끊기지 않고 소리가 난다(3.60.4a절). 재생 중에 엔진을 내리면 그래프 인스턴스와 청크 캐시가 쥔
// sidecar 참조가 종료 단계(CompleteInFlightWork)에서 모두 사라진다.
TEST(EngineAudio_PrepareStreamedClipInGraph) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetManager& assets = *scene.rig.manager;
    AssetLease lease = scene.Load(StreamGraphAsset);
    REQUIRE(lease.IsValid());
    auto sound = scene.audio.audio->MakeLoadedPlayable(assets, lease, env.allocator);
    REQUIRE(sound);
    SoundClip* clip = scene.Loaded<SoundClip>(StreamClipAsset);
    REQUIRE(clip != nullptr && clip->Stream());
    CHECK(clip->Stream()->Streamed());
    const uint64 references = clip->Stream().UseCount();
    const PlayedLevels levels = PlayFrames(scene.audio, sound.Value(), StreamPlayFrames);
    CHECK(levels.last > PreparationAudibleLevel);
    CHECK(clip->Stream().UseCount() > references);
    const AudioChunkCacheStats cache = scene.audio.audio->ChunkCacheStats();
    CHECK(cache.reads > 0 && cache.readFailures == 0);
    const AudioControlStats stats = scene.audio.audio->ControlStats();
    CHECK(stats.graphVoices == 1);
    CHECK(stats.graphClipUnsupported == 0 && stats.graphClipStarvedFrames == 0 &&
          stats.graphClipStreamFailures == 0);

    // 서브시스템은 아직 살아 있다(장치와 믹서를 부수기 전에 놓아야 한다).
    scene.audio.audio->BeginShutdown(scene.audio.engine);
    REQUIRE(scene.audio.audio->CompleteInFlightWork(scene.audio.engine));
    CHECK(clip->Stream().UseCount() == references);
    CHECK(scene.audio.audio->ChunkCacheStats().entries == 0);
}

// 엔진 청크 캐시로 sidecar clip 전체를 되풀이해도 이음매에서 끊기지 않는다(미리 읽기가 사용 pin으로
// 바뀌고, 쥔 pin이 상한을 넘지 않는다).
TEST(EngineAudio_PrepareStreamedClipLoops) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AudioEngineSubsystem& audio = *scene.audio.audio;
    AssetLease lease = scene.Load(StreamClipAsset);
    REQUIRE(lease.IsValid());
    REQUIRE(audio.PrepareAudioData(*scene.rig.manager, lease));
    SoundClip* clip = scene.Loaded<SoundClip>(StreamClipAsset);
    const SoundSourceRef sound = ClipParameterSound(env.allocator, true);
    REQUIRE(clip != nullptr && sound.IsValid());
    const PlaybackHandle handle = audio.Play2D(sound).Value();
    REQUIRE(audio.SetClipParameter(handle, "Clip", clip));
    constexpr uint32 LoopRounds = 3;
    REQUIRE(scene.audio.Frames(LoopRounds * StreamClipFrames / engine_audio_test::PumpFrames));

    const AudioControlStats stats = audio.ControlStats();
    CHECK(stats.graphVoices == 1);
    CHECK(stats.graphClipStarvedFrames == 0 && stats.graphClipStreamFailures == 0);
    CHECK(audio.ChunkCacheStats().reads > 0 && audio.ChunkCacheStats().readFailures == 0);
}

// 스트리밍 clip을 Clip 파라미터로 넣어도 청크 0 너머까지 소리가 난다. 읽기를 붙잡으면 무음으로
// 기다리고, 내보내면 이어진다.
TEST(EngineAudio_PrepareStreamedClipParameter) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AudioEngineSubsystem& audio = *scene.audio.audio;
    AssetLease lease = scene.Load(StreamClipAsset);
    REQUIRE(lease.IsValid());
    REQUIRE(audio.PrepareAudioData(*scene.rig.manager, lease));
    SoundClip* clip = scene.Loaded<SoundClip>(StreamClipAsset);
    const SoundSourceRef sound = ClipParameterSound(env.allocator);
    REQUIRE(clip != nullptr && sound.IsValid());
    Array<float> chunk(env.allocator);
    REQUIRE(chunk.TryResize(static_cast<usize>(engine_audio_test::PumpFrames) * 2));

    scene.io.hold = true;
    const PlaybackHandle handle = audio.Play2D(sound).Value();
    REQUIRE(audio.SetClipParameter(handle, "Clip", clip));
    float first = 0.0f;
    float last = 0.0f;
    for (uint32 frame = 0; frame < StreamPlayFrames; ++frame) {
        last = engine_audio_test::CapturePeak(scene.audio, chunk).left;
        first = last > first ? last : first;
    }

    CHECK(first > PreparationAudibleLevel && last == 0.0f);
    CHECK(audio.ControlStats().graphClipStarvedFrames > 0);
    CHECK(audio.ControlStats().graphVoices == 1);

    scene.io.hold = false;
    scene.io.Complete();
    for (uint32 frame = 0; frame < 4; ++frame) {
        last = engine_audio_test::CapturePeak(scene.audio, chunk).left;
    }

    scene.audio.audio->Device()->NullOutput()->CaptureTo(Span<float>());
    CHECK(last > PreparationAudibleLevel);
    CHECK(audio.ControlStats().graphClipStreamFailures == 0);
}

// 대사를 준비하면 문맥의 음성 clip이 올라와 그 대사로 재생 스냅숏을 만들 수 있다.
TEST(EngineAudio_PrepareDialogueVoice) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetManager& assets = *scene.rig.manager;
    AssetLease lease = scene.Load(LineAsset);
    REQUIRE(lease.IsValid());
    ObjectRegistry& registry = assets.Registry();
    DialogueLine* line = scene.Loaded<DialogueLine>(LineAsset);
    REQUIRE(line != nullptr);
    CHECK(line->MakePlayable(0, env.allocator, registry, registry.OwnerAccess()).Error() ==
          ErrorCode::NotReady);
    REQUIRE(scene.audio.audio->PrepareAudioData(assets, lease));
    auto sound = line->MakePlayable(0, env.allocator, registry, registry.OwnerAccess());
    REQUIRE(sound);
    CHECK(PlayFrames(scene.audio, sound.Value()).peak > PreparationAudibleLevel);
}

// clip이 나가는 버스의 컨볼루션 효과까지 따라가 임펄스 응답을 올린다(버스 스냅숏이 그 표본을 쓴다).
TEST(EngineAudio_PrepareBusEffectImpulse) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetLease lease = scene.Load(RoutedClipAsset);
    REQUIRE(lease.IsValid());
    ImpulseResponse* impulse = scene.Loaded<ImpulseResponse>(ImpulseAsset);
    REQUIRE(impulse != nullptr);
    // clip 데이터만 올리면 버스의 임펄스 응답이 없어 스냅숏을 만들지 못한다.
    AssetManager& assets = *scene.rig.manager;
    ObjectRegistry& registry = assets.Registry();
    SoundClip* clip = scene.Loaded<SoundClip>(RoutedClipAsset);
    auto package = assets.Loader().FindPackage(FixedId(RoutedClipAsset));
    REQUIRE(clip != nullptr && package);
    const Package* owner = Pointer<Package>(registry, package.Value());
    REQUIRE(owner != nullptr);
    REQUIRE(scene.audio.audio->LoadCookedClip(*clip, *owner, assets, lease));
    CHECK(!impulse->Samples());
    CHECK(clip->MakePlayable(env.allocator, registry, registry.OwnerAccess()).Error() ==
          ErrorCode::NotReady);
    CHECK(scene.audio.audio->MakeLoadedPlayable(assets, lease, env.allocator));
    CHECK(impulse->Samples());
}

// 사운드와 무관한 에셋은 할 일 없이 성공한다. Soft로 가리키는 사운드는 로드하지도 준비하지도
// 않는다.
TEST(EngineAudio_PrepareUnrelatedAsset) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetLease lease = scene.Load(PlainAsset);
    REQUIRE(lease.IsValid());
    CHECK(scene.audio.audio->PrepareAudioData(*scene.rig.manager, lease));
    CHECK(!scene.rig.IsLoaded(BrokenAsset));
}

// 처음 준비가 로드 완료 callback(Pump) 안이어도 된다. 에셋을 버린 뒤 다시 로드하면 새 객체에 다시
// 준비한다.
TEST(EngineAudio_PrepareInCallbackAndAfterReload) {
    AssetEnv env;
    PreparationScene scene(env);
    REQUIRE(scene.Prepare());
    AssetManager& assets = *scene.rig.manager;
    AudioEngineSubsystem& audio = *scene.audio.audio;
    ErrorCode seen = ErrorCode::NotReady;
    for (uint32 round = 0; round < 2; ++round) {
        AssetLease held;
        LoadTicket ticket = scene.rig.Request(GraphAsset);
        REQUIRE(ticket.IsValid());
        auto callback = AssetReadyCallback::TryCreate(
            env.allocator, [&](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
                if (!lease) {
                    seen = lease.Error();
                    return;
                }

                held = Move(lease.Value());
                auto made = audio.MakeLoadedPlayable(assets, held, env.allocator);
                seen = made ? ErrorCode::None : made.Error();
            });
        REQUIRE(callback);
        seen = ErrorCode::NotReady;
        REQUIRE(assets.OnReady(ticket, TaskLane::Game, Move(callback.Value())));
        REQUIRE(scene.rig.Settle());
        CHECK(seen == ErrorCode::None);
        SoundClip* clip = scene.Loaded<SoundClip>(ClipAsset);
        REQUIRE(clip != nullptr);
        CHECK(clip->HasCookedData());

        // 티켓과 lease를 놓아 내린다.
        held = AssetLease();
        ticket = LoadTicket();
        for (uint32 pump = 0;
             pump < 64 && (scene.rig.IsLoaded(GraphAsset) || scene.rig.IsLoaded(ClipAsset));
             ++pump) {
            REQUIRE(scene.rig.Pump());
        }

        REQUIRE(!scene.rig.IsLoaded(GraphAsset) && !scene.rig.IsLoaded(ClipAsset));
    }
}

} // namespace audio_data_preparation_tests_file
