#include "AudioEngineTestSupport.h"

#include <AudioAssets/Modulation/ControlMixData.h>
#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/ConfigLoader.h>
#include <Config/ConfigReload.h>
#include <Config/ConsoleSettings.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/AudioEngineSettings.h>
#include <EngineAudio/ControlMixProfiles.h>
#include <EngineAudio/EngineAudioTypes.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <World/WorldTypes.h>

// AU13b 컨트롤 믹스 프로필 시험이다(Docs/Design/AudioSystem 3.65.3절): 저장소(왕복·바꾸기·지우기·
// 저장 실패 때 되돌리기·저장할 수 없는 실행·손으로 고친 파일·hot reload)와 엔진 쪽(켜진 믹스의 지금
// 값, 꺼지는 믹스의 에셋 값, 청한 순서, 끄는 동안 마치기, 불러와 켜기, 콘솔 명령)을 본다.
using namespace rocks;
namespace control_mix_profile_tests_file {

using namespace rocks::engine_audio_test;

namespace {

constexpr float Tolerance = 1e-4f;
// 저장한 값이 제어 쪽을 다녀와 파일에 닿기까지 넉넉한 프레임 수다.
constexpr uint32 SaveFrames = 4;
constexpr const char* UserFile = "User/Game/Config/Engine.json";
constexpr const char* UserConfigFolder = "User/Game/Config";

AssetId ProfileAsset(uint64 number) noexcept {
    AssetId id;
    id.value.high = 0x434d495850524f46ull;
    id.value.low = number;
    return id;
}

// 사용자 폴더가 있는 설정 문맥이다. 폴더는 시험이 끝나면 지운다.
struct ProfileConfig {
    explicit ProfileConfig() noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {0x434d5046ull, 1}, OptionsOf(names)), user(allocator) {
        REQUIRE(names.Initialize() && tree.Make());
        REQUIRE(RegisterWorldTypes(registration) && RegisterEngineAudioTypes(registration));
        user = tree.Path(allocator, "User");
        Reopen();
    }

    ~ProfileConfig() noexcept {
        context = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions OptionsOf(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    // 문맥을 새로 만들어 저장한 사용자 파일을 다시 읽는다.
    void Reopen() noexcept {
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.projectName = "Game";
        options.userDataDir = user.View();
        Reopen(options);
    }

    void Reopen(config::ConfigContextOptions options) noexcept {
        context = nullptr;
        options.releaseRules = false;
        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(made);
        context = Move(made.Value());
        REQUIRE(context->Initialize());
        REQUIRE(RegisterEngineAudioSettings(*context));
        REQUIRE(RegisterControlMixProfileSettings(*context));
        REQUIRE(config::LoadConfigFiles(*context, platform::PhysicalFileSystem()));
        REQUIRE(context->Sync());
        REQUIRE(context->CompleteStartup());
    }

    Result<void> Store(AssetId mix, uint32 index,
                       Span<const ControlMixProfileStage> stages) noexcept {
        return StoreControlMixProfile(*context, platform::PhysicalFileSystem(), mix, index, stages);
    }

    Result<void> Erase(AssetId mix, uint32 index) noexcept {
        return EraseControlMixProfile(*context, platform::PhysicalFileSystem(), mix, index);
    }

    const ControlMixProfile* Find(AssetId mix, uint32 index) const noexcept {
        return FindControlMixProfile(*context, mix, index);
    }

    // 단계 하나인 프로필의 목표다(없거나 단계 수가 다르면 -1).
    float OnlyValue(AssetId mix, uint32 index) const noexcept {
        const ControlMixProfile* profile = Find(mix, index);
        return profile != nullptr && profile->stages.Size() == 1 ? profile->stages[0].value : -1.0f;
    }

    SystemAllocator allocator;
    test::config::ScratchTree tree;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    String user;
    UniquePtr<config::ConfigContext> context;
};

ControlMixProfileStage StageOf(AssetId bus, float value) noexcept {
    return {.bus = bus, .value = value, .attackSeconds = 0.25f, .releaseSeconds = 0.5f};
}

// 에셋 bus(실행 중에 만든 것이면 null)의 버스 스냅숏이다.
ControlModulatorRef MakeBus(Allocator& allocator, uint64 key, AssetId asset) noexcept {
    auto made = SharedPtr<ControlModulatorData>::TryMake(allocator);
    if (!made) {
        return {};
    }

    ControlModulatorData& data = *made.Value();
    data.key = key;
    data.asset = asset;
    data.serial = NextControlModulationSerial();
    data.parameter = audio::DefaultControlParameter(audio::ControlParameterKind::Linear);
    return ControlModulatorRef(Move(made.Value()));
}

// 버스마다 목표가 value인 믹스 스냅숏이다. 이름은 "User"다.
ControlMixRef MakeMix(Allocator& allocator, uint64 key, AssetId asset,
                      Span<const ControlModulatorRef> buses, float value,
                      float release = 0.0f) noexcept {
    auto made = SharedPtr<ControlMixData>::TryMake(allocator);
    if (!made) {
        return {};
    }

    ControlMixData& data = *made.Value();
    data.key = key;
    data.asset = asset;
    data.serial = NextControlModulationSerial();
    for (const char letter : StringView("User")) {
        data.name[data.nameBytes++] = letter;
    }

    for (const ControlModulatorRef& bus : buses) {
        data.stages[data.stageCount++] = {
            .bus = bus, .value = value, .attackSeconds = 0.0f, .releaseSeconds = release};
    }

    return ControlMixRef(Move(made.Value()));
}

// 끝난 저장의 순서와 결과를 모은다.
struct SaveLog {
    ControlMixProfileCallback Callback(Allocator& allocator, uint32 number) noexcept {
        auto made = ControlMixProfileCallback::TryCreate(
            allocator, [this, number](ErrorCode error) noexcept {
                if (count < sizeof(numbers) / sizeof(numbers[0])) {
                    numbers[count] = number;
                    errors[count] = error;
                }

                ++count;
            });
        return made ? Move(made.Value()) : ControlMixProfileCallback{};
    }

    uint32 count = 0;
    uint32 numbers[4] = {};
    ErrorCode errors[4] = {};
};

float ValueOr(AudioEngine& fixture, uint64 key, float missing = -1.0f) noexcept {
    const Optional<float> value = fixture.audio->ControlValue(key);
    return value ? value.Value() : missing;
}

bool Near(float left, float right) noexcept {
    return platform::PlatformMath::Abs(left - right) < Tolerance;
}

struct ProfileTranscript final : config::ConsoleSink {
    explicit ProfileTranscript(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

constexpr uint64 MasterKey = 11;
constexpr uint64 MusicKey = 12;
constexpr uint64 MixKey = 21;

} // namespace

// 저장한 프로필은 파일을 다시 읽어도 같다. (믹스, 번호)마다 하나라 다시 저장하면 바뀌고, 지우면 그
// 것만 없어진다.
TEST(EngineAudio_ControlMixProfileStorage) {
    ProfileConfig rig;
    const AssetId mix = ProfileAsset(1);
    const AssetId other = ProfileAsset(2);
    const AssetId bus = ProfileAsset(10);
    CHECK(rig.Find(mix, 0) == nullptr);

    const ControlMixProfileStage two[] = {StageOf(bus, 0.75f), StageOf(ProfileAsset(11), 0.125f)};
    REQUIRE(rig.Store(mix, 0, Span<const ControlMixProfileStage>(two, 2)));
    const ControlMixProfileStage one[] = {StageOf(bus, 0.5f)};
    REQUIRE(rig.Store(mix, MaxControlMixProfileIndex, Span<const ControlMixProfileStage>(one, 1)));
    REQUIRE(rig.Store(other, 0, {}));

    rig.Reopen();
    const ControlMixProfile* saved = rig.Find(mix, 0);
    REQUIRE(saved != nullptr && saved->stages.Size() == 2);
    CHECK(saved->stages[0].bus == bus && saved->stages[0].value == 0.75f);
    CHECK(saved->stages[0].attackSeconds == 0.25f && saved->stages[0].releaseSeconds == 0.5f);
    CHECK(saved->stages[1].bus == ProfileAsset(11) && saved->stages[1].value == 0.125f);
    CHECK(rig.OnlyValue(mix, MaxControlMixProfileIndex) == 0.5f);
    REQUIRE(rig.Find(other, 0) != nullptr);
    CHECK(rig.Find(other, 0)->stages.IsEmpty());
    CHECK(rig.Find(other, 1) == nullptr);

    REQUIRE(rig.Store(mix, 0, Span<const ControlMixProfileStage>(one, 1)));
    CHECK(rig.OnlyValue(mix, 0) == 0.5f);
    REQUIRE(rig.Erase(mix, MaxControlMixProfileIndex));
    CHECK(rig.Erase(mix, MaxControlMixProfileIndex).Error() == ErrorCode::NotFound);

    rig.Reopen();
    CHECK(rig.OnlyValue(mix, 0) == 0.5f);
    CHECK(rig.Find(mix, MaxControlMixProfileIndex) == nullptr);
    CHECK(rig.Find(other, 0) != nullptr);
}

// 잘못된 인자와 상한이다. 있던 것을 바꾸는 저장은 상한에 걸리지 않는다.
TEST(EngineAudio_ControlMixProfileLimits) {
    ProfileConfig rig;
    CHECK(rig.Store(AssetId{}, 0, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.Store(ProfileAsset(1), MaxControlMixProfileIndex + 1, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.Erase(AssetId{}, 0).Error() == ErrorCode::InvalidArgument);

    // 하나씩 저장하면 파일을 256번 쓰므로 층 글로 한 번에 넣는다.
    StringBuilder<> text(rig.allocator);
    REQUIRE(text.TryAppend(R"({"AudioControlMixProfiles": {"profiles": [)"));
    for (uint32 index = 0; index < MaxControlMixProfiles; ++index) {
        REQUIRE(text.TryAppendFormat("{}{{\"mix\": \"{}\", \"index\": 0, \"stages\": []}}",
                                     index == 0 ? "" : ",", ProfileAsset(100 + index)));
    }

    REQUIRE(text.TryAppend("]}}"));
    REQUIRE(rig.context->AddLayerText(config::ConfigLayer::User, "full", "Engine", "<full>",
                                      text.View()));
    REQUIRE(rig.context->Sync());
    REQUIRE(rig.Find(ProfileAsset(100 + MaxControlMixProfiles - 1), 0) != nullptr);
    CHECK(rig.Store(ProfileAsset(1), 0, {}).Error() == ErrorCode::CapacityExceeded);
    const ControlMixProfileStage one[] = {StageOf(ProfileAsset(10), 0.5f)};
    REQUIRE(rig.Store(ProfileAsset(100), 0, Span<const ControlMixProfileStage>(one, 1)));
    CHECK(rig.OnlyValue(ProfileAsset(100), 0) == 0.5f);
}

// 파일을 쓰지 못하면 메모리의 값도 앞의 값으로 돌아간다. 고친 뒤에는 다시 저장된다.
TEST(EngineAudio_ControlMixProfileFailedSave) {
    ProfileConfig rig;
    const AssetId mix = ProfileAsset(1);
    const ControlMixProfileStage before[] = {StageOf(ProfileAsset(10), 0.5f)};
    const ControlMixProfileStage after[] = {StageOf(ProfileAsset(10), 0.25f)};
    REQUIRE(rig.Store(mix, 0, Span<const ControlMixProfileStage>(before, 1)));

    // 설정 폴더 자리에 파일을 두어 폴더를 만들지 못하게 한다.
    REQUIRE(rig.tree.Remove(UserFile));
    const String folder = rig.tree.Path(rig.allocator, UserConfigFolder);
    REQUIRE(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), folder.Data(),
                                          folder.ByteCount()));
    REQUIRE(rig.tree.Write(UserConfigFolder, "blocked"));
    CHECK(!rig.Store(mix, 0, Span<const ControlMixProfileStage>(after, 1)));
    CHECK(rig.OnlyValue(mix, 0) == 0.5f);
    CHECK(!rig.Store(mix, 1, Span<const ControlMixProfileStage>(after, 1)));
    CHECK(rig.Find(mix, 1) == nullptr);
    CHECK(!rig.Erase(mix, 0));
    CHECK(rig.OnlyValue(mix, 0) == 0.5f);
    CHECK(!rig.context->HasPendingChanges());

    REQUIRE(rig.tree.Remove(UserConfigFolder));
    REQUIRE(rig.Store(mix, 0, Span<const ControlMixProfileStage>(after, 1)));
    rig.Reopen();
    CHECK(rig.OnlyValue(mix, 0) == 0.25f);
}

// 사용자 폴더가 없거나 봉인된 실행은 저장할 수 없다. 값도 바뀌지 않는다.
TEST(EngineAudio_ControlMixProfileUnsupported) {
    ProfileConfig rig;
    const config::ConfigMode modes[] = {config::ConfigMode::Standard, config::ConfigMode::Sealed};
    for (const config::ConfigMode mode : modes) {
        config::ConfigContextOptions options;
        options.mode = mode;
        options.projectName = "Game";
        rig.Reopen(options);
        CHECK(CheckControlMixProfileStorage(*rig.context).Error() == ErrorCode::Unsupported);
        CHECK(rig.Store(ProfileAsset(1), 0, {}).Error() == ErrorCode::Unsupported);
        CHECK(rig.Find(ProfileAsset(1), 0) == nullptr);
    }
}

// 손으로 고친 파일: 같은 프로필이 둘이면 앞의 것이다. 저장한 뒤에 고친 파일도 다시 읽는다.
TEST(EngineAudio_ControlMixProfileEditedFile) {
    ProfileConfig rig;
    const AssetId mix = ProfileAsset(1);
    const auto write = [&](float first, float second) noexcept {
        StringBuilder<> text(rig.allocator);
        return text.TryAppendFormat(
                   "{{\"AudioControlMixProfiles\": {{\"profiles\": ["
                   "{{\"mix\": \"{}\", \"stages\": [{{\"bus\": \"{}\", \"value\": {}}}]}}, "
                   "{{\"mix\": \"{}\", \"stages\": [{{\"bus\": \"{}\", \"value\": {}}}]}}]}}}}",
                   mix, ProfileAsset(10), first, mix, ProfileAsset(10), second) &&
               text.TryAppend(StringView("\0", 1)) && rig.tree.Write(UserFile, text.View().Data());
    };

    REQUIRE(write(0.25f, 0.75f));
    rig.Reopen();
    CHECK(rig.OnlyValue(mix, 0) == 0.25f);

    config::ConfigFileReloader reloader(*rig.context, platform::PhysicalFileSystem());
    REQUIRE(reloader.Start(false));
    const ControlMixProfileStage saved[] = {StageOf(ProfileAsset(10), 0.5f)};
    REQUIRE(rig.Store(mix, 0, Span<const ControlMixProfileStage>(saved, 1)));
    CHECK(rig.OnlyValue(mix, 0) == 0.5f);

    REQUIRE(write(0.125f, 0.75f));
    REQUIRE(reloader.NotifyChanged(config::ConfigFileRoot::User, "Engine.json"));
    REQUIRE(rig.context->Sync());
    CHECK(rig.OnlyValue(mix, 0) == 0.125f);
}

// 켜진 믹스는 같은 프레임에 먼저 부른 변경까지 저장한다. 새 엔진에서 불러와 켜면 그 값이 된다.
TEST(EngineAudio_ControlMixProfileSaveAndLoad) {
    ProfileConfig rig;
    const AssetId mixAsset = ProfileAsset(1);
    const ControlModulatorRef buses[] = {MakeBus(rig.allocator, MasterKey, ProfileAsset(10)),
                                         MakeBus(rig.allocator, MusicKey, ProfileAsset(11))};
    const ControlMixRef mix = MakeMix(rig.allocator, MixKey, mixAsset, buses, 0.5f);
    REQUIRE(mix);

    {
        AudioEngine fixture(DeterministicOptions(true), rig.context.Get());
        REQUIRE(fixture.initialized);
        SaveLog log;
        REQUIRE(fixture.audio->ActivateControlMix(mix));
        const ControlMixFilter all;
        REQUIRE(fixture.audio->SetControlMixByFilter(MixKey, all, 0.25f, 0.0f));
        REQUIRE(fixture.audio->SaveControlMixProfile(mix, 2, log.Callback(rig.allocator, 1)));
        // 끝나기 전에 불러오면 앞의 상태다.
        CHECK(fixture.audio->LoadControlMixProfile(mix, 2, false).Error() == ErrorCode::NotFound);
        CHECK(log.count == 0);
        REQUIRE(fixture.Frames(SaveFrames));
        CHECK(log.count == 1 && log.errors[0] == ErrorCode::None);
    }

    rig.Reopen();
    const ControlMixProfile* saved = rig.Find(mixAsset, 2);
    REQUIRE(saved != nullptr && saved->stages.Size() == 2);
    CHECK(Near(saved->stages[0].value, 0.25f) && Near(saved->stages[1].value, 0.25f));

    AudioEngine fixture(DeterministicOptions(true), rig.context.Get());
    REQUIRE(fixture.initialized);
    CHECK(fixture.audio->LoadControlMixProfile(mix, 0, true).Error() == ErrorCode::NotFound);

    // 켜지 않은 믹스를 activate 없이 불러오면 스냅숏만 온다.
    auto loaded = fixture.audio->LoadControlMixProfile(mix, 2, false);
    REQUIRE(loaded);
    CHECK(loaded.Value()->key == MixKey && loaded.Value()->asset == mixAsset);
    CHECK(loaded.Value()->Name() == "User" && loaded.Value()->stageCount == 2);
    CHECK(Near(loaded.Value()->stages[0].value, 0.25f));
    REQUIRE(fixture.Frames(2));
    CHECK(!fixture.audio->IsControlMixActive(MixKey));

    // 켜져 있으면 도는 값이 바뀐다.
    REQUIRE(fixture.audio->ActivateControlMix(mix));
    REQUIRE(fixture.Frames(SaveFrames));
    CHECK(Near(ValueOr(fixture, MasterKey), 0.5f));
    REQUIRE(fixture.audio->LoadControlMixProfile(mix, 2, false));
    REQUIRE(fixture.Frames(SaveFrames));
    CHECK(Near(ValueOr(fixture, MasterKey), 0.25f));

    REQUIRE(fixture.audio->DeactivateControlMix(MixKey));
    REQUIRE(fixture.Frames(SaveFrames));
    REQUIRE(fixture.audio->LoadControlMixProfile(mix, 2, true));
    CHECK(fixture.audio->IsControlMixActive(MixKey));
    REQUIRE(fixture.Frames(SaveFrames));
    CHECK(Near(ValueOr(fixture, MusicKey), 0.25f));

    REQUIRE(fixture.audio->DeleteControlMixProfile(mixAsset, 2));
    CHECK(fixture.audio->LoadControlMixProfile(mix, 2, true).Error() == ErrorCode::NotFound);
}

// 꺼지는 믹스와 켜지 않은 믹스는 받은 스냅숏의 값을 저장한다. 여러 저장은 청한 순서대로 끝난다.
// 에셋이 아닌 버스의 단계는 빠진다.
TEST(EngineAudio_ControlMixProfileInactiveMix) {
    ProfileConfig rig;
    const ControlModulatorRef buses[] = {MakeBus(rig.allocator, MasterKey, ProfileAsset(10)),
                                         MakeBus(rig.allocator, MusicKey, AssetId{})};
    const ControlMixRef mix =
        MakeMix(rig.allocator, MixKey, ProfileAsset(1), buses, 0.5f, /*release=*/10.0f);
    const ControlMixRef idle = MakeMix(rig.allocator, MixKey + 1, ProfileAsset(2),
                                       Span<const ControlModulatorRef>(buses, 1), 0.75f);
    REQUIRE(mix && idle);
    AudioEngine fixture(DeterministicOptions(true), rig.context.Get());
    REQUIRE(fixture.initialized);
    REQUIRE(fixture.audio->ActivateControlMix(mix));
    const ControlMixFilter all;
    REQUIRE(fixture.audio->SetControlMixByFilter(MixKey, all, 0.25f, 0.0f));
    REQUIRE(fixture.Frames(2));

    SaveLog log;
    REQUIRE(fixture.audio->SaveControlMixProfile(mix, 0, log.Callback(rig.allocator, 1)));
    REQUIRE(fixture.audio->DeactivateControlMix(MixKey));
    REQUIRE(fixture.audio->SaveControlMixProfile(mix, 1, log.Callback(rig.allocator, 2)));
    REQUIRE(fixture.audio->SaveControlMixProfile(idle, 0, log.Callback(rig.allocator, 3)));
    REQUIRE(fixture.Frames(SaveFrames));
    REQUIRE(log.count == 3);
    for (uint32 index = 0; index < 3; ++index) {
        CHECK(log.numbers[index] == index + 1 && log.errors[index] == ErrorCode::None);
    }

    CHECK(Near(rig.OnlyValue(ProfileAsset(1), 0), 0.25f));
    CHECK(Near(rig.OnlyValue(ProfileAsset(1), 1), 0.5f));
    CHECK(Near(rig.OnlyValue(ProfileAsset(2), 0), 0.75f));
    CHECK(rig.Find(ProfileAsset(1), 0)->stages[0].bus == ProfileAsset(10));
}

// 끄기 직전에 청한 저장도 파일에 남고 callback이 불린다.
TEST(EngineAudio_ControlMixProfileSaveAtShutdown) {
    ProfileConfig rig;
    const ControlModulatorRef buses[] = {MakeBus(rig.allocator, MasterKey, ProfileAsset(10))};
    const ControlMixRef mix = MakeMix(rig.allocator, MixKey, ProfileAsset(1), buses, 0.5f);
    REQUIRE(mix);
    SaveLog log;
    {
        AudioEngine fixture(DeterministicOptions(true), rig.context.Get());
        REQUIRE(fixture.initialized);
        REQUIRE(fixture.audio->ActivateControlMix(mix));
        REQUIRE(fixture.Frames(2));
        const ControlMixFilter all;
        REQUIRE(fixture.audio->SetControlMixByFilter(MixKey, all, 0.125f, 0.0f));
        REQUIRE(fixture.audio->SaveControlMixProfile(mix, 0, log.Callback(rig.allocator, 1)));
        CHECK(log.count == 0);
    }

    CHECK(log.count == 1 && log.errors[0] == ErrorCode::None);
    rig.Reopen();
    CHECK(Near(rig.OnlyValue(ProfileAsset(1), 0), 0.125f));
}

// 잘못된 인자, 저장할 수 없는 실행, 소리 없는 실행의 오류다. 파일을 쓰지 못한 저장은 callback이
// 알려 준다.
TEST(EngineAudio_ControlMixProfileErrors) {
    ProfileConfig rig;
    const ControlModulatorRef buses[] = {MakeBus(rig.allocator, MasterKey, ProfileAsset(10))};
    const ControlMixRef mix = MakeMix(rig.allocator, MixKey, ProfileAsset(1), buses, 0.5f);
    const ControlMixRef unnamed = MakeMix(rig.allocator, MixKey, AssetId{}, buses, 0.5f);
    REQUIRE(mix && unnamed);
    {
        AudioEngine fixture(DeterministicOptions(true), rig.context.Get());
        REQUIRE(fixture.initialized);
        CHECK(fixture.audio->SaveControlMixProfile({}, 0).Error() == ErrorCode::InvalidArgument);
        CHECK(fixture.audio->SaveControlMixProfile(unnamed, 0).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(fixture.audio->SaveControlMixProfile(mix, MaxControlMixProfileIndex + 1).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(fixture.audio->LoadControlMixProfile(unnamed, 0, true).Error() ==
              ErrorCode::InvalidArgument);

        SaveLog log;
        REQUIRE(rig.tree.Write(UserConfigFolder, "blocked"));
        REQUIRE(fixture.audio->SaveControlMixProfile(mix, 0, log.Callback(rig.allocator, 1)));
        REQUIRE(fixture.Frames(SaveFrames));
        CHECK(log.count == 1 && log.errors[0] != ErrorCode::None);
        CHECK(rig.Find(ProfileAsset(1), 0) == nullptr);
        REQUIRE(rig.tree.Remove(UserConfigFolder));

        // 손으로 고친 음수 시간은 켜지 않는다. 버스를 찾지 못한 단계는 빠진다.
        ControlMixProfileStage bad[] = {StageOf(ProfileAsset(10), 0.5f)};
        bad[0].attackSeconds = -1.0f;
        REQUIRE(rig.Store(ProfileAsset(1), 0, Span<const ControlMixProfileStage>(bad, 1)));
        CHECK(fixture.audio->LoadControlMixProfile(mix, 0, true).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(!fixture.audio->IsControlMixActive(MixKey));
        const ControlMixProfileStage unknown[] = {StageOf(ProfileAsset(10), 0.25f),
                                                  StageOf(ProfileAsset(99), 0.5f)};
        REQUIRE(rig.Store(ProfileAsset(1), 0, Span<const ControlMixProfileStage>(unknown, 2)));
        auto partial = fixture.audio->LoadControlMixProfile(mix, 0, false);
        REQUIRE(partial);
        CHECK(partial.Value()->stageCount == 1);
        CHECK(partial.Value()->stages[0].bus->asset == ProfileAsset(10));
    }

    {
        AudioEngine silent(DeterministicOptions(false), rig.context.Get());
        REQUIRE(silent.initialized);
        CHECK(silent.audio->SaveControlMixProfile(mix, 0).Error() == ErrorCode::NotReady);
    }

    AudioEngine bare(DeterministicOptions(true));
    REQUIRE(bare.initialized);
    CHECK(bare.audio->SaveControlMixProfile(mix, 0).Error() == ErrorCode::Unsupported);
    CHECK(bare.audio->LoadControlMixProfile(mix, 0, true).Error() == ErrorCode::Unsupported);
    CHECK(bare.audio->DeleteControlMixProfile(ProfileAsset(1), 0).Error() ==
          ErrorCode::Unsupported);
}

// 콘솔 명령: 저장과 불러오기, 잘못된 번호, 켜지도 로드하지도 않은 믹스.
TEST(EngineAudio_ControlMixProfileConsole) {
    ProfileConfig rig;
    const ControlModulatorRef buses[] = {MakeBus(rig.allocator, MasterKey, ProfileAsset(10))};
    const ControlMixRef mix = MakeMix(rig.allocator, MixKey, ProfileAsset(1), buses, 0.5f);
    REQUIRE(mix);
    AudioEngine fixture(DeterministicOptions(true), rig.context.Get());
    REQUIRE(fixture.initialized);
    fixture.audio->SetSoundPathResolver(
        AudioEngineSubsystem::SoundPathResolver::CreateLambda([](StringView path) noexcept {
            return path == "/Game/User" ? Result<AssetId>::Success(ProfileAsset(1))
                                        : Result<AssetId>::Failure(ErrorCode::NotFound);
        }));
    auto made = SharedPtr<ProfileTranscript>::TryMake(rig.allocator, rig.allocator);
    REQUIRE(made);
    const SharedPtr<ProfileTranscript> transcript = Move(made.Value());
    const auto run = [&](StringView line) noexcept {
        return rig.context->ExecuteConsoleLine(line, transcript).IsOk() && fixture.Frame();
    };
    const auto contains = [&](StringView text) noexcept {
        return transcript->text.View().Contains(text);
    };

    REQUIRE(run("audio.modulation.savemixprofile 0 /Game/User"));
    CHECK(contains("audio.modulation.savemixprofile: command failed (NotReady)"));
    REQUIRE(fixture.audio->ActivateControlMix(mix));
    REQUIRE(run("audio.modulation.savemixprofile -1 /Game/User"));
    CHECK(contains("audio.modulation.savemixprofile: command failed (InvalidArgument)"));
    REQUIRE(run("audio.modulation.savemixprofile 0 /Game/Missing"));
    CHECK(contains("audio.modulation.savemixprofile: command failed (NotFound)"));
    REQUIRE(run("audio.modulation.savemixprofile 0 /Game/User"));
    CHECK(contains("Saving control mix User to profile 0"));
    REQUIRE(fixture.Frames(SaveFrames));
    CHECK(Near(rig.OnlyValue(ProfileAsset(1), 0), 0.5f));

    const ControlMixFilter all;
    REQUIRE(fixture.audio->SetControlMixByFilter(MixKey, all, 0.25f, 0.0f));
    REQUIRE(fixture.Frames(SaveFrames));
    CHECK(Near(ValueOr(fixture, MasterKey), 0.25f));
    REQUIRE(run("audio.modulation.loadmixprofile 0 false /Game/User"));
    CHECK(contains("Loaded profile 0 of control mix User with 1 stages"));
    REQUIRE(fixture.Frames(SaveFrames));
    CHECK(Near(ValueOr(fixture, MasterKey), 0.5f));
    REQUIRE(run("audio.modulation.loadmixprofile 7 true /Game/User"));
    CHECK(contains("audio.modulation.loadmixprofile: command failed (NotFound)"));
}

} // namespace control_mix_profile_tests_file
