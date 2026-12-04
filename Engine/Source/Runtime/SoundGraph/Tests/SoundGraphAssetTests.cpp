#include <Audio/AudioBuffer.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/SoundClip.generated.h>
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
// PCM이면 같은 팩토리, 팩토리 생성기는 clip을 재생한다.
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

} // namespace sound_graph_asset_tests_file
