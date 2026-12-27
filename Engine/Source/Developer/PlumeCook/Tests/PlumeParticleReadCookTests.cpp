#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookTestScene.h"

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetFileSystemBackend.h>
#include <Plume/ParticleReadPort.generated.h>
#include <Plume/ParticleReadPort.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeEmitterBindingMode.h>
#include <Plume/PlumeGraphPortDefault.generated.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <Plume/PlumePortDefaultObjects.h>
#include <PlumeSchema/PlumePortDefaults.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.h>

// PU8f5 다듬기 막기 쿠킹 시험이다(Docs/Design/Plume/09-DataPorts/09.16-Pu8f5ParticleRead.ko.md
// 9.16.6·9.16.11절): ParticleRead가 이미터 B 속성을 읽으면 쿠킹이 첫 컴파일의 포트 객체에서 읽기를
// 모아 B를 다듬지 않게 한 번 다시 컴파일한다(너겟 저장 수 둘). 읽는 곳은 이미터 A 입자 갱신(Other
// — 의존과 읽기가 함께 바뀌어 B가 먼저 돈다)·B 입자 갱신(Self)·시스템 생성·갱신(Other)이다.
// 다듬기가 꺼졌거나 무시가 켜지면 읽기 때문에 다시 컴파일하지 않는다.
namespace rocks::plume_particle_read_cook_test {

using namespace plume_compiler_test;
using namespace plume_system_cook_test;

namespace {

constexpr int32 SlotA = 0;
constexpr int32 SlotB = 1;
constexpr uint64 OneCompile = 1;
constexpr uint64 TwoCompiles = 2;
constexpr usize ReadCookMaxOrder = 2;

// 너겟 캐시다(저장 수로 컴파일 수를 센다).
struct ReadCookNuggets {
    explicit ReadCookNuggets(Allocator& allocator) noexcept
        : project("plume_particle_read_nuggets"), settings(allocator),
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

struct ReadCookCase {
    SystemCookParticleRead where = SystemCookParticleRead::None;
    bool trim = true;
    bool ignore = false;
};

// 한 경우의 결과다. 장면 allocator보다 오래 살므로 힙 컨테이너를 두지 않는다.
struct ReadCookResult {
    bool cooked = false;
    uint64 stored = 0;
    // 쿠킹 결과 B layout에 Particles.ReadMe가 남았는가.
    bool kept = false;
    int32 order[ReadCookMaxOrder]{};
    usize orderCount = 0;
};

// owner의 node 기본값 원소(type 객체)를 만들고 configure(객체 handle)를 부른 뒤 표에 더한다.
template <class Owner, class Configure>
void AddPortDefault(PortCookScene& scene, ObjectHandle owner, Guid node, TypeId type,
                    Configure&& configure) noexcept {
    auto made = PlumeNewPortDefault(scene.Objects(), scene.Access(), owner, node, type);
    Need(static_cast<bool>(made), "port default was not made");
    const ObjectHandle port = made.Value().Handle();
    configure(port);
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

// owner의 node에 결합(mode, name)의 ParticleRead 기본값을 둔다.
template <class Owner>
void AddReadDefault(PortCookScene& scene, ObjectHandle owner, Guid node,
                    PlumeEmitterBindingMode mode, StringView name) noexcept {
    AddPortDefault<Owner>(scene, owner, node, TypeIdOf<ParticleReadPort>(),
                          [&](ObjectHandle port) noexcept {
                              ParticleReadPort& value = scene.At<ParticleReadPort>(port);
                              value.emitterBinding.mode = mode;
                              Need(value.emitterBinding.emitterName.TryAssign(name).IsOk(),
                                   "binding name was not copied");
                          });
}

ReadCookResult CookCase(const ReadCookCase& settings) noexcept {
    PortCookScene scene;
    Need(scene.ready, "port cook scene did not start");
    ReadCookResult result;
    SystemCookShape shape;
    shape.callScript = false;
    shape.secondEmitter = true;
    shape.particleRead = settings.where;
    scene.Build(shape);
    PlumeCookOptions& options = scene.At<PlumeSystem>(scene.system).cookOptions;
    options.trimAttributesOnCook = settings.trim;
    options.ignoreParticleReadsForTrim = settings.ignore;
    // B 입자 갱신의 시험 포트 Scale 원소(의존 없음)다.
    AddPortDefault<PlumeEmitterVersion>(scene, scene.secondEmitterVersion, scene.secondPortNode,
                                        TypeIdOf<PlumeFixturePort>(), [](ObjectHandle) noexcept {});
    switch (settings.where) {
    case SystemCookParticleRead::None:
        break;
    case SystemCookParticleRead::OtherInA:
        AddReadDefault<PlumeEmitterVersion>(scene, scene.emitterVersion, scene.emitterReadNode,
                                            PlumeEmitterBindingMode::Other, SystemEmitterB);
        break;
    case SystemCookParticleRead::SelfInB:
        AddReadDefault<PlumeEmitterVersion>(scene, scene.secondEmitterVersion, scene.secondReadNode,
                                            PlumeEmitterBindingMode::Self, StringView());
        break;
    case SystemCookParticleRead::SystemSpawn:
    case SystemCookParticleRead::SystemUpdate:
        AddReadDefault<PlumeSystem>(scene, scene.system, scene.systemReadNode,
                                    PlumeEmitterBindingMode::Other, SystemEmitterB);
        break;
    }

    ReadCookNuggets nuggets(scene.env.allocator);
    Need(nuggets.ready, "nugget cache did not open");
    SystemCookOut out(scene.env.allocator);
    SystemCookOpener opener;
    result.cooked = static_cast<bool>(scene.Cook(out, &opener, &nuggets.cache));
    result.stored = nuggets.cache.Stats().stored;
    if (!result.cooked) {
        return result;
    }

    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    const Array<uint8> compiled = scene.LoadedCompiled(loaded);
    PlumeCompiledSystemData data;
    Need(static_cast<bool>(ReadPlumeCompiledSystemData(compiled.View(), data)),
         "compiled data was not read");
    Need(data.emitters.Size() == ReadCookMaxOrder, "the system has two emitters");
    result.kept = static_cast<bool>(
        data.emitters[static_cast<usize>(SlotB)].particleLayout.FindVariable(SystemCookReadMeName));
    Need(data.emitterOrder.Size() <= ReadCookMaxOrder, "emitter order is too long");
    for (const int32 slot : data.emitterOrder) {
        result.order[result.orderCount++] = slot;
    }

    return result;
}

bool OrderIs(const ReadCookResult& result, int32 first, int32 second) noexcept {
    return result.orderCount == ReadCookMaxOrder && result.order[0] == first &&
           result.order[1] == second;
}

} // namespace

// 읽는 곳이 없으면 B의 ReadMe를 다듬고 한 번 컴파일한다. 읽는 곳마다 B를 다듬지 않고 두 번
// 컴파일한다. A가 Other로 읽으면 의존도 함께 바뀌어 B가 먼저다(다시 컴파일은 한 번).
TEST(PlumeCook_ParticleReadTrim) {
    const ReadCookResult none = CookCase(ReadCookCase{.where = SystemCookParticleRead::None});
    REQUIRE(none.cooked);
    CHECK(none.stored == OneCompile);
    CHECK(!none.kept);

    const ReadCookResult other = CookCase(ReadCookCase{.where = SystemCookParticleRead::OtherInA});
    REQUIRE(other.cooked);
    CHECK(other.stored == TwoCompiles);
    CHECK(other.kept);
    CHECK(OrderIs(other, SlotB, SlotA));

    for (const SystemCookParticleRead where :
         {SystemCookParticleRead::SelfInB, SystemCookParticleRead::SystemSpawn,
          SystemCookParticleRead::SystemUpdate}) {
        const ReadCookResult read = CookCase(ReadCookCase{.where = where});
        REQUIRE(read.cooked);
        CHECK(read.stored == TwoCompiles);
        CHECK(read.kept);
        // 자기 읽기와 시스템 스크립트 읽기는 실행 차례에 들지 않는다.
        CHECK(OrderIs(read, SlotA, SlotB));
    }
}

// 다듬기가 꺼지면 읽기로 다시 컴파일하지 않고(속성은 그대로 남는다), 무시가 켜지면 읽어도 다듬는다.
// A의 Other 읽기는 무시와 상관없이 의존으로 다시 컴파일한다.
TEST(PlumeCook_ParticleReadTrimOff) {
    const ReadCookResult untrimmed = CookCase(
        ReadCookCase{.where = SystemCookParticleRead::SelfInB, .trim = false, .ignore = false});
    REQUIRE(untrimmed.cooked);
    CHECK(untrimmed.stored == OneCompile);
    CHECK(untrimmed.kept);

    const ReadCookResult ignored = CookCase(
        ReadCookCase{.where = SystemCookParticleRead::SelfInB, .trim = true, .ignore = true});
    REQUIRE(ignored.cooked);
    CHECK(ignored.stored == OneCompile);
    CHECK(!ignored.kept);

    const ReadCookResult dependency = CookCase(
        ReadCookCase{.where = SystemCookParticleRead::OtherInA, .trim = true, .ignore = true});
    REQUIRE(dependency.cooked);
    CHECK(dependency.stored == TwoCompiles);
    CHECK(!dependency.kept);
    CHECK(OrderIs(dependency, SlotB, SlotA));
}

} // namespace rocks::plume_particle_read_cook_test

#endif
