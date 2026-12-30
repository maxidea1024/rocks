#include "CookedAudioSceneTestSupport.h"

#include <AudioAssets/SoundPcm.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <AudioAssets/WaveTableBankData.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioComponent.h>
#include <EngineAudio/SoundGraphParameter.generated.h>
#include <EngineAudio/SoundGraphParameter.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Platform/PlatformMath.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <World/Actor.generated.h>

// AU11g2 컴포넌트의 SoundGraph 파라미터 시험이다(Docs/Design/AudioSystem 3.63.15·3.63.16절 2). 값은
// 그래프의 출력 크기로, 이름과 타입이 맞는지는 graphParameterUnknown으로 본다.
using namespace rocks;

namespace audio_component_parameter_tests_file {

using namespace rocks::asset_test;
using namespace rocks::engine_audio_test;
using namespace rocks::soundgraph;

namespace {

constexpr uint64 LoudAsset = 1;
constexpr uint64 BrokenAsset = 2;
constexpr uint64 QuietAsset = 3;
constexpr uint64 BankAsset = 4;
constexpr uint64 LastAsset = BankAsset;
constexpr float LoudLevel = 0.5f;
constexpr float QuietLevel = 0.25f;
// bank의 한 표가 어디서나 내는 값이다.
constexpr float BankLevel = 0.25f;
// 그래프의 기본 clip 크기와 Level 입력의 기본값이다.
constexpr float GraphLevel = 0.8f;
constexpr float DefaultGain = 0.5f;
constexpr uint32 LongFrames = TestRate * 4;

// OnPlay → Clip Player(입력 Clip) → Gain(입력 Level + 입력 Bank의 값) → mono 출력이다. 빈 bank의
// 값은 0이다. 나머지 타입의 입력은 받는지만 본다.
SoundSourceRef ProbeGraph(Allocator& allocator) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    auto player = builder.AddNode("Sound.ClipPlayer", mono);
    auto gain = builder.AddNode("Sound.Gain", {});
    auto read = builder.AddNode("Sound.WaveTableBankEvaluate", {});
    auto sum = builder.AddNode("Sound.Add.Float", {});
    auto pcm = builder.AddClip(MakeConstantPcm(allocator, GraphLevel, LongFrames));
    if (!player || !gain || !read || !sum || !pcm) {
        return SoundSourceRef{};
    }

    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(pcm.Value());
    auto clip = builder.AddInput("Clip", SoundPinType::Clip, clipValue);
    auto level = builder.AddInput("Level", SoundPinType::Float, SoundValue::Float(DefaultGain));
    auto bank = builder.AddInput("Bank", SoundPinType::WaveTableBank,
                                 SoundValue::Of(SoundPinType::WaveTableBank));
    bool ok = clip && level && bank;
    const auto input = [&](StringView name, SoundPinType type) noexcept {
        ok = ok && builder.AddInput(name, type, SoundValue::Of(type)).IsOk();
    };
    input("Int", SoundPinType::Int);
    input("Bool", SoundPinType::Bool);
    input("Time", SoundPinType::Time);
    input("String", SoundPinType::String);
    input("Floats", SoundPinType::FloatArray);
    input("Ints", SoundPinType::IntArray);
    input("Bools", SoundPinType::BoolArray);
    input("Times", SoundPinType::TimeArray);
    input("Strings", SoundPinType::StringArray);
    input("Clips", SoundPinType::ClipArray);
    input("Banks", SoundPinType::WaveTableBankArray);
    input("Go", SoundPinType::Trigger);
    ok = ok && builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0).IsOk() &&
         builder.ConnectInput(clip.Value(), player.Value(), 2).IsOk() &&
         builder.Connect(player.Value(), 10, gain.Value(), 0).IsOk() &&
         builder.ConnectInput(bank.Value(), read.Value(), 0).IsOk() &&
         builder.ConnectInput(level.Value(), sum.Value(), 0).IsOk() &&
         builder.Connect(read.Value(), 0, sum.Value(), 1).IsOk() &&
         builder.Connect(sum.Value(), 0, gain.Value(), 1).IsOk() &&
         builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
         builder.ConnectOutput(0, gain.Value(), 0).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        return SoundSourceRef{};
    }

    auto factory = SharedPtr<SoundGraphGeneratorFactory>::TryMake(allocator, allocator,
                                                                  Move(built.Value()), TestRate);
    if (!factory) {
        return SoundSourceRef{};
    }

    SoundPlayable playable;
    playable.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    auto sound = SoundSourceRef::TryCreate(allocator, playable);
    return sound ? sound.Value() : SoundSourceRef{};
}

struct ParameterScene : CookedAudioScene {
    explicit ParameterScene(AssetEnv& sceneEnv, bool output = true) noexcept
        : CookedAudioScene(sceneEnv, output), saved(sceneEnv.allocator) {
    }

    bool Prepare() noexcept {
        if (!PrepareTypes()) {
            return false;
        }

        const Array<uint8> loud = ConstantPlatformData(env.allocator, LoudLevel, LongFrames);
        const Array<uint8> quiet = ConstantPlatformData(env.allocator, QuietLevel, LongFrames);
        const uint8 garbage[64] = {1, 2, 3};
        if (!AddClip(LoudAsset, loud.View(), LongFrames) ||
            !AddClip(BrokenAsset, Span<const uint8>(garbage, sizeof(garbage)), LongFrames) ||
            !AddClip(QuietAsset, quiet.View(), LongFrames) || !AddBank() ||
            !StartWorld("AudioComponentParameter", LastAsset)) {
            return false;
        }

        graph = ProbeGraph(env.allocator);
        auto actor = world->SpawnActorDeferred<Actor>();
        auto added = actor ? world->AddComponent<AudioComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        if (!graph.IsValid() || !added) {
            return false;
        }

        component = added.Value();
        return On([&](AudioComponent& value) noexcept {
                   value.autoActivate = false;
                   value.allowSpatialization = false;
                   return value.SetSound(graph).IsOk();
               }) &&
               world->FinishSpawning(actor.Value()).IsOk();
    }

    // 값이 BankLevel인 표 하나를 가진 bank다.
    bool AddBank() noexcept {
        WaveTableBankData data(env.allocator);
        audio::WaveTableData table(env.allocator);
        const float samples[] = {BankLevel, BankLevel, BankLevel, BankLevel};
        Array<uint8> bytes(env.allocator);
        if (!table.Assign(audio::WaveTableBitDepth::Float, samples, BankLevel) ||
            !data.tables.TryPushBack(Move(table)) || !EncodeWaveTableBankTables(data, bytes)) {
            return false;
        }

        TestBulkSource bulk;
        return AddAsset<WaveTableBank>(
            BankAsset,
            [&](WaveTableBank& bank) noexcept { bank.tables = bulk.Add(1, bytes.View()); }, &bulk);
    }

    template <class Function>
    bool On(Function&& function) noexcept {
        return Ask<AudioComponent>(component, Forward<Function>(function));
    }

    // 저장할 파라미터 하나를 더한다.
    template <class Fill>
    void Add(StringView name, SoundGraphParameterType type, Fill&& fill) noexcept {
        SoundGraphParameter entry(env.allocator);
        CHECK(entry.name.TryAssign(name));
        entry.type = type;
        fill(entry);
        CHECK(saved.TryPushBack(Move(entry)));
    }

    void AddLevel(float level) noexcept {
        Add("Level", SoundGraphParameterType::Float,
            [&](SoundGraphParameter& entry) noexcept { entry.floatValue = level; });
    }

    void AddBankValue() noexcept {
        Add("Bank", SoundGraphParameterType::WaveTableBank,
            [&](SoundGraphParameter& entry) noexcept {
                CHECK(entry.bankValue.TryAssign(FixedId(BankAsset), StringView()));
            });
    }

    void AddClipValue(uint64 id) noexcept {
        Add("Clip", SoundGraphParameterType::Clip, [&](SoundGraphParameter& entry) noexcept {
            CHECK(entry.clipValue.TryAssign(FixedId(id), StringView()));
        });
    }

    // 지금까지 더한 것을 컴포넌트에 저장하고 비운다.
    void Save() noexcept {
        CHECK(On([&](AudioComponent& value) noexcept {
            return value.SetParameters(saved.View()).IsOk();
        }));
        saved.Clear();
    }

    bool Play() noexcept {
        return On([](AudioComponent& value) noexcept { return value.Play().IsOk(); });
    }

    bool SetLevel(float level) noexcept {
        return On([&](AudioComponent& value) noexcept {
            return value.SetFloatParameter("Level", level).IsOk();
        });
    }

    uint64 Unknown() noexcept {
        return audio.audio->ControlStats().graphParameterUnknown;
    }

    Array<SoundGraphParameter> saved;
    SoundSourceRef graph;
    ObjectHandle component;
};

} // namespace

// 저장된 값으로 시작한다. 첫 블록부터 그 값이라 기본값의 크기가 한 번도 들리지 않는다.
TEST(EngineAudioComponentParameters_SavedValuesFromFirstBlock) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    scene.AddLevel(0.25f);
    scene.Save();
    REQUIRE(scene.Play());
    for (uint32 frame = 0; frame < CookedSceneStartFrames; ++frame) {
        CHECK(scene.Level(1) < GraphLevel * 0.25f + CookedSceneLevelTolerance);
    }

    CHECK(scene.Hears(GraphLevel * 0.25f));
    CHECK(scene.Unknown() == 0);
}

// 코드 값은 저장된 값보다 먼저고, 다음 재생에도 남는다. 지우면 다음 재생부터 저장된 값이다.
TEST(EngineAudioComponentParameters_CodeValuesWinAndStay) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    scene.AddLevel(0.25f);
    scene.Save();
    CHECK(scene.SetLevel(0.75f));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * 0.75f));
    CHECK(scene.SetLevel(1.0f));
    CHECK(scene.Hears(GraphLevel));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel));
    CHECK(scene.On([](AudioComponent& value) noexcept {
        value.ResetParameters();
        return true;
    }));
    // 재생 중인 소리는 그대로다.
    CHECK(scene.Hears(GraphLevel));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * 0.25f));
    CHECK(scene.Unknown() == 0);
}

// 저장된 값을 바꾸면 재생 중인 소리에도 낸다. 재생 중 갱신을 끄면 다음 재생부터다.
TEST(EngineAudioComponentParameters_UpdatesWhilePlaying) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * DefaultGain));
    scene.AddLevel(0.25f);
    scene.Save();
    CHECK(scene.Hears(GraphLevel * 0.25f));

    CHECK(scene.On([](AudioComponent& value) noexcept {
        value.disableParameterUpdatesWhilePlaying = true;
        // 재생 중에 내지 않으므로 그래프에 없는 trigger도 세지 않는다.
        return value.TriggerParameter("Missing").IsOk();
    }));
    scene.AddLevel(0.75f);
    scene.Save();
    CHECK(scene.Hears(GraphLevel * 0.25f));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * 0.75f));
    CHECK(scene.SetLevel(1.0f));
    CHECK(scene.Hears(GraphLevel * 0.75f));
    CHECK(scene.Unknown() == 0);
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel));
}

// 저장된 항목을 지워도 재생 중인 그래프는 받은 값을 쓴다. 다음 재생부터 그래프의 기본값이다.
TEST(EngineAudioComponentParameters_RemovedValueStaysUntilNextPlay) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    scene.AddLevel(0.25f);
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * 0.25f));
    scene.Save();
    CHECK(scene.Hears(GraphLevel * 0.25f));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * DefaultGain));
}

// 같은 이름은 뒤의 것을 쓰고 빈 이름은 건너뛴다. 모르는 이름과 다른 타입은 센다. 그래프가 아닌
// 소리에는 보내지 않는다.
TEST(EngineAudioComponentParameters_NamesAndTypes) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    scene.AddLevel(1.0f);
    scene.AddLevel(0.25f);
    scene.Add("", SoundGraphParameterType::Float, [](SoundGraphParameter&) noexcept {});
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * 0.25f));
    CHECK(scene.Unknown() == 0);

    scene.Add("Missing", SoundGraphParameterType::Float, [](SoundGraphParameter&) noexcept {});
    scene.Add("Level", SoundGraphParameterType::Int, [](SoundGraphParameter&) noexcept {});
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * DefaultGain));
    const uint64 unknown = scene.Unknown();
    CHECK(unknown >= 2);

    CHECK(scene.On([&](AudioComponent& value) noexcept {
        return value
            .SetSound(MakeSound(env.allocator,
                                MakeConstantPcm(env.allocator, LoudLevel, LongFrames), false))
            .IsOk();
    }));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(LoudLevel));
    CHECK(scene.Unknown() == unknown);
}

// 모든 타입을 저장된 값과 코드 값으로 보낸다. 그래프가 모두 받는다.
TEST(EngineAudioComponentParameters_EveryType) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    using Type = SoundGraphParameterType;
    scene.AddLevel(0.25f);
    scene.Add("Int", Type::Int, [](SoundGraphParameter& e) noexcept { e.intValue = 3; });
    scene.Add("Bool", Type::Bool, [](SoundGraphParameter& e) noexcept { e.boolValue = true; });
    scene.Add("Time", Type::Time, [](SoundGraphParameter& e) noexcept { e.timeValue = 0.5; });
    scene.Add("String", Type::String,
              [](SoundGraphParameter& e) noexcept { CHECK(e.stringValue.TryAssign("Gravel")); });
    scene.AddClipValue(LoudAsset);
    scene.Add("Bank", Type::WaveTableBank, [](SoundGraphParameter&) noexcept {});
    scene.Add("Floats", Type::FloatArray,
              [](SoundGraphParameter& e) noexcept { CHECK(e.floatArray.TryPushBack(1.0f)); });
    scene.Add("Ints", Type::IntArray,
              [](SoundGraphParameter& e) noexcept { CHECK(e.intArray.TryPushBack(1)); });
    scene.Add("Bools", Type::BoolArray,
              [](SoundGraphParameter& e) noexcept { CHECK(e.boolArray.TryPushBack(true)); });
    scene.Add("Times", Type::TimeArray,
              [](SoundGraphParameter& e) noexcept { CHECK(e.timeArray.TryPushBack(1.0)); });
    scene.Add("Strings", Type::StringArray, [&](SoundGraphParameter& e) noexcept {
        String text(env.allocator);
        CHECK(text.TryAssign("Grass"));
        CHECK(e.stringArray.TryPushBack(Move(text)));
    });
    scene.Add("Clips", Type::ClipArray, [&](SoundGraphParameter& e) noexcept {
        CHECK(e.clipArray.TryPushBack(scene.Ref<SoundClip>(LoudAsset)));
        CHECK(e.clipArray.TryPushBack(scene.Ref<SoundClip>(0)));
    });
    scene.Add("Banks", Type::WaveTableBankArray, [](SoundGraphParameter&) noexcept {});
    scene.Save();
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Play());
    CHECK(scene.Hears(LoudLevel * 0.25f));
    CHECK(scene.Unknown() == 0);

    CHECK(scene.On([](AudioComponent& value) noexcept {
        const float floats[] = {0.5f, 1.0f};
        const int32 ints[] = {1, 2};
        const bool bools[] = {true, false};
        const double times[] = {0.25};
        const StringView texts[] = {"a", "b"};
        const SoundClip* const clips[] = {nullptr};
        const WaveTableBank* const banks[] = {nullptr};
        return value.SetIntParameter("Int", 4).IsOk() &&
               value.SetBoolParameter("Bool", false).IsOk() &&
               value.SetTimeParameter("Time", 1.0).IsOk() &&
               value.SetStringParameter("String", "Snow").IsOk() &&
               value.SetWaveTableBankParameter("Bank", nullptr).IsOk() &&
               value.SetFloatArrayParameter("Floats", floats).IsOk() &&
               value.SetIntArrayParameter("Ints", ints).IsOk() &&
               value.SetBoolArrayParameter("Bools", bools).IsOk() &&
               value.SetTimeArrayParameter("Times", times).IsOk() &&
               value.SetStringArrayParameter("Strings", texts).IsOk() &&
               value.SetClipArrayParameter("Clips", clips).IsOk() &&
               value.SetWaveTableBankArrayParameter("Banks", banks).IsOk() &&
               value.TriggerParameter("Go").IsOk();
    }));
    REQUIRE(scene.audio.Frames(CookedSceneStartFrames));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(LoudLevel * 0.25f));
    CHECK(scene.Unknown() == 0);
    // 코드로 비운 clip이 저장된 clip을 이긴다.
    CHECK(scene.On([](AudioComponent& value) noexcept {
        return value.SetClipParameter("Clip", nullptr).IsOk();
    }));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(0.0f));
}

// 에셋 값은 로드가 끝나야 재생을 시작한다. 실패한 에셋은 빈 값이고 재생은 시작한다.
TEST(EngineAudioComponentParameters_AssetsLoadFirst) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    scene.AddClipValue(LoudAsset);
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(0.0f));
    CHECK(scene.On([](AudioComponent& value) noexcept {
        return value.IsAssetLoadPending() && value.IsPlaying();
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.Hears(LoudLevel * DefaultGain));
    CHECK(scene.Loader().Stats().held == 1);

    scene.AddClipValue(BrokenAsset);
    scene.AddLevel(1.0f);
    scene.Save();
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Play());
    CHECK(scene.Hears(0.0f));
    CHECK(scene.On([](AudioComponent& value) noexcept { return value.IsPlaying(); }));

    // 파라미터를 비우면 요청을 놓는다.
    scene.Save();
    CHECK(scene.Loader().Stats().held == 0);
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * DefaultGain));
}

// bank 에셋의 표가 그래프에 간다. 값만 바꾼 저장은 에셋을 다시 로드하지 않는다.
TEST(EngineAudioComponentParameters_BankAssetAndValueOnlyChange) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    scene.AddBankValue();
    scene.AddClipValue(LoudAsset);
    scene.Save();
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Play());
    CHECK(scene.Hears(LoudLevel * (DefaultGain + BankLevel)));
    const auto requests = scene.Loader().Stats().requests;
    CHECK(requests == 2);

    scene.AddLevel(0.25f);
    scene.AddBankValue();
    scene.AddClipValue(LoudAsset);
    scene.Save();
    CHECK(scene.On([](AudioComponent& value) noexcept { return !value.IsAssetLoadPending(); }));
    CHECK(scene.Loader().Stats().requests == requests);
    CHECK(scene.Hears(LoudLevel * (0.25f + BankLevel)));

    // 참조가 하나라도 바뀌면 다시 로드하고, 그동안 재생 중인 소리는 그대로다.
    scene.AddLevel(0.25f);
    scene.AddBankValue();
    scene.AddClipValue(QuietAsset);
    scene.Save();
    CHECK(scene.On([](AudioComponent& value) noexcept { return value.IsAssetLoadPending(); }));
    CHECK(scene.Hears(LoudLevel * (0.25f + BankLevel)));
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Play());
    CHECK(scene.Hears(QuietLevel * (0.25f + BankLevel)));
    CHECK(scene.Unknown() == 0);
}

// 레벨에 저장한 값은 맵을 열 때 로드되고 그대로 재생에 쓰인다.
TEST(EngineAudioComponentParameters_LoadedFromLevel) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    scene.AddLevel(0.25f);
    scene.AddBankValue();
    scene.AddClipValue(LoudAsset);
    scene.Add("Names", SoundGraphParameterType::StringArray, [&](SoundGraphParameter& e) noexcept {
        String text(env.allocator);
        CHECK(text.TryAssign("Grass"));
        CHECK(e.stringArray.TryPushBack(Move(text)));
    });
    const ObjectHandle level = scene.OpenMainLevel([&](World& author, ObjectHandle map) noexcept {
        SpawnParams params;
        params.level = map;
        auto actor = author.SpawnActor<Actor>(params);
        auto added = actor ? author.AddComponent<AudioComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        bool saved = false;
        return added &&
               author
                   .With<AudioComponent>(added.Value(),
                                         [&](AudioComponent& value) noexcept {
                                             value.autoActivate = false;
                                             value.allowSpatialization = false;
                                             saved = value.SetParameters(scene.saved.View()).IsOk();
                                         })
                   .IsOk() &&
               saved;
    });
    REQUIRE(!level.IsNull());
    scene.component = scene.world->FindComponent<AudioComponent>(scene.FirstActor(level));
    REQUIRE(!scene.component.IsNull());
    CHECK(scene.On([&](AudioComponent& value) noexcept {
        const Span<const SoundGraphParameter> loaded = value.Parameters();
        return value.IsAssetLoadPending() && loaded.Size() == scene.saved.Size() &&
               loaded[0].name.View() == StringView("Level") && loaded[0].floatValue == 0.25f &&
               loaded[1].bankValue.asset == FixedId(BankAsset) &&
               loaded[2].clipValue.asset == FixedId(LoudAsset) &&
               loaded[3].type == SoundGraphParameterType::StringArray &&
               loaded[3].stringArray.Size() == 1 &&
               loaded[3].stringArray[0].View() == StringView("Grass");
    }));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.On([&](AudioComponent& value) noexcept {
        return !value.IsAssetLoadPending() && value.SetSound(scene.graph).IsOk() &&
               value.Play().IsOk();
    }));
    CHECK(scene.Hears(LoudLevel * (0.25f + BankLevel)));
}

// 에셋 자리보다 참조가 많으면 앞의 것만 로드한다. 뒤의 것은 빈 값이고 재생은 시작한다.
TEST(EngineAudioComponentParameters_AssetLimit) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    const auto fill = [&](uint32 count) noexcept {
        scene.Add("Clips", SoundGraphParameterType::ClipArray,
                  [&](SoundGraphParameter& e) noexcept {
                      for (uint32 index = 0; index < count; ++index) {
                          CHECK(e.clipArray.TryPushBack(scene.Ref<SoundClip>(QuietAsset)));
                      }
                  });
        scene.AddClipValue(LoudAsset);
        scene.Save();
    };
    // 마지막 자리의 참조까지는 제 에셋을 받는다.
    fill(ComponentSoundParameterAssetSlotCount - 1);
    CHECK(scene.Loader().Stats().requests == ComponentSoundParameterAssetSlotCount);
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Play());
    CHECK(scene.Hears(LoudLevel * DefaultGain));

    // 하나 더 많으면 뒤의 clip은 자리가 없어 빈 값이다.
    fill(ComponentSoundParameterAssetSlotCount);
    CHECK(scene.Loader().Stats().requests == 2 * ComponentSoundParameterAssetSlotCount);
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Play());
    CHECK(scene.Hears(0.0f));
    CHECK(scene.On([](AudioComponent& value) noexcept { return value.IsPlaying(); }));
    CHECK(scene.Unknown() == 0);
}

// 잘못된 인자는 거부하고 앞 값을 남긴다. 저장된 값이 잘못됐으면 그 값만 보내지 않는다.
TEST(EngineAudioComponentParameters_RejectsBadValues) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    const float infinity = platform::BitCast<float>(uint32{0x7f800000u});
    CHECK(scene.SetLevel(0.25f));
    CHECK(scene.On([&](AudioComponent& value) noexcept {
        const float values[] = {1.0f, infinity};
        Array<int32> many(env.allocator);
        return many.TryResize(MaxSoundGraphArray + 1).IsOk() &&
               value.SetFloatParameter("Level", infinity).Error() == ErrorCode::InvalidArgument &&
               value.SetFloatParameter("", 1.0f).Error() == ErrorCode::InvalidArgument &&
               value.SetTimeParameter("Time", static_cast<double>(infinity)).Error() ==
                   ErrorCode::InvalidArgument &&
               value.SetFloatArrayParameter("Floats", values).Error() ==
                   ErrorCode::InvalidArgument &&
               value.SetIntArrayParameter("Ints", many.View()).Error() ==
                   ErrorCode::InvalidArgument &&
               value.TriggerParameter("").Error() == ErrorCode::InvalidArgument;
    }));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * 0.25f));

    CHECK(scene.On([](AudioComponent& value) noexcept {
        value.ResetParameters();
        return true;
    }));
    scene.AddLevel(infinity);
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * DefaultGain));
}

// 소리를 내지 않는 실행에서도 부를 수 있고 에셋을 로드하지 않는다.
TEST(EngineAudioComponentParameters_SilentRun) {
    AssetEnv env;
    ParameterScene scene(env, false);
    REQUIRE(scene.Prepare());
    scene.AddClipValue(LoudAsset);
    scene.Save();
    CHECK(scene.SetLevel(1.0f));
    CHECK(scene.Play());
    CHECK(scene.Loader().Stats().requests == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// 편집을 되돌리면 재생 중인 소리도 옛 값으로 돌아간다.
TEST(EngineAudioComponentParameters_UndoSendsOldValues) {
    AssetEnv env;
    ParameterScene scene(env);
    REQUIRE(scene.Prepare());
    scene.AddLevel(0.25f);
    scene.Save();
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * 0.25f));

    World& world = *scene.world;
    auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<AudioComponent>());
    REQUIRE(type);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("parameters"), path));
    const Guid field = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), scene.component, field, before));
    scene.AddLevel(1.0f);
    scene.AddClipValue(LoudAsset);
    scene.Save();
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.Play());
    CHECK(scene.Hears(LoudLevel));

    const Guid fields[] = {field};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {scene.component, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    CHECK(scene.Loader().Stats().held == 0);
    // 나고 있는 소리의 Level이 바로 돌아온다. 되돌린 목록에 없는 clip은 다음 재생부터 기본값이다.
    CHECK(scene.Hears(LoudLevel * 0.25f));
    REQUIRE(scene.Play());
    CHECK(scene.Hears(GraphLevel * 0.25f));
}
#endif

} // namespace audio_component_parameter_tests_file
