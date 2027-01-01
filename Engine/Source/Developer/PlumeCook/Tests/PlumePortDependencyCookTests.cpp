#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookTestScene.h"

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetFileSystemBackend.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeGraphPortDefault.generated.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <Plume/PlumePortDefaultObjects.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>
#include <PlumeSchema/PlumePortDefaults.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>

// PU8d2 포트 이미터 의존 쿠킹 시험이다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.8·9.10.9절): 입자 갱신 포트가 다른 이미터를 읽으면 쿠킹이 판 의존에 더해 한 번 다시
// 컴파일하고(너겟 저장 수 둘), 이미터 실행 차례가 바뀐다. 의존 없음·판 의존과 겹침은 다시
// 컴파일하지 않는다. 자기 의존은 빠지고, 모르는 이름은 Warning 뒤 건너뛰며, 순환은 8.21절
// 규칙(Warning 한 번)이다. User 근원은 시스템 기본 객체를 보고, 시스템 스크립트(이미터 스크립트가
// 합쳐지는 곳) 포트는 차례에 들어가지 않는다. GPU 이미터의 단계 스크립트 포트도 의존이다(PU10a2c —
// 08.32.9.1절).
namespace rocks::plume_port_dependency_cook_test {

using namespace plume_compiler_test;
using namespace plume_system_cook_test;

namespace {

constexpr int32 SlotA = 0;
constexpr int32 SlotB = 1;
constexpr uint64 OneCompile = 1;
constexpr uint64 TwoCompiles = 2;
constexpr StringView MissingName = "Missing";
constexpr StringView MissingWarning = "Plume emitter {Emitter} of system {System} depends on "
                                      "emitter {Dependency}, which is not in the system";

// 너겟 캐시다(저장 수로 컴파일 수를 센다).
struct DependencyNuggets {
    explicit DependencyNuggets(Allocator& allocator) noexcept
        : project("plume_port_dependency_nuggets"), settings(allocator),
          cache(allocator, platform::PhysicalFileSystem(), clock) {
        ready = project.made &&
                static_cast<bool>(settings.localPath.TryAssign(NuggetDefaultLocalPath)) &&
                static_cast<bool>(cache.Open(settings, project.Root()));
    }

    asset_database_test::TempProject project;
    NuggetCacheSettings settings;
    NuggetSystemClock clock;
    NuggetCache cache;
    bool ready = false;
};

// 한 경우의 설정이다(빈 이름은 그 포트에 의존 없음).
struct DependencyCase {
    // 이미터 A 입자 갱신 포트(EmitterFx)·이미터 B 입자 갱신 포트·User 포트·시스템 갱신 포트의 의존
    // 이름이다.
    StringView emitterA;
    StringView emitterB;
    StringView user;
    StringView system;
    // 이미터 A 판 의존에 B를 둔다.
    bool versionDependsOnB = false;
    // 이미터 A를 GPU로 두고 emitterA 의존을 입자 갱신 대신 단계 스크립트 포트에 둔다.
    bool stage = false;
};

// 쿠킹 결과 이미터 차례의 최대 원소 수다(시험 시스템의 이미터 둘).
constexpr usize DependencyMaxOrder = 2;

// 한 경우의 결과다. 장면 allocator보다 오래 살므로 힙 컨테이너를 두지 않는다.
struct DependencyResult {
    bool cooked = false;
    uint64 stored = 0;
    uint32 cycleWarnings = 0;
    // 쿠킹 뒤 에디터 이미터 A 판 의존 수다(쿠킹은 고치지 않는다).
    usize editorDependencies = 0;
    int32 order[DependencyMaxOrder]{};
    usize orderCount = 0;
};

// owner의 node 기본값(시험 포트, dependsOn)을 만들어 표에 더한다.
template <class Owner>
void AddDefault(PortCookScene& scene, ObjectHandle owner, Guid node,
                StringView dependsOn) noexcept {
    auto made = PlumeNewPortDefault(scene.Objects(), scene.Access(), owner, node,
                                    TypeIdOf<PlumeFixturePort>());
    Need(static_cast<bool>(made), "port default was not made");
    const ObjectHandle port = made.Value().Handle();
    Need(scene.At<PlumeFixturePort>(port).dependsOn.TryAssign(dependsOn).IsOk(), "copy failed");
    scene.WithOwner<Owner>(owner, [&](Owner& value) noexcept {
        auto added = scene.Objects().AddElement(scene.Access(), owner, value.portDefaults);
        if (!added) {
            return false;
        }

        PlumeGraphPortDefault& entry = value.portDefaults[added.Value()];
        entry.node = node;
        return scene.Objects()
            .SetElementReference(scene.Access(), owner, value.portDefaults, added.Value(),
                                 entry.port, port)
            .IsOk();
    });
}

// 두 이미터(A·B) 시스템을 경우대로 만들어 너겟 캐시로 쿠킹하고 결과 차례를 읽는다.
DependencyResult CookCase(const DependencyCase& settings) noexcept {
    PortCookScene scene;
    Need(scene.ready, "port cook scene did not start");
    DependencyResult result;
    SystemCookShape shape;
    shape.callScript = false;
    shape.emitterPort = !settings.stage;
    shape.stagePort = settings.stage;
    shape.secondEmitter = true;
    shape.userPort = !settings.user.IsEmpty();
    shape.systemPort = !settings.system.IsEmpty();
    scene.Build(shape);
    AddDefault<PlumeEmitterVersion>(scene, scene.emitterVersion,
                                    settings.stage ? scene.stagePortNode : scene.emitterPortNode,
                                    settings.emitterA);
    AddDefault<PlumeEmitterVersion>(scene, scene.secondEmitterVersion, scene.secondPortNode,
                                    settings.emitterB);
    if (shape.systemPort) {
        AddDefault<PlumeSystem>(scene, scene.system, scene.systemPortNode, settings.system);
    }

    if (shape.userPort) {
        const ObjectHandle user = scene.NewInner<PlumeFixturePort>(scene.system, "UserPort");
        Need(scene.At<PlumeFixturePort>(user).dependsOn.TryAssign(settings.user).IsOk(),
             "copy failed");
        scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& value) noexcept {
            const ObjectHandle targets[1] = {user};
            return scene.Objects()
                .AssignReferences(scene.Access(), scene.system, value.userParameterObjects,
                                  Span<const ObjectHandle>(targets))
                .IsOk();
        });
    }

    if (settings.versionDependsOnB) {
        Need(scene.At<PlumeEmitterVersion>(scene.emitterVersion)
                 .emitterDependencies.TryPushBack(StageEmitterId(SlotB))
                 .IsOk(),
             "dependency was not added");
    }

    DependencyNuggets nuggets(scene.env.allocator);
    Need(nuggets.ready, "nugget cache did not open");
    SystemCookOut out(scene.env.allocator);
    SystemCookOpener opener;
    result.cooked = static_cast<bool>(scene.Cook(out, &opener, &nuggets.cache));
    result.stored = nuggets.cache.Stats().stored;
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.warning && warning.code == AssetDiagnosticCode::PlumeSystemCompileWarning &&
            warning.setting == static_cast<uint32>(PlumeCompileMessageCode::EmitterOrderCycle)) {
            ++result.cycleWarnings;
        }
    }

    result.editorDependencies =
        scene.At<PlumeEmitterVersion>(scene.emitterVersion).emitterDependencies.Size();
    if (!result.cooked) {
        return result;
    }

    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    const Array<uint8> compiled = scene.LoadedCompiled(loaded);
    PlumeCompiledSystemData data;
    Need(static_cast<bool>(ReadPlumeCompiledSystemData(compiled.View(), data)),
         "compiled data was not read");
    Need(data.emitterOrder.Size() <= DependencyMaxOrder, "emitter order is too long");
    for (const int32 slot : data.emitterOrder) {
        result.order[result.orderCount++] = slot;
    }

    return result;
}

bool OrderIs(const DependencyResult& result, int32 first, int32 second) noexcept {
    return result.orderCount == DependencyMaxOrder && result.order[0] == first &&
           result.order[1] == second;
}

} // namespace

// 의존 없음은 한 번 컴파일과 slot 차례, 입자 갱신 포트가 B를 읽으면(대소문자 무시) 다시 컴파일
// 한 번과 B 먼저다. B의 자기 의존은 빠진다. 판 의존과 겹치면 다시 컴파일하지 않는다.
TEST(PlumeSystemCook_PortEmitterDependencies) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);

    const DependencyResult none = CookCase(DependencyCase{});
    REQUIRE(none.cooked);
    CHECK(none.stored == OneCompile);
    CHECK(OrderIs(none, SlotA, SlotB));

    const DependencyResult depends = CookCase(DependencyCase{.emitterA = "b",
                                                             .emitterB = SystemEmitterB,
                                                             .user = {},
                                                             .system = {},
                                                             .versionDependsOnB = false});
    REQUIRE(depends.cooked);
    CHECK(depends.stored == TwoCompiles);
    CHECK(OrderIs(depends, SlotB, SlotA));
    CHECK(depends.cycleWarnings == 0);
    CHECK(depends.editorDependencies == 0);

    const DependencyResult overlap = CookCase(DependencyCase{.emitterA = SystemEmitterB,
                                                             .emitterB = {},
                                                             .user = {},
                                                             .system = {},
                                                             .versionDependsOnB = true});
    REQUIRE(overlap.cooked);
    CHECK(overlap.stored == OneCompile);
    CHECK(OrderIs(overlap, SlotB, SlotA));
    CHECK(overlap.editorDependencies == 1);
    CHECK(logs.Count(LogLevel::Warning, MissingWarning) == 0);
}

// 모르는 이름은 Warning 한 번 뒤 건너뛴다(다시 컴파일 없음). 순환은 8.21절 규칙으로 뒤 간선을
// 무시하고 순환 Warning은 마지막 컴파일 것 한 번이다.
TEST(PlumeSystemCook_PortEmitterDependencyIssues) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);

    const DependencyResult missing = CookCase(DependencyCase{.emitterA = MissingName,
                                                             .emitterB = {},
                                                             .user = {},
                                                             .system = {},
                                                             .versionDependsOnB = false});
    REQUIRE(missing.cooked);
    CHECK(missing.stored == OneCompile);
    CHECK(OrderIs(missing, SlotA, SlotB));
    CHECK(logs.Count(LogLevel::Warning, MissingWarning) == 1);

    const DependencyResult cycle = CookCase(DependencyCase{.emitterA = SystemEmitterB,
                                                           .emitterB = SystemEmitterA,
                                                           .user = {},
                                                           .system = {},
                                                           .versionDependsOnB = false});
    REQUIRE(cycle.cooked);
    CHECK(cycle.stored == TwoCompiles);
    CHECK(cycle.orderCount == DependencyMaxOrder);
    CHECK(cycle.cycleWarnings == 1);
}

// User 근원은 시스템 기본 객체의 의존을 쓰고(이미터 A 입자 갱신이 User 포트를 읽는다), 시스템 갱신
// 포트의 의존은 차례에 들어가지 않는다.
TEST(PlumeSystemCook_PortEmitterDependencySources) {
    const DependencyResult user = CookCase(DependencyCase{.emitterA = {},
                                                          .emitterB = {},
                                                          .user = SystemEmitterB,
                                                          .system = {},
                                                          .versionDependsOnB = false});
    REQUIRE(user.cooked);
    CHECK(user.stored == TwoCompiles);
    CHECK(OrderIs(user, SlotB, SlotA));

    const DependencyResult system = CookCase(DependencyCase{.emitterA = {},
                                                            .emitterB = {},
                                                            .user = {},
                                                            .system = SystemEmitterA,
                                                            .versionDependsOnB = false});
    REQUIRE(system.cooked);
    CHECK(system.stored == OneCompile);
    CHECK(OrderIs(system, SlotA, SlotB));
}

// GPU 이미터의 단계 스크립트 포트도 의존이다(08.32.9.1절 — UE는 GPU 합본 계산 스크립트에서 찾음,
// NiagaraSystem.cpp:2329): 단계만 B를 읽어도 다시 컴파일 한 번과 B 먼저다.
TEST(PlumeSystemCook_PortEmitterDependencyStage) {
    const DependencyResult stage = CookCase(DependencyCase{.emitterA = SystemEmitterB,
                                                           .emitterB = {},
                                                           .user = {},
                                                           .system = {},
                                                           .versionDependsOnB = false,
                                                           .stage = true});
    REQUIRE(stage.cooked);
    CHECK(stage.stored == TwoCompiles);
    CHECK(OrderIs(stage, SlotB, SlotA));

    const DependencyResult none = CookCase(DependencyCase{.emitterA = {},
                                                          .emitterB = {},
                                                          .user = {},
                                                          .system = {},
                                                          .versionDependsOnB = false,
                                                          .stage = true});
    REQUIRE(none.cooked);
    CHECK(none.stored == OneCompile);
    CHECK(OrderIs(none, SlotA, SlotB));
}

} // namespace rocks::plume_port_dependency_cook_test

#endif
