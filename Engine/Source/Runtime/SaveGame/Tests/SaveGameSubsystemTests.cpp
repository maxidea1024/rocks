#include "SaveGameTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <Object/NativeClass.h>
#include <SaveGame/SaveGameSubsystem.h>
#include <SaveGameTestFixtures/HeroSave.generated.h>
#include <SaveGameTestFixtures/OtherSave.generated.h>
#include <SaveGameTestFixtures/SaveGameTestFixtures.module.generated.h>
#include <World/World.h>

// SaveGameSubsystem 시험이다(Docs/Design/SaveGame.ko.md SV3): 실제 Engine과 World에서 파일까지
// 왕복한다. 저장 폴더는 `save.directory`로 시험 폴더에 둔다. 파일 일이 끝났는지는 Flush로 정한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

using namespace rocks;
namespace save_game_subsystem_tests_file {

using namespace rocks::savegametest;
using save_game_fixture::HeroSave;
using save_game_fixture::OtherSave;

const EngineSubsystemType SaveGameOnly[] = {SaveGameSubsystem::Type()};

Result<void> RegisterFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::SaveGameTestFixtures::RegisterModuleTypes(modules);
}

// 읽기 콜백이 받은 것이다.
struct LoadReceipt {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    RootRef<SaveData> data;
    bool restored = false;
    uint32 dataVersion = 0;
};

template <class T>
struct ValueReceipt {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    T value{};
};

struct SaveEngine {
    explicit SaveEngine(StringView directory, bool withSettings = true) noexcept {
        config.modules = &rocks::test::ProcessModules();
        config.subsystems = SaveGameOnly;
        config.registerModuleTypes = &RegisterFixtureTypes;
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        if (withSettings) {
            auto made = UniquePtr<rocks::test::config::ConfigFixture>::TryMake(
                allocator, rocks::test::config::DevelopmentRules());
            if (made) {
                settings = Move(made.Value());
                rocks::config::ConfigContext& context = settings->Context();
                configured = RegisterSaveGameSettings(context) &&
                             context.AddAssignment(rocks::config::ConfigLayer::Session, "test",
                                                   "save.directory", directory) &&
                             context.Sync() && context.CompleteStartup();
                config.settings = &context;
            }
        }

        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (madeEngine) {
            engine = Move(madeEngine.Value());
        }
    }

    ~SaveEngine() {
        Stop();
        engine.Reset();
    }

    Result<void> Start() noexcept {
        auto initialized = engine->Initialize(config);
        started = initialized.IsOk();
        return initialized;
    }

    void Stop() noexcept {
        if (started) {
            started = false;
            CHECK(engine->Shutdown());
        }
    }

    SaveGameSubsystem& Saves() noexcept {
        return *engine->GetSubsystem<SaveGameSubsystem>();
    }

    World* MakeWorld() noexcept {
        WorldCreateDesc desc;
        desc.name = "Arena";
        auto made = engine->CreateWorld(desc);
        return made ? made.Value() : nullptr;
    }

    // coins를 담은 HeroSave를 registry에 만든다.
    RootRef<HeroSave> MakeHero(ObjectRegistry& registry, uint32 coins) noexcept {
        auto made =
            registry.NewObject<HeroSave>(registry.OwnerAccess(), ObjectTypeIdOf<HeroSave>());
        if (!made) {
            return {};
        }

        if (HeroSave* hero = Hero(registry, made.Value().Handle()); hero != nullptr) {
            hero->coins = coins;
        }

        return Move(made.Value());
    }

    // 게임 스레드에서 바로 읽고 쓰는 주소다. 객체를 붙잡은 동안만 쓴다.
    static HeroSave* Hero(ObjectRegistry& registry, ObjectHandle handle) noexcept {
        auto borrowed = registry.Resolve<HeroSave>(registry.OwnerAccess(), handle);
        if (!borrowed) {
            return nullptr;
        }

        auto object = borrowed.Value().Get();
        return object ? object.Value() : nullptr;
    }

    SaveLoadedCallback OnLoaded(LoadReceipt& receipt) noexcept {
        auto made = SaveLoadedCallback::TryCreate(
            allocator, [&receipt](Result<LoadedSave>&& loaded) noexcept {
                ++receipt.calls;
                receipt.error = loaded ? ErrorCode::None : loaded.Error();
                if (loaded) {
                    receipt.data = Move(loaded.Value().data);
                    receipt.restored = loaded.Value().restoredFromBackup;
                    receipt.dataVersion = loaded.Value().description.dataVersion;
                }
            });
        return made ? Move(made.Value()) : SaveLoadedCallback();
    }

    SaveFoundCallback OnFound(ValueReceipt<bool>& receipt) noexcept {
        auto made =
            SaveFoundCallback::TryCreate(allocator, [&receipt](Result<bool>&& found) noexcept {
                ++receipt.calls;
                receipt.error = found ? ErrorCode::None : found.Error();
                receipt.value = found && found.Value();
            });
        return made ? Move(made.Value()) : SaveFoundCallback();
    }

    SaveWrittenCallback OnWritten(ValueReceipt<SaveWriteOutcome>& receipt) noexcept {
        auto made = SaveWrittenCallback::TryCreate(
            allocator, [&receipt](Result<SaveWriteOutcome>&& written) noexcept {
                ++receipt.calls;
                receipt.error = written ? ErrorCode::None : written.Error();
            });
        return made ? Move(made.Value()) : SaveWrittenCallback();
    }

    // 받은 일이 끝난 뒤 한 프레임을 돌려 결과를 받는다.
    bool Settle() noexcept {
        return Saves().Flush() && engine->RunFrame();
    }

    SystemAllocator allocator;
    UniquePtr<rocks::test::config::ConfigFixture> settings;
    bool configured = false;
    bool started = false;
    EngineConfig config;
    UniquePtr<Engine> engine;
};

TEST(SaveGame_ResolvesSaveDirectory) {
    SystemAllocator allocator;
    String out(allocator);
    SaveDirectoryInputs inputs;
    inputs.configured = "D:/Elsewhere";
    inputs.projectDirectory = "D:/Game";
    inputs.userDataDirectory = "C:/Users/me/AppData/Roaming";
    inputs.applicationName = "MyGame";
    REQUIRE(ResolveSaveDirectory(inputs, out));
    CHECK(out.View() == "D:/Elsewhere");

    inputs.configured = {};
    REQUIRE(ResolveSaveDirectory(inputs, out));
    CHECK(out.View() == "D:/Game/Saved/SaveGames");

    // 배포한 게임은 설치 폴더에 쓰지 않는다.
    inputs.release = true;
    REQUIRE(ResolveSaveDirectory(inputs, out));
    CHECK(out.View() == "C:/Users/me/AppData/Roaming/MyGame/SaveGames");

    // 프로젝트 폴더가 없는 개발 실행도 사용자 데이터 폴더를 쓴다.
    inputs.release = false;
    inputs.projectDirectory = {};
    REQUIRE(ResolveSaveDirectory(inputs, out));
    CHECK(out.View() == "C:/Users/me/AppData/Roaming/MyGame/SaveGames");

    inputs.applicationName = {};
    const auto unnamed = ResolveSaveDirectory(inputs, out);
    REQUIRE(!unnamed);
    CHECK(unnamed.Error() == ErrorCode::InvalidArgument);
    inputs.applicationName = "MyGame";
    inputs.userDataDirectory = {};
    REQUIRE(!ResolveSaveDirectory(inputs, out));
}

TEST(SaveGame_SubsystemRequiresSettings) {
    SaveEngine scene("unused", false);
    REQUIRE(scene.engine);
    const auto started = scene.Start();
    REQUIRE(!started);
    CHECK(started.Error() == ErrorCode::InvalidArgument);
}

// 저장 바로 뒤에 요청한 읽기는 그 저장의 내용을 보고, 저장을 요청한 뒤 고친 값은 보지 않는다.
TEST(SaveGame_SubsystemRoundTripsInOrder) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    REQUIRE(scene.Start());
    CHECK(scene.Saves().Directory() == folder.View());
    World* world = scene.MakeWorld();
    REQUIRE(world != nullptr);
    ObjectRegistry& objects = world->Objects();
    RootRef<HeroSave> hero = scene.MakeHero(objects, 120);
    REQUIRE(hero.IsValid());
    ValueReceipt<SaveWriteOutcome> written;
    LoadReceipt loaded;
    auto saving =
        scene.Saves().Save(objects, hero.Handle(), SaveSlot{"Main"}, scene.OnWritten(written));
    REQUIRE(saving);
    SaveEngine::Hero(objects, hero.Handle())->coins = 999;
    auto loading =
        scene.Saves().Load(objects, SaveSlot{"main"}, {.expectedType = ObjectTypeIdOf<HeroSave>()},
                           scene.OnLoaded(loaded));
    REQUIRE(loading);
    REQUIRE(scene.Saves().Flush());
    // 파일에는 닿았지만 결과는 프레임 시작에 온다.
    CHECK(folder.Has("main.sav"));
    CHECK(written.calls == 0);
    CHECK(!saving.Value().IsDone());
    REQUIRE(scene.engine->RunFrame());
    CHECK(written.calls == 1 && written.error == ErrorCode::None);
    REQUIRE(loaded.calls == 1);
    CHECK(loaded.error == ErrorCode::None);
    CHECK(!loaded.restored);
    CHECK(loaded.dataVersion == 3);
    CHECK(loading.Value().IsDone());
    CHECK(loaded.data.Handle() != hero.Handle());
    HeroSave* copy = SaveEngine::Hero(objects, loaded.data.Handle());
    REQUIRE(copy != nullptr);
    CHECK(copy->coins == 120);
    CHECK(copy->loads == 1);
    loaded.data.Reset();
    hero.Reset();
}

// 요청할 때 바로 아는 잘못은 그 자리에서 거부하고 콜백은 부르지 않는다.
TEST(SaveGame_SubsystemRefusesBadRequests) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    REQUIRE(scene.Start());
    ObjectRegistry& objects = scene.engine->Objects();
    RootRef<HeroSave> hero = scene.MakeHero(objects, 1);
    REQUIRE(hero.IsValid());
    LoadReceipt loaded;
    ValueReceipt<bool> found;
    ValueReceipt<SaveWriteOutcome> written;
    SaveGameSubsystem& saves = scene.Saves();
    CHECK(saves.Save(objects, hero.Handle(), SaveSlot{"../out"}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(saves.Save(objects, hero.Handle(), SaveSlot{"Main"}, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!saves.Save(objects, ObjectHandle{}, SaveSlot{"Main"}, scene.OnWritten(written)));
    CHECK(saves.Load(objects, SaveSlot{""}, {}, scene.OnLoaded(loaded)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(saves.Load(objects, SaveSlot{"Main"}, {}, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(saves.Exists(SaveSlot{"con"}, scene.OnFound(found)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(saves.Delete(SaveSlot{"a b"}, scene.OnFound(found)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(saves.List(0, {}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.Settle());
    CHECK(loaded.calls == 0);
    CHECK(found.calls == 0);
    CHECK(written.calls == 0);
    CHECK(!folder.Has("main.sav"));
    hero.Reset();
}

TEST(SaveGame_SubsystemReportsMissingAndMismatchedSaves) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    REQUIRE(scene.Start());
    ObjectRegistry& objects = scene.engine->Objects();
    LoadReceipt missing;
    auto first = scene.Saves().Load(objects, SaveSlot{"Main"}, {}, scene.OnLoaded(missing));
    REQUIRE(first);
    REQUIRE(scene.Settle());
    CHECK(missing.calls == 1);
    CHECK(missing.error == ErrorCode::NotFound);

    RootRef<HeroSave> hero = scene.MakeHero(objects, 4);
    REQUIRE(hero.IsValid());
    REQUIRE(scene.Saves().Save(objects, hero.Handle(), SaveSlot{"Main"}));
    LoadReceipt mismatched;
    auto second =
        scene.Saves().Load(objects, SaveSlot{"Main"}, {.expectedType = ObjectTypeIdOf<OtherSave>()},
                           scene.OnLoaded(mismatched));
    REQUIRE(second);
    REQUIRE(scene.Settle());
    CHECK(mismatched.calls == 1);
    CHECK(mismatched.error == ErrorCode::TypeMismatch);
    hero.Reset();
}

// 본 파일이 깨지면 앞 저장으로 돌아가고, 그 사실을 결과에 적는다.
TEST(SaveGame_SubsystemReportsRestoredBackup) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    REQUIRE(scene.Start());
    ObjectRegistry& objects = scene.engine->Objects();
    RootRef<HeroSave> hero = scene.MakeHero(objects, 1);
    REQUIRE(hero.IsValid());
    REQUIRE(scene.Saves().Save(objects, hero.Handle(), SaveSlot{"Main"}));
    SaveEngine::Hero(objects, hero.Handle())->coins = 2;
    REQUIRE(scene.Saves().Save(objects, hero.Handle(), SaveSlot{"Main"}));
    REQUIRE(scene.Settle());
    REQUIRE(folder.Damage(scene.allocator, "main.sav", 0));
    LoadReceipt loaded;
    auto loading = scene.Saves().Load(objects, SaveSlot{"Main"}, {}, scene.OnLoaded(loaded));
    REQUIRE(loading);
    REQUIRE(scene.Settle());
    REQUIRE(loaded.calls == 1 && loaded.error == ErrorCode::None);
    CHECK(loaded.restored);
    HeroSave* restored = SaveEngine::Hero(objects, loaded.data.Handle());
    REQUIRE(restored != nullptr);
    CHECK(restored->coins == 1);
    loaded.data.Reset();
    hero.Reset();
}

TEST(SaveGame_SubsystemListsAndDeletes) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    REQUIRE(scene.Start());
    ObjectRegistry& objects = scene.engine->Objects();
    RootRef<HeroSave> hero = scene.MakeHero(objects, 1);
    REQUIRE(hero.IsValid());
    REQUIRE(scene.Saves().Save(objects, hero.Handle(), SaveSlot{"Second"}));
    REQUIRE(scene.Saves().Save(objects, hero.Handle(), SaveSlot{"First"}));
    REQUIRE(scene.Saves().Save(objects, hero.Handle(), SaveSlot{"Guest", 2}));
    ValueReceipt<bool> before;
    ValueReceipt<bool> deleted;
    ValueReceipt<bool> after;
    uint32 listed = 0;
    bool names = false;
    auto onList = SaveListCallback::TryCreate(
        scene.allocator, [&listed, &names](Result<Array<SaveSlotInfo>>&& slots) noexcept {
            listed = slots ? static_cast<uint32>(slots.Value().Size()) : 0;
            names = listed == 2 && slots.Value()[0].key.Name() == "First" &&
                    slots.Value()[1].key.Name() == "Second" &&
                    slots.Value()[0].state == SaveSlotState::Ready &&
                    slots.Value()[0].description.classId == ObjectTypeIdOf<HeroSave>();
        });
    REQUIRE(onList);
    auto list = scene.Saves().List(0, Move(onList.Value()));
    auto exists = scene.Saves().Exists(SaveSlot{"first"}, scene.OnFound(before));
    auto remove = scene.Saves().Delete(SaveSlot{"First"}, scene.OnFound(deleted));
    auto gone = scene.Saves().Exists(SaveSlot{"First"}, scene.OnFound(after));
    REQUIRE(list && exists && remove && gone);
    REQUIRE(scene.Settle());
    CHECK(listed == 2);
    CHECK(names);
    CHECK(before.calls == 1 && before.value);
    CHECK(deleted.calls == 1 && deleted.value);
    CHECK(after.calls == 1 && !after.value && after.error == ErrorCode::None);
    CHECK(folder.Has("second.sav"));
    CHECK(folder.Has("User2/guest.sav"));
    hero.Reset();
}

// World가 끝나면 그 World에 만들 읽기는 취소되고 저장은 남는다.
TEST(SaveGame_SubsystemCancelsLoadsOfDestroyedWorld) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    REQUIRE(scene.Start());
    World* world = scene.MakeWorld();
    REQUIRE(world != nullptr);
    RootRef<HeroSave> hero = scene.MakeHero(world->Objects(), 77);
    REQUIRE(hero.IsValid());
    REQUIRE(scene.Saves().Save(world->Objects(), hero.Handle(), SaveSlot{"Main"}));
    LoadReceipt ended;
    LoadReceipt kept;
    auto inWorld =
        scene.Saves().Load(world->Objects(), SaveSlot{"Main"}, {}, scene.OnLoaded(ended));
    auto inEngine =
        scene.Saves().Load(scene.engine->Objects(), SaveSlot{"Main"}, {}, scene.OnLoaded(kept));
    REQUIRE(inWorld && inEngine);
    hero.Reset();
    REQUIRE(scene.engine->DestroyWorld(world));
    CHECK(ended.calls == 1);
    CHECK(ended.error == ErrorCode::Cancelled);
    CHECK(kept.calls == 0);
    REQUIRE(scene.Settle());
    CHECK(ended.calls == 1);
    REQUIRE(kept.calls == 1 && kept.error == ErrorCode::None);
    HeroSave* copy = SaveEngine::Hero(scene.engine->Objects(), kept.data.Handle());
    REQUIRE(copy != nullptr);
    CHECK(copy->coins == 77);
    kept.data.Reset();
}

// 취소를 알리는 콜백에서 끝나는 World로 다시 읽으면 받지 않는다. 받으면 World가 사라진 뒤에 객체를
// 만들게 된다.
TEST(SaveGame_SubsystemRefusesLoadsIntoEndingWorld) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    REQUIRE(scene.Start());
    World* world = scene.MakeWorld();
    REQUIRE(world != nullptr);
    LoadReceipt again;
    ErrorCode first = ErrorCode::None;
    ErrorCode retried = ErrorCode::None;
    ObjectRegistry* objects = &world->Objects();
    auto onEnded = SaveLoadedCallback::TryCreate(
        scene.allocator,
        [&scene, &again, &first, &retried, objects](Result<LoadedSave>&& loaded) noexcept {
            first = loaded ? ErrorCode::None : loaded.Error();
            const auto retry =
                scene.Saves().Load(*objects, SaveSlot{"Main"}, {}, scene.OnLoaded(again));
            retried = retry ? ErrorCode::None : retry.Error();
        });
    REQUIRE(onEnded);
    auto loading = scene.Saves().Load(*objects, SaveSlot{"Main"}, {}, Move(onEnded.Value()));
    REQUIRE(loading);
    REQUIRE(scene.engine->DestroyWorld(world));
    CHECK(first == ErrorCode::Cancelled);
    CHECK(retried == ErrorCode::ShuttingDown);
    REQUIRE(scene.Settle());
    CHECK(again.calls == 0);
}

// 콜백 안에서 받은 객체를 바로 쓰고, 다른 요청의 콜백 안에서 World 객체를 저장할 수 있다. 엔진은
// 콜백을 엔진 객체의 접근 문맥에서 부른다.
TEST(SaveGame_CallbacksUseWorldObjects) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    REQUIRE(scene.Start());
    World* world = scene.MakeWorld();
    REQUIRE(world != nullptr);
    ObjectRegistry* objects = &world->Objects();
    RootRef<HeroSave> hero = scene.MakeHero(*objects, 75);
    REQUIRE(hero.IsValid());
    ErrorCode saved = ErrorCode::NotFound;
    auto onFound = SaveFoundCallback::TryCreate(
        scene.allocator,
        [&scene, &saved, objects, handle = hero.Handle()](Result<bool>&&) noexcept {
            const auto result = scene.Saves().Save(*objects, handle, SaveSlot{"Main"});
            saved = result ? ErrorCode::None : result.Error();
        });
    REQUIRE(onFound);
    auto exists = scene.Saves().Exists(SaveSlot{"Main"}, Move(onFound.Value()));
    REQUIRE(exists);
    REQUIRE(scene.Settle());
    CHECK(saved == ErrorCode::None);

    uint32 coins = 0;
    auto onLoaded = SaveLoadedCallback::TryCreate(
        scene.allocator, [&coins, objects](Result<LoadedSave>&& loaded) noexcept {
            if (loaded) {
                HeroSave* copy = SaveEngine::Hero(*objects, loaded.Value().data.Handle());
                coins = copy != nullptr ? copy->coins : 0;
            }
        });
    REQUIRE(onLoaded);
    auto loading = scene.Saves().Load(*objects, SaveSlot{"Main"}, {}, Move(onLoaded.Value()));
    REQUIRE(loading);
    REQUIRE(scene.Settle());
    CHECK(coins == 75);
    hero.Reset();
}

// 결과를 전하는 콜백이 World를 파괴해도 된다. 프레임 시작의 파괴는 그 자리에서 끝나므로, 그 World에
// 객체를 만들 뒤의 읽기는 Cancelled를 한 번 받는다.
TEST(SaveGame_CallbackMayDestroyWorld) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    REQUIRE(scene.Start());
    World* world = scene.MakeWorld();
    REQUIRE(world != nullptr);
    bool destroyed = false;
    auto onFound = SaveFoundCallback::TryCreate(
        scene.allocator, [&scene, &destroyed, world](Result<bool>&&) noexcept {
            destroyed = static_cast<bool>(scene.engine->DestroyWorld(world));
        });
    REQUIRE(onFound);
    LoadReceipt loaded;
    auto exists = scene.Saves().Exists(SaveSlot{"Main"}, Move(onFound.Value()));
    auto loading =
        scene.Saves().Load(world->Objects(), SaveSlot{"Main"}, {}, scene.OnLoaded(loaded));
    REQUIRE(exists && loading);
    REQUIRE(scene.Settle());
    CHECK(destroyed);
    CHECK(loaded.calls == 1);
    CHECK(loaded.error == ErrorCode::Cancelled);
}

// 저장 Subsystem 뒤에 초기화되는 게임 Subsystem이다. 정리될 때 저장 Subsystem은 아직 있지만 요청은
// 받지 않는다(모든 Subsystem의 CompleteInFlightWork가 정리보다 먼저다).
struct LateLog {
    bool failInitialize = false;
    ErrorCode exists = ErrorCode::None;
    ErrorCode flush = ErrorCode::None;
    uint32 deinitialized = 0;
};
LateLog late;

class LateSubsystem final : public EngineSubsystem {
public:
    Result<void> Initialize(Engine&) noexcept override {
        return late.failInitialize ? Result<void>::Failure(ErrorCode::PermissionDenied)
                                   : Result<void>::Success();
    }

    void Deinitialize(Engine& engine) noexcept override {
        ++late.deinitialized;
        SaveGameSubsystem* saves = engine.GetSubsystem<SaveGameSubsystem>();
        if (saves == nullptr) {
            return;
        }

        SystemAllocator allocator;
        auto callback = SaveFoundCallback::TryCreate(allocator, [](Result<bool>&&) noexcept {});
        const auto exists = saves->Exists(SaveSlot{"Main"}, Move(callback.Value()));
        late.exists = exists ? ErrorCode::None : exists.Error();
        const auto flushed = saves->Flush();
        late.flush = flushed ? ErrorCode::None : flushed.Error();
    }
};

const EngineSubsystemType SaveGameThenLate[] = {
    SaveGameSubsystem::Type(), MakeSubsystemType<EngineSubsystem, LateSubsystem>("Late")};

// 엔진이 끝날 때 전하지 않은 읽기는 이미 읽었어도 Cancelled이고, 닫힌 뒤의 요청은 거부한다.
TEST(SaveGame_ShutdownCancelsReadsAndRefusesLateRequests) {
    late = LateLog{};
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    scene.config.subsystems = SaveGameThenLate;
    REQUIRE(scene.Start());
    LoadReceipt loaded;
    auto loading =
        scene.Saves().Load(scene.engine->Objects(), SaveSlot{"Main"}, {}, scene.OnLoaded(loaded));
    REQUIRE(loading);
    REQUIRE(scene.Saves().Flush());
    scene.Stop();
    CHECK(loaded.calls == 1);
    CHECK(loaded.error == ErrorCode::Cancelled);
    CHECK(late.deinitialized == 1);
    CHECK(late.exists == ErrorCode::ShuttingDown);
    CHECK(late.flush == ErrorCode::ShuttingDown);
}

// 뒤의 Subsystem이 초기화에 실패하면 IO 스레드까지 정리하고 그 오류를 돌려준다.
TEST(SaveGame_CleansUpWhenLaterSubsystemFails) {
    late = LateLog{};
    late.failInitialize = true;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SaveEngine scene(folder.View());
    REQUIRE(scene.configured);
    scene.config.subsystems = SaveGameThenLate;
    const auto started = scene.Start();
    REQUIRE(!started);
    CHECK(started.Error() == ErrorCode::PermissionDenied);
}

// 게임이 종료 함수에서 한 마지막 저장도 파일에 남는다.
class SavingClient final : public EngineClient {
public:
    void OnEngineShutdown(Engine& engine) noexcept override {
        ObjectRegistry& objects = engine.Objects();
        saved = static_cast<bool>(engine.GetSubsystem<SaveGameSubsystem>()->Save(
            objects, hero.Handle(), SaveSlot{"Last"}));
        hero.Reset();
    }

    RootRef<HeroSave> hero;
    bool saved = false;
};

TEST(SaveGame_ShutdownFinishesLastSave) {
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SavingClient client;
    ValueReceipt<SaveWriteOutcome> written;
    {
        SaveEngine scene(folder.View());
        REQUIRE(scene.configured);
        scene.config.client = &client;
        REQUIRE(scene.Start());
        ObjectRegistry& objects = scene.engine->Objects();
        client.hero = scene.MakeHero(objects, 5);
        REQUIRE(client.hero.IsValid());
        auto saving = scene.Saves().Save(objects, client.hero.Handle(), SaveSlot{"Main"},
                                         scene.OnWritten(written));
        REQUIRE(saving);
        scene.Stop();
        // 프레임 없이 끝나도 결과는 전해진다.
        CHECK(written.calls == 1 && written.error == ErrorCode::None);
    }

    CHECK(client.saved);
    CHECK(folder.Has("main.sav"));
    CHECK(folder.Has("last.sav"));
}

} // namespace save_game_subsystem_tests_file
