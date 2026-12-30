#include <Audio/AudioBuffer.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/SoundPcm.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphModuleTypes.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <TestSupport/Test.h>

// AU10f4a SoundGraph 에셋 시험이다(Docs/Design/AudioSystem 3.57.18절): 프로그램 byte·clip 표(하드
// 참조)에서 재생 팩토리를 만든다. 프로그램이 없거나 clip PCM이 아직 없으면 NotReady, 같은 byte·같은
// PCM이면 같은 팩토리, 팩토리 생성기는 clip을 재생한다. WaveTable bank 표는 재생 스냅숏이 된다
// (3.57.47절 f10d3 — 칸 수 다름 InvalidArgument, 표 없는 bank NotReady).
using namespace rocks;
namespace sound_graph_asset_tests_file {

using namespace rocks::soundgraph;

namespace {

constexpr uint32 AssetClipFrames = 300;
constexpr float AssetClipValue = 0.25f;

struct AssetRig {
    explicit AssetRig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(static_cast<bool>(RegisterAudioAssetsTypes(registration)) &&
                     static_cast<bool>(RegisterSoundGraphTypes(registration))),
          objects(allocator, types, {0x534e444153535431ull, 1}) {
    }

    ~AssetRig() {
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister().IsOk());
    }

    template <class T>
    ObjectHandle Make() noexcept {
        auto made = objects.NewObject<T>(objects.OwnerAccess(), TypeIdOf<T>());
        return made ? made.Value().Handle() : ObjectHandle{};
    }

    TypeRegistry types;
    ModuleRegistration registration;
    bool registered = false;
    ObjectRegistry objects;
};

SharedPtr<const SoundPcm> ConstantClip(Allocator& allocator) noexcept {
    auto made = SoundPcm::TryAllocate(allocator, 1, AssetClipFrames, audio::DefaultMixSampleRate);
    if (!made) {
        platform::Fatal("Sound graph asset test clip was not allocated");
    }

    Span<float> samples = made.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < AssetClipFrames; ++frame) {
        samples[frame] = AssetClipValue;
    }

    return SharedPtr<const SoundPcm>(Move(made.Value()));
}

// OnPlay → Clip Player(mono, clip 칸 0) → 출력인 프로그램 byte다(PCM 없는 칸 — 컴파일 결과와 같다).
Array<uint8> PlayerProgramBytes(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    const uint32 player = builder.AddNode("Sound.ClipPlayer", mono).Value();
    SoundValue clip = SoundValue::Of(SoundPinType::Clip);
    clip.intValue = static_cast<int32>(builder.AddClipSlot().Value());
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player, 0).IsOk() &&
                    builder.SetDefault(player, 2, clip).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, player, 10).IsOk() &&
                    builder.ConnectFinished(player, 1).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    Array<uint8> bytes(allocator);
    if (!ok || !built || !WriteSoundGraphProgram(*built.Value(), bytes)) {
        platform::Fatal("Sound graph asset test program was not written");
    }

    return bytes;
}

// 사인 → 출력이고 bank 칸이 slots개인 프로그램 byte다.
Array<uint8> BankProgramBytes(Allocator& allocator, uint32 slots) noexcept {
    SoundGraphBuilder builder(allocator);
    const uint32 oscillator = builder.AddNode("Sound.Oscillator", SoundNodeSettings{}).Value();
    bool ok = builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
              builder.ConnectOutput(0, oscillator, 0).IsOk();
    for (uint32 slot = 0; slot < slots; ++slot) {
        ok = ok && builder.AddWaveTableBankSlot().IsOk();
    }

    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    Array<uint8> bytes(allocator);
    if (!ok || !built || !WriteSoundGraphProgram(*built.Value(), bytes)) {
        platform::Fatal("Sound graph asset test bank program was not written");
    }

    return bytes;
}

WaveTableBankRef EmptyBankData(Allocator& allocator) noexcept {
    auto made = SharedPtr<WaveTableBankData>::TryMake(allocator, allocator);
    if (!made) {
        platform::Fatal("Sound graph asset test bank data was not allocated");
    }

    return WaveTableBankRef(Move(made.Value()));
}

} // namespace

TEST(SoundGraph_AssetMakesPlayable) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle clip = rig.Make<SoundClip>();
    const ObjectHandle graph = rig.Make<SoundGraph>();
    REQUIRE(!clip.IsNull() && !graph.IsNull());
    auto graphBorrow = rig.objects.Resolve<SoundGraph>(access, graph);
    auto clipBorrow = rig.objects.Resolve<SoundClip>(access, clip);
    REQUIRE(graphBorrow && clipBorrow);
    SoundGraph& asset = *graphBorrow.Value().Get().Value();
    SoundClip& clipAsset = *clipBorrow.Value().Get().Value();

    // 프로그램 byte가 없으면 준비되지 않았다.
    CHECK(asset.MakePlayable(allocator, rig.objects, access).Error() == ErrorCode::NotReady);
    REQUIRE(asset.SetProgramBytes(PlayerProgramBytes(allocator).View()));
    REQUIRE(rig.objects.AddReference(access, graph, asset.clips, clip));
    // clip PCM이 아직 없으면 준비되지 않았다.
    CHECK(asset.MakePlayable(allocator, rig.objects, access).Error() == ErrorCode::NotReady);
    REQUIRE(clipAsset.SetPcm(ConstantClip(allocator)));

    auto made = asset.MakePlayable(allocator, rig.objects, access);
    REQUIRE(made);
    const SoundPlayable& playable = *made.Value().Get();
    REQUIRE(playable.generator);
    CHECK(!playable.pcm && !playable.stream && !playable.looping);
    SoundGeneratorFactory* factory = playable.generator.Get();
    REQUIRE(factory->AsSoundGraph() != nullptr);
    CHECK(factory->Channels() == 1);
    CHECK(factory->SampleRate() == audio::DefaultMixSampleRate);

    // 같은 byte·같은 PCM이면 같은 팩토리다.
    auto again = asset.MakePlayable(allocator, rig.objects, access);
    REQUIRE(again);
    CHECK(again.Value().Get()->generator.Get() == factory);

    // 생성기는 clip을 낸다(첫 frame부터 clip 값, 끝은 clip 길이).
    auto generator = factory->Create(allocator);
    REQUIRE(generator);
    auto buffer = audio::PlanarBuffer::TryCreate(1, AssetClipFrames, allocator);
    REQUIRE(buffer);
    generator.Value()->Generate(buffer.Value().View(AssetClipFrames));
    CHECK(buffer.Value().Channel(0)[0] == AssetClipValue);
    CHECK(generator.Value()->EndFrame() == AssetClipFrames);
}

// bank 표: 프로그램 칸 수와 다르면 InvalidArgument, 표가 없는 bank는 NotReady, 올라오면 표 순서의
// 스냅숏(같은 데이터 참조)이고 그 스냅숏으로만 그래프를 만든다.
TEST(SoundGraph_AssetWaveTableBanks) {
    SystemAllocator allocator;
    AssetRig rig(allocator);
    REQUIRE(rig.registered);
    const ObjectAccessContext& access = rig.objects.OwnerAccess();
    const ObjectHandle graph = rig.Make<SoundGraph>();
    const ObjectHandle first = rig.Make<WaveTableBank>();
    const ObjectHandle second = rig.Make<WaveTableBank>();
    REQUIRE(!graph.IsNull() && !first.IsNull() && !second.IsNull());
    auto graphBorrow = rig.objects.Resolve<SoundGraph>(access, graph);
    auto firstBorrow = rig.objects.Resolve<WaveTableBank>(access, first);
    auto secondBorrow = rig.objects.Resolve<WaveTableBank>(access, second);
    REQUIRE(graphBorrow && firstBorrow && secondBorrow);
    SoundGraph& asset = *graphBorrow.Value().Get().Value();
    REQUIRE(asset.SetProgramBytes(BankProgramBytes(allocator, 2).View()));
    REQUIRE(rig.objects.AddReference(access, graph, asset.waveTableBanks, second));
    CHECK(asset.MakePlayable(allocator, rig.objects, access).Error() == ErrorCode::InvalidArgument);
    REQUIRE(rig.objects.AddReference(access, graph, asset.waveTableBanks, first));
    CHECK(asset.MakePlayable(allocator, rig.objects, access).Error() == ErrorCode::NotReady);

    const WaveTableBankRef firstData = EmptyBankData(allocator);
    const WaveTableBankRef secondData = EmptyBankData(allocator);
    firstBorrow.Value().Get().Value()->SetData(firstData);
    secondBorrow.Value().Get().Value()->SetData(secondData);
    auto made = asset.MakePlayable(allocator, rig.objects, access);
    REQUIRE(made);
    const SoundPlayable& playable = *made.Value().Get();
    REQUIRE(playable.generatorWaveTableBanks);
    CHECK(playable.generatorWaveTableBanks->count == 2);
    CHECK(playable.generatorWaveTableBanks->banks[0].Get() == secondData.Get());
    CHECK(playable.generatorWaveTableBanks->banks[1].Get() == firstData.Get());

    SoundGraphGeneratorFactory* factory = playable.generator.Get()->AsSoundGraph();
    REQUIRE(factory != nullptr);
    CHECK(factory->CreateGraph(allocator, SoundNodeEnvironment{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(factory->CreateGraph(allocator, SoundNodeEnvironment{}, nullptr,
                               playable.generatorWaveTableBanks));
}

} // namespace sound_graph_asset_tests_file
