#include "WorldSaveTestSupport.h"

#include <Base/InitializerList.h>
#include <SaveGame/SaveData.h>

// Component가 저장할 필드를 그때그때 정하고 담기 바로 앞에 채우는 것이다(Docs/Design/SaveGame.ko.md
// 7.1절 SV-D39).
namespace rocks::world_save_meter_tests_file {

using namespace world_save_test;
using world_fixture::WorldSaveMeter;
using world_fixture::WorldSaveMeterBox;

namespace {

constexpr int32 LiveValue = 7;
constexpr int32 OtherValue = 9;
constexpr int32 SerialValue = 5;
constexpr Vec3d MovedPlace(50.0, 0.0, 0.0);
constexpr Vec3d LaterPlace(80.0, 0.0, 0.0);

// 리플렉션 없이 상태만 담는 저장 객체다.
struct PlainSave final : SaveData {
    using SaveData::SaveData;
};

struct MeterView {
    bool exists = false;
    int32 reading = -1;
    int32 readingAtRegister = -1;
    int32 serialAtRegister = -1;
    int32 savingCalls = -1;
    int32 savedCalls = -1;
};

struct MeterScene : SaveScene {
    // 다른 저장 필드가 없는 Actor에 움직이는 루트와 계기를 둔다.
    MeterScene(uint64 context, bool savesReading) noexcept : SaveScene(context), body(allocator) {
        authored = Author(body, [savesReading](World& source, ObjectHandle into) noexcept {
            const ObjectHandle actor = SpawnAs<Actor>(source, into, FirstEntity);
            auto root = source.AddComponent<SceneComponent>(actor);
            if (!root || !source.With<Actor>(actor, [&](Actor& value) noexcept {
                    return value.SetRootComponent(root.Value());
                })) {
                return false;
            }

            auto meter = source.AddComponent<WorldSaveMeter>(actor);
            return meter && source
                                .With<WorldSaveMeter>(meter.Value(),
                                                      [&](WorldSaveMeter& value) noexcept {
                                                          value.savesReading = savesReading;
                                                      })
                                .IsOk();
        });
        level = authored ? Load(body, MainMap()) : ObjectHandle{};
    }

    // World를 담을 수 있고, 게임이 만든 Actor가 돌아올 레벨이다.
    static LevelAdoptOptions MainMap() noexcept {
        LevelAdoptOptions options;
        options.main = true;
        options.levelAsset = MapAsset;
        return options;
    }

    // 레벨을 내렸다 다시 올린다.
    bool Return() noexcept {
        if (!Unload(level)) {
            return false;
        }

        level = Load(body, MainMap());
        return !level.IsNull();
    }

    ObjectHandle MeterOf(ObjectHandle actor) noexcept {
        ObjectHandle found;
        (void)world->With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                if (world->With<WorldSaveMeter>(component, [](WorldSaveMeter&) noexcept {})) {
                    found = component;
                }
            }
        });
        return found;
    }

    template <class Use>
    bool EditMeter(Use&& use) noexcept {
        return world->With<WorldSaveMeter>(MeterOf(Find(FirstEntity)), use).IsOk();
    }

    MeterView Read(const Guid& entity = FirstEntity) noexcept {
        MeterView view;
        (void)world->With<WorldSaveMeter>(MeterOf(Find(entity)), [&](WorldSaveMeter& m) noexcept {
            view = MeterView{true,          m.reading,   m.readingAtRegister, m.serialAtRegister,
                             m.savingCalls, m.savedCalls};
        });
        return view;
    }

    bool Move(const Vec3d& to) noexcept {
        return MoveRoot(*world, Find(FirstEntity), to);
    }

    bool IsAt(const Vec3d& place) noexcept {
        return RootLocation(*world, Find(FirstEntity)) == place;
    }

    LevelBodyEncodeResult body;
    bool authored = false;
    ObjectHandle level;
};

} // namespace

// 저장할 필드가 없는 Component만 있는 Actor는 위치도 담지 않는다. 게임 중에 저장하기 시작하면 값과
// 위치를 담고, 그만두면 앞서 담은 것도 버린다.
TEST(WorldSave_ComponentChoosesWhetherItIsSaved) {
    MeterScene scene(60, false);
    REQUIRE(scene.ready && !scene.level.IsNull());
    REQUIRE(scene.EditMeter([](WorldSaveMeter& meter) noexcept { meter.live = LiveValue; }));
    REQUIRE(scene.Move(MovedPlace) && scene.Return());
    CHECK(scene.Read().readingAtRegister == 0 && scene.IsAt(Vec3d()));
    CHECK(scene.save->SavedActorCount() == 0);

    REQUIRE(scene.EditMeter([](WorldSaveMeter& meter) noexcept {
        meter.live = LiveValue;
        meter.savesReading = true;
    }));
    REQUIRE(scene.Move(MovedPlace) && scene.Return());
    CHECK(scene.Read().readingAtRegister == LiveValue && scene.IsAt(MovedPlace));

    // savesReading은 저장하지 않으므로 다시 꺼진 채로 돌아왔다.
    REQUIRE(scene.Return());
    CHECK(scene.Read().readingAtRegister == 0 && scene.IsAt(Vec3d()));
    CHECK(scene.save->SavedActorCount() == 0);
}

// 필드마다 정한다.
TEST(WorldSave_ComponentLeavesOutAField) {
    MeterScene scene(61, true);
    REQUIRE(scene.ready && !scene.level.IsNull());
    REQUIRE(scene.EditMeter([](WorldSaveMeter& meter) noexcept {
        meter.live = LiveValue;
        meter.serial = SerialValue;
    }));
    REQUIRE(scene.Return());
    CHECK(scene.Read().readingAtRegister == LiveValue && scene.Read().serialAtRegister == 0);

    REQUIRE(scene.EditMeter([](WorldSaveMeter& meter) noexcept {
        meter.savesReading = false;
        meter.savesSerial = true;
        meter.serial = SerialValue;
    }));
    REQUIRE(scene.Return());
    CHECK(scene.Read().readingAtRegister == 0 && scene.Read().serialAtRegister == SerialValue);
}

// 채우지 못하면 앞서 담은 값을 둔다. 채운 것은 늘 비운다.
TEST(WorldSave_ComponentThatFailsToSaveKeepsItsRecord) {
    MeterScene scene(62, true);
    REQUIRE(scene.ready && !scene.level.IsNull());
    REQUIRE(scene.EditMeter([](WorldSaveMeter& meter) noexcept { meter.live = LiveValue; }));
    REQUIRE(scene.Return());
    REQUIRE(scene.EditMeter([](WorldSaveMeter& meter) noexcept {
        meter.live = OtherValue;
        meter.failsToSave = true;
    }));
    LogProbe log("could not be saved", LogLevel::Error);
    REQUIRE(log.started);
    REQUIRE(scene.Return());
    CHECK(log.Count() == 1);
    CHECK(scene.Read().readingAtRegister == LiveValue);
}

// 지금 World를 담아도 Component는 그대로 있다. 채운 값은 실패했을 때도 비운다.
TEST(WorldSave_CaptureEmptiesWhatTheComponentFilled) {
    MeterScene scene(65, true);
    REQUIRE(scene.ready && !scene.level.IsNull());
    PlainSave data(scene.allocator);
    LogProbe log("could not be saved", LogLevel::Error);
    REQUIRE(log.started);
    int32 captures = 0;
    for (const bool fails : {false, true}) {
        REQUIRE(scene.EditMeter([fails](WorldSaveMeter& meter) noexcept {
            meter.live = fails ? OtherValue : LiveValue;
            meter.failsToSave = fails;
        }));
        REQUIRE(scene.save->Capture(*scene.world, data));
        ++captures;
        const MeterView view = scene.Read();
        CHECK(view.reading == 0 && view.savingCalls == captures && view.savedCalls == captures);
        CHECK(log.Count() == (fails ? 1u : 0u));
    }

    // 실패한 것은 앞에서 담은 값을 바꾸지 않았다.
    REQUIRE(scene.Return());
    CHECK(scene.Read().readingAtRegister == LiveValue);
}

// 게임이 지운 Component는 마지막 답을 쓴다. 값의 기록이 남고 위치도 담는다.
TEST(WorldSave_RemovedComponentKeepsItsLastAnswer) {
    MeterScene scene(63, true);
    REQUIRE(scene.ready && !scene.level.IsNull());
    REQUIRE(scene.EditMeter([](WorldSaveMeter& meter) noexcept { meter.live = LiveValue; }));
    REQUIRE(scene.Move(MovedPlace) && scene.Return());
    REQUIRE(scene.world->DestroyComponent(scene.MeterOf(scene.Find(FirstEntity))));
    REQUIRE(scene.Frame() && !scene.Read().exists);
    // 지워진 Component를 읽으려 하지 않는다. 읽으면 Error가 남는다.
    LogProbe log("could not be saved", LogLevel::Error);
    REQUIRE(log.started);
    REQUIRE(scene.Move(LaterPlace) && scene.Return());
    CHECK(log.Count() == 0);
    CHECK(scene.Read().readingAtRegister == LiveValue && scene.IsAt(LaterPlace));
}

// 지운 Component가 마지막에 저장할 것이 없다고 했으면 앞의 기록도 버린다.
TEST(WorldSave_RemovedComponentThatSavedNothingIsForgotten) {
    MeterScene scene(66, false);
    REQUIRE(scene.ready && !scene.level.IsNull());
    REQUIRE(scene.EditMeter([](WorldSaveMeter& meter) noexcept {
        meter.live = LiveValue;
        meter.savesReading = true;
    }));
    REQUIRE(scene.Return());
    // 저장하지 않는 savesReading은 꺼진 채로 돌아왔다.
    REQUIRE(scene.Read().readingAtRegister == LiveValue);
    REQUIRE(scene.world->DestroyComponent(scene.MeterOf(scene.Find(FirstEntity))));
    REQUIRE(scene.Frame() && !scene.Read().exists);
    REQUIRE(scene.Return());
    CHECK(scene.Read().readingAtRegister == 0);
    CHECK(scene.save->SavedActorCount() == 0);
}

// 게임이 만든 Actor도 묻는다. 위치는 Component와 관계없이 담는다.
TEST(WorldSave_SpawnedComponentChoosesWhetherItIsSaved) {
    MeterScene scene(64, false);
    REQUIRE(scene.ready && !scene.level.IsNull());
    World& world = *scene.world;
    for (const bool saves : {false, true}) {
        ObjectHandle box = scene.Find(DropEntity);
        if (box.IsNull()) {
            box = SpawnAs<WorldSaveMeterBox>(world, scene.level, DropEntity);
            REQUIRE(world.With<Actor>(
                box, [](Actor& value) noexcept { value.SetSavesWithWorld(true); }));
        }

        REQUIRE(world.With<WorldSaveMeter>(scene.MeterOf(box), [&](WorldSaveMeter& m) noexcept {
            m.live = LiveValue;
            m.savesReading = saves;
        }));
        REQUIRE(MoveRoot(world, box, MovedPlace) && scene.Return());
        box = scene.Find(DropEntity);
        REQUIRE(!box.IsNull());
        CHECK(scene.Read(DropEntity).readingAtRegister == (saves ? LiveValue : 0));
        CHECK(RootLocation(world, box) == MovedPlace);
    }
}

} // namespace rocks::world_save_meter_tests_file
