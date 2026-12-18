// 객체 콘솔 obj.list·obj.get·obj.set 시험이다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md
// 24.5·24.7절 CVR8c). 다루는 것:
// - obj.list: 파생 포함·slot 순서·이름 지정(경로·대표 자식·이름 없음 `-`), 클래스 오류, 줄 상한
// - obj.get: 단일 값·struct·컨테이너·묶인 컨테이너 원소·없는 경로, id·이름 지정 왕복, 사라진 id
// - obj.set: 값 바꾸기, ReadOnly·검증 hook 거부, 경로의 `=` 거부, weak·소프트 참조 값, 장부 밖
//   객체(CheatSet 인스턴스), 사라진 id, 치트 꺼짐(Global·World 범위)
// - 경로 대소문자 무시(정규화), obj.list 생성 트랜잭션 중 Busy
// - 세 명령의 인자 수 사유, World 둘의 쌓기와 종료 뒤 처리기 없음
#include "CheatTestSupport.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <World/CheatSystem.h>
#include <World/World.h>
#include <WorldTestFixtures/CheatFixture.generated.h>
#include <WorldTestFixtures/CheatFixture.h>
#include <stdio.h>

namespace rocks::test::object_console_tests_file {

namespace {

using cheat_test_support::CheatScene;
using cheat_test_support::ConsoleText;
using cheat_test_support::Contains;
using cheat_test_support::FirstWorldContext;
using cheat_test_support::Lacks;
using cheat_test_support::Run;
using cheat_test_support::SecondWorldContext;
using rocks::config::ConfigContext;
using rocks::config::ConsoleLineResult;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;
using rocks::world_fixture::CheatBravo;
using rocks::world_fixture::ConsoleProbe;
using rocks::world_fixture::ConsoleProbeChild;

// 한 줄 기대 문구 버퍼 크기다.
constexpr usize LineBytes = 160;
// obj.list 시험의 ConsoleProbe 계열 객체 수다(ProbeA·ProbeB·대표 자식·Inner·이름 없음).
constexpr usize ListedProbeCount = 5;

// `#<slot>:<generation>` 텍스트다.
struct IdText {
    explicit IdText(ObjectHandle handle) noexcept {
        snprintf(text, sizeof(text), "#%u:%u", static_cast<unsigned>(handle.slot),
                 static_cast<unsigned>(handle.generation));
    }

    char text[32] = {};
};

// 설정 문맥·World·콘솔 출력과 시험 객체 root 묶음이다. 선언 역순으로 없어진다(객체 root →
// World → 타입 등록 → 설정 문맥).
struct ObjectScene {
    ObjectScene() noexcept : fixture(DevelopmentRules()), roots(allocator) {
        auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
        if (made) {
            console = Move(made.Value());
        }

        if (!fixture.Context().Sync() || !cheatScene.registered || !console) {
            return;
        }

        world = cheatScene.MakeWorld("Objects", FirstWorldContext, &fixture.Context());
        ready = static_cast<bool>(world);
    }

    ConfigContext& Settings() noexcept {
        return fixture.Context();
    }

    // outer 아래 name으로 type 객체를 만들고 root로 잡는다(실패하면 빈 handle).
    ObjectHandle Make(TypeId type, ObjectHandle outer, StringView name) noexcept {
        auto made = world->Objects().NewObject<Object>(world->Access(), type, outer, name);
        if (!made) {
            printf("  NewObject failed (%s)\n", ErrorCodeName(made.Error()));
            return {};
        }

        const ObjectHandle handle = made.Value().Handle();
        if (!roots.TryPushBack(Move(made.Value()))) {
            return {};
        }

        return handle;
    }

    // handle의 ConsoleProbe를 visit에 넘긴다(풀리지 않으면 false).
    template <class Visit>
    bool WithProbe(ObjectHandle handle, Visit&& visit) noexcept {
        auto resolved = world->Objects().Resolve<ConsoleProbe>(world->Access(), handle);
        if (!resolved) {
            return false;
        }

        auto object = resolved.Value().Get();
        if (!object) {
            return false;
        }

        visit(*object.Value());
        return true;
    }

    // 콘솔 줄 하나를 실행하고 출력을 돌려준다.
    StringView Console(StringView line) noexcept {
        CHECK(Run(fixture.Context(), console, line) == ConsoleLineResult::CommandQueued);
        return console->text.View();
    }

    SystemAllocator allocator;
    ConfigFixture fixture;
    CheatScene cheatScene;
    SharedPtr<ConsoleText> console;
    UniquePtr<World> world;
    Array<RootRef<Object>> roots;
    bool ready = false;
};

// obj.list 시험의 객체 다섯이다.
struct ListedProbes {
    explicit ListedProbes(ObjectScene& scene) noexcept {
        const TypeId probe = TypeIdOf<ConsoleProbe>();
        const TypeId child = TypeIdOf<ConsoleProbeChild>();
        handles[0] = scene.Make(probe, {}, "ProbeA");
        handles[1] = scene.Make(child, {}, "ProbeB");
        handles[2] = scene.Make(probe, handles[1], "");
        handles[3] = scene.Make(probe, handles[0], "Inner");
        handles[4] = scene.Make(probe, {}, "");
        for (const ObjectHandle handle : handles) {
            made = made && handle != ObjectHandle{};
        }
    }

    // obj.list ConsoleProbe의 기대 출력을 slot 순서로 out에 쓴다.
    Result<void> Expected(String& out) const noexcept {
        usize order[ListedProbeCount] = {0, 1, 2, 3, 4};
        for (usize at = 1; at < ListedProbeCount; ++at) {
            for (usize back = at;
                 back > 0 && handles[order[back]].slot < handles[order[back - 1]].slot; --back) {
                const usize swapped = order[back];
                order[back] = order[back - 1];
                order[back - 1] = swapped;
            }
        }

        for (const usize index : order) {
            char line[LineBytes];
            snprintf(line, sizeof(line), "%s %s %s\n", IdText(handles[index]).text, types[index],
                     designations[index]);
            if (auto appended = out.TryAppend(line); !appended) {
                return appended;
            }
        }

        return Result<void>::Success();
    }

    ObjectHandle handles[ListedProbeCount];
    const char* types[ListedProbeCount] = {"ConsoleProbe", "ConsoleProbeChild", "ConsoleProbe",
                                           "ConsoleProbe", "ConsoleProbe"};
    const char* designations[ListedProbeCount] = {"ProbeA", "ProbeB", "ProbeB:", "ProbeA:Inner",
                                                  "-"};
    bool made = true;
};

// cheats의 CheatBravo 인스턴스 handle이다(없으면 빈 handle).
ObjectHandle FindBravo(World& world, const CheatSystem& cheats) noexcept {
    for (usize index = 0; index < cheats.CheatSetCount(); ++index) {
        const ObjectHandle handle = cheats.CheatSetAt(index);
        if (world.Objects().Resolve<CheatBravo>(world.Access(), handle)) {
            return handle;
        }
    }

    return {};
}

} // namespace

// obj.list는 클래스와 파생의 살아 있는 객체를 slot 순서로 `#<slot>:<generation> <클래스> <지정>`
// 줄로 쓴다. 지정은 outermost 이름, `이름:경로`, 대표 자식 `이름:`, 왕복하지 않으면 `-`다.
TEST(ObjectConsole_ListsLiveObjectsOfAClass) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    ListedProbes probes(scene);
    REQUIRE(probes.made);
    String expected(scene.allocator);
    REQUIRE(probes.Expected(expected));
    CHECK(scene.Console("obj.list ConsoleProbe") == expected.View());

    // 파생 클래스만, 도구 이름은 대소문자를 무시한다.
    char line[LineBytes];
    snprintf(line, sizeof(line), "%s ConsoleProbeChild ProbeB\n", IdText(probes.handles[1]).text);
    CHECK(scene.Console("obj.list consoleprobechild") == StringView(line));

    // 목록의 id·이름 지정은 그대로 obj.get에 넣을 수 있다(왕복).
    for (usize index = 0; index < ListedProbeCount; ++index) {
        REQUIRE(scene.WithProbe(probes.handles[index], [&](ConsoleProbe& probe) noexcept {
            probe.health = static_cast<int32>(index + 10);
        }));
        snprintf(line, sizeof(line), "health=%d\n", static_cast<int>(index + 10));
        char command[LineBytes];
        snprintf(command, sizeof(command), "obj.get %s health", IdText(probes.handles[index]).text);
        CHECK(scene.Console(command) == StringView(line));
        if (index != ListedProbeCount - 1) {
            snprintf(command, sizeof(command), "obj.get %s health", probes.designations[index]);
            CHECK(scene.Console(command) == StringView(line));
        }
    }

    // 대표 자식이 있는 outermost도 이름으로는 자신이다.
    CHECK(scene.Console("obj.get ProbeB health") == "health=11\n");
    CHECK(scene.Console("obj.get ProbeB: health") == "health=12\n");
}

// 클래스가 아니거나 모르는 이름, 인자 수 오류는 사유 줄이다.
TEST(ObjectConsole_ListRejectsBadClassesAndArguments) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    CHECK(scene.Console("obj.list CheatSpot") == "obj.list CheatSpot is not a class\n");
    CHECK(scene.Console("obj.list NoSuchThing") == "obj.list NoSuchThing is not a known class\n");
    CHECK(scene.Console("obj.list") == "obj.list has too few arguments\nusage: obj.list <class>\n");
    CHECK(scene.Console("obj.list ConsoleProbe extra") ==
          "obj.list has too many arguments\nusage: obj.list <class>\n");

    // 객체가 없는 클래스는 빈 출력이다.
    CHECK(scene.Console("obj.list ConsoleProbe").IsEmpty());
}

// ObjectConsoleMaxLines를 넘으면 그만큼 쓰고 남은 수를 한 줄로 쓴다.
TEST(ObjectConsole_ListStopsAtTheLineLimit) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    constexpr usize Extra = 2;
    for (usize index = 0; index < ObjectConsoleMaxLines + Extra; ++index) {
        REQUIRE(scene.Make(TypeIdOf<ConsoleProbe>(), {}, "") != ObjectHandle{});
    }

    const StringView text = scene.Console("obj.list ConsoleProbe");
    usize lines = 0;
    for (usize at = 0; at < text.ByteCount(); ++at) {
        lines += text.Data()[at] == '\n' ? 1 : 0;
    }

    CHECK(lines == ObjectConsoleMaxLines + 1);
    const StringView tail = "\n... 2 more\n";
    CHECK(text.ByteCount() > tail.ByteCount() &&
          text.SliceBytes(text.ByteCount() - tail.ByteCount(), tail.ByteCount()) == tail);

    // 딱 상한이면 남은 줄이 없다.
    scene.roots.Clear();
    REQUIRE(scene.world->Objects().Collect(scene.world->Access()));
    for (usize index = 0; index < ObjectConsoleMaxLines; ++index) {
        REQUIRE(scene.Make(TypeIdOf<ConsoleProbe>(), {}, "") != ObjectHandle{});
    }

    CHECK(Lacks(scene.Console("obj.list ConsoleProbe"), "more"));
}

// obj.get은 경로와 그 아래 줄을 쓴다. 한 줄로 묶인 컨테이너의 원소는 그 컨테이너 줄이다.
TEST(ObjectConsole_GetShowsValuesUnderAPath) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    const ObjectHandle probe = scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeA");
    REQUIRE(probe != ObjectHandle{});
    REQUIRE(scene.WithProbe(probe, [](ConsoleProbe& value) noexcept {
        value.health = 5;
        value.spot.x = 2.f;
        value.spot.depth.level = 4;
        CHECK(value.values.TryPushBack(1) && value.values.TryPushBack(2) &&
              value.values.TryPushBack(3));
    }));

    CHECK(scene.Console("obj.get ProbeA health") == "health=5\n");
    CHECK(scene.Console("obj.get ProbeA fixed") == "fixed=7\n");
    CHECK(scene.Console("obj.get ProbeA values") == "values=1,2,3\n");
    CHECK(scene.Console("obj.get ProbeA values[1]") == "values=1,2,3\n");
    CHECK(scene.Console("obj.get ProbeA buddy") == "buddy=none\n");

    const StringView spot = scene.Console("obj.get ProbeA spot");
    CHECK(Contains(spot, "spot.x=2\n") && Contains(spot, "spot.y=0\n") &&
          Contains(spot, "spot.depth.level=4\n") && Contains(spot, "spot.depth.scale="));
    CHECK(Lacks(spot, "health"));

    const StringView depth = scene.Console("obj.get ProbeA spot.depth");
    CHECK(Contains(depth, "spot.depth.level=4\n") && Lacks(depth, "spot.x"));
    CHECK(scene.Console("obj.get ProbeA spot.depth.level") == "spot.depth.level=4\n");

    // 경로 앞부분만 같은 이름·없는 경로·단일 값 아래 경로는 값이 없다.
    CHECK(scene.Console("obj.get ProbeA spo") == "obj.get ProbeA has no value at spo\n");
    CHECK(scene.Console("obj.get ProbeA nope") == "obj.get ProbeA has no value at nope\n");
    CHECK(scene.Console("obj.get ProbeA health.x") == "obj.get ProbeA has no value at health.x\n");

    // 경로 해석은 대소문자를 무시하므로 줄도 정규 경로로 고른다.
    CHECK(scene.Console("obj.get ProbeA Health") == "health=5\n");
    CHECK(scene.Console("obj.get ProbeA Spot.Depth.LEVEL") == "spot.depth.level=4\n");
    CHECK(scene.Console("obj.get ProbeA VALUES[1]") == "values=1,2,3\n");
}

// 없는 객체·사라진 id·형식이 틀린 지정은 not found, 인자 수 오류는 사유 줄이다.
TEST(ObjectConsole_GetRejectsMissingObjectsAndArguments) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    const ObjectHandle probe = scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeA");
    REQUIRE(probe != ObjectHandle{});
    CHECK(scene.Console("obj.get Nobody health") == "obj.get Nobody not found\n");
    CHECK(scene.Console("obj.get ProbeA:Missing health") == "obj.get ProbeA:Missing not found\n");
    // 대표 자식이 없는 outermost의 빈 경로다.
    CHECK(scene.Console("obj.get ProbeA: health") == "obj.get ProbeA: not found\n");
    CHECK(scene.Console("obj.get :x health") == "obj.get :x not found\n");
    CHECK(scene.Console("obj.get #x:1 health") == "obj.get #x:1 not found\n");
    CHECK(scene.Console("obj.get #1 health") == "obj.get #1 not found\n");

    char command[LineBytes];
    char expected[LineBytes];
    const ObjectHandle stale{probe.registry, probe.slot, probe.generation + 1};
    snprintf(command, sizeof(command), "obj.get %s health", IdText(stale).text);
    snprintf(expected, sizeof(expected), "obj.get %s not found\n", IdText(stale).text);
    CHECK(scene.Console(command) == StringView(expected));
    const ObjectHandle zero{probe.registry, probe.slot, 0};
    snprintf(command, sizeof(command), "obj.get %s health", IdText(zero).text);
    snprintf(expected, sizeof(expected), "obj.get %s not found\n", IdText(zero).text);
    CHECK(scene.Console(command) == StringView(expected));

    // 파괴되어 회수된 객체의 id다.
    snprintf(command, sizeof(command), "obj.get %s health", IdText(probe).text);
    snprintf(expected, sizeof(expected), "obj.get %s not found\n", IdText(probe).text);
    scene.roots.Clear();
    REQUIRE(scene.world->Objects().Collect(scene.world->Access()));
    CHECK(scene.Console(command) == StringView(expected));
    CHECK(scene.Console("obj.get ProbeA health") == "obj.get ProbeA not found\n");

    CHECK(scene.Console("obj.get ProbeA") ==
          "obj.get has too few arguments\nusage: obj.get <object> <path>\n");
    CHECK(scene.Console("obj.get ProbeA health more") ==
          "obj.get has too many arguments\nusage: obj.get <object> <path>\n");
}

// obj.set은 ReflectionText 대입으로 값을 바꾸고 그 경로의 줄을 쓴다. ReadOnly·검증 hook·형식
// 오류는 진단 줄이고 값은 그대로다.
TEST(ObjectConsole_SetChangesValuesThroughReflection) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    const ObjectHandle probe = scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeA");
    REQUIRE(probe != ObjectHandle{});
    CHECK(scene.Console("obj.set ProbeA health 42") == "health=42\n");
    CHECK(scene.Console("obj.set ProbeA spot.depth.level   3  ") == "spot.depth.level=3\n");
    CHECK(scene.Console("obj.set ProbeA values 4,5") == "values=4,5\n");
    CHECK(scene.Console("obj.set ProbeA values[0] 9") == "values=9,5\n");
    int32 health = 0;
    int32 level = 0;
    usize count = 0;
    REQUIRE(scene.WithProbe(probe, [&](ConsoleProbe& value) noexcept {
        health = value.health;
        level = value.spot.depth.level;
        count = value.values.Size();
    }));
    CHECK(health == 42 && level == 3 && count == 2);

    // 거부된 대입은 진단 줄이고 값을 바꾸지 않는다.
    CHECK(Contains(scene.Console("obj.set ProbeA fixed 1"), "obj.set ProbeA fixed: "));
    CHECK(Contains(scene.Console("obj.set ProbeA spot.x -1"), "obj.set ProbeA spot: "));
    CHECK(Contains(scene.Console("obj.set ProbeA health many"), "obj.set ProbeA health: "));
    CHECK(Contains(scene.Console("obj.set ProbeA nope 1"), "obj.set ProbeA nope: "));
    int32 fixed = 0;
    float x = 1.f;
    REQUIRE(scene.WithProbe(probe, [&](ConsoleProbe& value) noexcept {
        fixed = value.fixed;
        x = value.spot.x;
        health = value.health;
    }));
    CHECK(fixed == 7 && x == 0.f && health == 42);

    CHECK(scene.Console("obj.set ProbeA health") ==
          "obj.set has too few arguments\nusage: obj.set <object> <path> <value>\n");
    CHECK(scene.Console("obj.set ProbeA") ==
          "obj.set has too few arguments\nusage: obj.set <object> <path> <value>\n");
    CHECK(scene.Console("obj.set Nobody health 1") == "obj.set Nobody not found\n");

    // 경로 낱말의 `=`는 다른 경로 대입이 되므로, 닫히지 않은 `[`는 경로가 끝나지 않으므로 거부한다.
    CHECK(scene.Console("obj.set ProbeA health=3 4") ==
          "obj.set ProbeA health=3: path must not contain '='\n");
    CHECK(scene.Console("obj.set ProbeA values[ 1") ==
          "obj.set ProbeA values[: path has an unclosed '[' or quote\n");
    // 대소문자가 다른 경로도 정규 경로 줄을 쓴다.
    CHECK(scene.Console("obj.set ProbeA HEALTH 2") == "health=2\n");
    REQUIRE(scene.WithProbe(probe, [&](ConsoleProbe& value) noexcept { health = value.health; }));
    CHECK(health == 2);
}

// 사라진 id(세대+1·세대 0·회수된 id)는 not found이고 같은 slot의 새 객체를 바꾸지 않는다.
TEST(ObjectConsole_SetRejectsMissingIds) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    const ObjectHandle probe = scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeA");
    REQUIRE(probe != ObjectHandle{});
    char command[LineBytes];
    char expected[LineBytes];
    const ObjectHandle stale{probe.registry, probe.slot, probe.generation + 1};
    const ObjectHandle zero{probe.registry, probe.slot, 0};
    const ObjectHandle missingIds[] = {stale, zero};
    for (const ObjectHandle missing : missingIds) {
        snprintf(command, sizeof(command), "obj.set %s health 1", IdText(missing).text);
        snprintf(expected, sizeof(expected), "obj.set %s not found\n", IdText(missing).text);
        CHECK(scene.Console(command) == StringView(expected));
    }

    int32 health = -1;
    REQUIRE(scene.WithProbe(probe, [&](ConsoleProbe& value) noexcept { health = value.health; }));
    CHECK(health == 0);

    // 회수된 id다. 회수 뒤 만든 객체가 그 slot을 다시 써도 옛 세대로는 닿지 않는다.
    snprintf(command, sizeof(command), "obj.set %s health 1", IdText(probe).text);
    snprintf(expected, sizeof(expected), "obj.set %s not found\n", IdText(probe).text);
    scene.roots.Clear();
    REQUIRE(scene.world->Objects().Collect(scene.world->Access()));
    const ObjectHandle fresh = scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeB");
    REQUIRE(fresh != ObjectHandle{});
    CHECK(scene.Console(command) == StringView(expected));
    health = -1;
    REQUIRE(scene.WithProbe(fresh, [&](ConsoleProbe& value) noexcept { health = value.health; }));
    CHECK(health == 0);
}

// 소프트 참조는 `<AssetId>`·`<AssetId>:<경로>`·none으로 왕복하고 형식이 틀리면 거부한다.
TEST(ObjectConsole_SetRoundTripsSoftReferences) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    const ObjectHandle probe = scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeA");
    REQUIRE(probe != ObjectHandle{});
    CHECK(scene.Console("obj.get ProbeA target") == "target=none\n");
    CHECK(scene.Console("obj.set ProbeA target 00112233-4455-6677-8899-aabbccddeeff") ==
          "target=00112233-4455-6677-8899-aabbccddeeff\n");
    CHECK(scene.Console("obj.set ProbeA target 00112233-4455-6677-8899-aabbccddeeff:Body.Socket") ==
          "target=00112233-4455-6677-8899-aabbccddeeff:Body.Socket\n");
    bool pathKept = false;
    REQUIRE(scene.WithProbe(probe, [&](ConsoleProbe& value) noexcept {
        pathKept = !value.target.asset.IsNull() && value.target.objectPath.View() == "Body.Socket";
    }));
    CHECK(pathKept);

    // 36자 미만, 37번째가 `:`가 아님, 형식이 틀린 Guid, 대문자 Guid(표기는 소문자 하나뿐)는
    // 진단이고 값은 그대로다.
    CHECK(Contains(scene.Console("obj.set ProbeA target 00112233-4455-6677-8899-aabbccddeef"),
                   "obj.set ProbeA target: "));
    CHECK(Contains(scene.Console("obj.set ProbeA target 00112233-4455-6677-8899-aabbccddeeff/x"),
                   "obj.set ProbeA target: "));
    CHECK(Contains(scene.Console("obj.set ProbeA target zz112233-4455-6677-8899-aabbccddeeff"),
                   "obj.set ProbeA target: "));
    CHECK(Contains(scene.Console("obj.set ProbeA target 00112233-4455-6677-8899-AABBCCDDEEFF"),
                   "obj.set ProbeA target: "));
    CHECK(scene.Console("obj.get ProbeA target") ==
          "target=00112233-4455-6677-8899-aabbccddeeff:Body.Socket\n");

    CHECK(scene.Console("obj.set ProbeA target none") == "target=none\n");
    bool cleared = false;
    REQUIRE(scene.WithProbe(
        probe, [&](ConsoleProbe& value) noexcept { cleared = value.target.IsNull(); }));
    CHECK(cleared);
}

// 생성 트랜잭션 중에는 목록을 얻지 못한다(Busy 실패 줄).
TEST(ObjectConsole_ListReportsBusyRegistry) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    REQUIRE(scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeA") != ObjectHandle{});
    {
        ConstructionContext construction(scene.world->Objects(), scene.world->Access());
        REQUIRE(construction.Create<ConsoleProbe>(TypeIdOf<ConsoleProbe>()));
        CHECK(scene.Console("obj.list ConsoleProbe") == "obj.list failed (Busy)\n");
    }

    CHECK(Contains(scene.Console("obj.list ConsoleProbe"), " ConsoleProbe ProbeA\n"));
}

// 참조 값은 `#<slot>:<generation>`로 쓰고 세 지정 형식과 none으로 받는다. 기대 타입의 파생이
// 아니면 거부한다.
TEST(ObjectConsole_SetResolvesObjectReferences) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    const ObjectHandle first = scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeA");
    const ObjectHandle second = scene.Make(TypeIdOf<ConsoleProbeChild>(), {}, "ProbeB");
    const ObjectHandle inner = scene.Make(TypeIdOf<ConsoleProbe>(), first, "Inner");
    REQUIRE(first != ObjectHandle{} && second != ObjectHandle{} && inner != ObjectHandle{});

    char expected[LineBytes];
    snprintf(expected, sizeof(expected), "buddy=%s\n", IdText(second).text);
    CHECK(scene.Console("obj.set ProbeA buddy ProbeB") == StringView(expected));
    ObjectHandle buddy;
    REQUIRE(scene.WithProbe(first,
                            [&](ConsoleProbe& value) noexcept { buddy = value.buddy.Handle(); }));
    CHECK(buddy == second);

    snprintf(expected, sizeof(expected), "buddy=%s\n", IdText(inner).text);
    CHECK(scene.Console("obj.set ProbeA buddy ProbeA:Inner") == StringView(expected));

    char command[LineBytes];
    snprintf(command, sizeof(command), "obj.set ProbeA buddy %s", IdText(first).text);
    snprintf(expected, sizeof(expected), "buddy=%s\n", IdText(first).text);
    CHECK(scene.Console(command) == StringView(expected));

    CHECK(scene.Console("obj.set ProbeA buddy none") == "buddy=none\n");
    REQUIRE(scene.WithProbe(first,
                            [&](ConsoleProbe& value) noexcept { buddy = value.buddy.Handle(); }));
    CHECK(buddy == ObjectHandle{});

    // 없는 객체와 기대 타입(ConsoleProbe)의 파생이 아닌 객체(치트 집합 인스턴스)는 진단이다.
    CHECK(Contains(scene.Console("obj.set ProbeA buddy Nobody"), "obj.set ProbeA buddy: "));
    CheatSystem* cheats = scene.world->GetSubsystem<CheatSystem>();
    REQUIRE(cheats != nullptr);
    const ObjectHandle bravo = FindBravo(*scene.world, *cheats);
    REQUIRE(bravo != ObjectHandle{});
    snprintf(command, sizeof(command), "obj.set ProbeA buddy %s", IdText(bravo).text);
    CHECK(Contains(scene.Console(command), "obj.set ProbeA buddy: "));
    REQUIRE(scene.WithProbe(first,
                            [&](ConsoleProbe& value) noexcept { buddy = value.buddy.Handle(); }));
    CHECK(buddy == ObjectHandle{});
}

// 장부 밖 객체(치트 집합 인스턴스 — 이름 없는 outermost)도 id로 보고 바꾼다.
TEST(ObjectConsole_SetReachesCheatSetInstances) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    CheatSystem* cheats = scene.world->GetSubsystem<CheatSystem>();
    REQUIRE(cheats != nullptr);
    const ObjectHandle bravo = FindBravo(*scene.world, *cheats);
    REQUIRE(bravo != ObjectHandle{});

    char line[LineBytes];
    snprintf(line, sizeof(line), "%s CheatBravo -\n", IdText(bravo).text);
    CHECK(scene.Console("obj.list CheatBravo") == StringView(line));

    char command[LineBytes];
    snprintf(command, sizeof(command), "obj.set %s power 9", IdText(bravo).text);
    CHECK(scene.Console(command) == "power=9\n");
    auto resolved = scene.world->Objects().Resolve<CheatBravo>(scene.world->Access(), bravo);
    REQUIRE(resolved);
    auto object = resolved.Value().Get();
    REQUIRE(object);
    CHECK(object.Value()->power == 9);
}

// obj.set은 치트다: Global이 꺼지면 넣을 때 거부하고, World 범위가 꺼지면 실행 때 거부한다.
// obj.list·obj.get은 치트가 아니다.
TEST(ObjectConsole_SetNeedsCheats) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    const ObjectHandle probe = scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeA");
    REQUIRE(probe != ObjectHandle{});
    ConfigContext& settings = scene.Settings();
    const SharedPtr<ConsoleText>& console = scene.console;

    REQUIRE(cvar::CheatsEnabled.Set(false));
    REQUIRE(settings.Sync());
    CHECK(Run(settings, console, "obj.set ProbeA health 1") == ConsoleLineResult::Rejected);
    CHECK(Contains(console->text.View(),
                   "obj.set is a cheat and cheats are disabled (cheat.enabled is false)"));
    CHECK(scene.Console("obj.get ProbeA health") == "health=0\n");
    CHECK(Contains(scene.Console("obj.list ConsoleProbe"), " ConsoleProbe ProbeA\n"));

    REQUIRE(cvar::CheatsEnabled.Clear());
    REQUIRE(cvar::CheatsEnabled.Set(false, {.scope = scene.world->CVarScope()}));
    REQUIRE(settings.Sync());
    CHECK(scene.Console("obj.set ProbeA health 1") ==
          "obj.set is a cheat and cheats are disabled (cheat.enabled is false)\n");
    CHECK(scene.Console("obj.get ProbeA health") == "health=0\n");

    REQUIRE(cvar::CheatsEnabled.Set(true, {.scope = scene.world->CVarScope()}));
    REQUIRE(settings.Sync());
    CHECK(scene.Console("obj.set ProbeA health 1") == "health=1\n");
}

// World 둘이면 뒤 World가 처리하고, 그 World가 끝나면 앞 World로 돌아가며, 모두 끝나면 처리기가
// 없다.
TEST(ObjectConsole_CommandsFollowTheLatestWorld) {
    ObjectScene scene;
    REQUIRE(scene.ready);
    if constexpr (IsReleaseBuild) {
        return;
    }

    const ObjectHandle probe = scene.Make(TypeIdOf<ConsoleProbe>(), {}, "ProbeA");
    REQUIRE(probe != ObjectHandle{});
    UniquePtr<World> second =
        scene.cheatScene.MakeWorld("Second", SecondWorldContext, &scene.fixture.Context());
    REQUIRE(second);
    CHECK(scene.Console("obj.get ProbeA health") == "obj.get ProbeA not found\n");
    second.Reset();
    CHECK(scene.Console("obj.get ProbeA health") == "health=0\n");

    scene.roots.Clear();
    scene.world.Reset();
    ConfigContext& settings = scene.Settings();
    const char* const lines[] = {"obj.list ConsoleProbe", "obj.get ProbeA health",
                                 "obj.set ProbeA health 1"};
    const char* const names[] = {"obj.list", "obj.get", "obj.set"};
    for (usize index = 0; index < sizeof(lines) / sizeof(lines[0]); ++index) {
        CHECK(Run(settings, scene.console, lines[index]) == ConsoleLineResult::Rejected);
        char expected[LineBytes];
        snprintf(expected, sizeof(expected), "%s has no handler", names[index]);
        CHECK(Contains(scene.console->text.View(), expected));
    }
}

} // namespace rocks::test::object_console_tests_file
