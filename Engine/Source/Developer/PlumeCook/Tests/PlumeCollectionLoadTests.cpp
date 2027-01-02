#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeCollectionCookSupport.h"
#include "PlumeSystemCookLoadRig.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeCollectionSubsystem.h>
#include <EnginePlume/PlumeCollectionValues.generated.h>
#include <EnginePlume/PlumeCollectionValues.h>
#include <Plume/PlumeCollectionStore.h>
#include <Plume/PlumeParameterCollectionInstance.generated.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

// PU11a2 World 컬렉션 값 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.12절 EnginePlume): 쿠킹한 Gust 컬렉션(기본 2, 기본
// 인스턴스 3)·Calm 인스턴스(5)·그 컬렉션을 읽는 시스템(입자 갱신이 NPC.Gust.Speed를
// Particles.Collected에 쓴다)을 로드해 World 값·시스템 override·컴포넌트 override의 해석 순서, 반영
// 시점, subsystem 없는 World를 본다.
namespace rocks::plume_collection_load_test {

using namespace rocks::plume_system_cook_load_test;
using namespace rocks::plume_collection_cook_test;

namespace {

// 패키지 id 아래 값이다(로드 틀의 다른 패키지보다 크다 — 매니페스트는 id 오름차순).
constexpr uint64 GustLow = 0x7b01;
constexpr uint64 CalmLow = 0x7b02;
constexpr uint64 PlainSystemLow = 0x7b10;
constexpr uint64 OverriddenSystemLow = 0x7b11;
constexpr StringView GustSpeed = "NPC.Gust.Speed";
constexpr float GustDefault = 2.0f;
constexpr float GustInstanceValue = 3.0f;
constexpr float CalmValue = 5.0f;
constexpr int32 GustSpawnCount = 2;

// speed override 하나를 instance에 더한다.
void AddSpeed(SystemCookScene& scene, ObjectHandle instance, float value) noexcept {
    PlumeParameterCollectionInstance& target = scene.At<PlumeParameterCollectionInstance>(instance);
    auto added = target.overrides.TryEmplaceBack(scene.env.allocator);
    Need(static_cast<bool>(added), "override was not added");
    added.Value()->name = scene.env.Intern(GustSpeed);
    added.Value()->type = scene.env.Intern("float");
    added.Value()->value = FloatBytes({value});
}

void PointAt(SystemCookScene& scene, ObjectHandle instance, ObjectHandle collection) noexcept {
    Need(scene.Objects()
             .SetReference(scene.Access(), instance,
                           scene.At<PlumeParameterCollectionInstance>(instance).collection,
                           collection)
             .IsOk(),
         "instance collection was not set");
}

struct GustObjects {
    ObjectHandle collection;
    ObjectHandle calm;
    RootRef<Package> gustPackage;
    RootRef<Package> calmPackage;
};

// scene에 Gust 컬렉션(기본 인스턴스 포함)과 Calm 인스턴스 패키지를 만든다.
GustObjects MakeGust(SystemCookScene& scene) noexcept {
    GustObjects out;
    out.collection =
        CollCookCollection(scene, GustLow, "Gust", {{GustSpeed, "float"}}, out.gustPackage);
    scene.At<PlumeParameterCollection>(out.collection).parameters[0].value =
        FloatBytes({GustDefault});
    const ObjectHandle defaults =
        scene.NewInner<PlumeParameterCollectionInstance>(out.collection, "Default");
    Need(scene.Objects()
             .SetReference(scene.Access(), out.collection,
                           scene.At<PlumeParameterCollection>(out.collection).defaultInstance,
                           defaults)
             .IsOk(),
         "default instance was not set");
    PointAt(scene, defaults, out.collection);
    AddSpeed(scene, defaults, GustInstanceValue);
    out.calm = scene.NewRepresentative(
        SystemCookId(CalmLow), TypeIdOf<PlumeParameterCollectionInstance>(), out.calmPackage);
    PointAt(scene, out.calm, out.collection);
    AddSpeed(scene, out.calm, CalmValue);
    return out;
}

Array<uint8> CopyBytes(Allocator& allocator, Span<const uint8> bytes) noexcept {
    Array<uint8> copy(allocator);
    Need(copy.TryAppend(bytes).IsOk(), "bytes were not copied");
    return copy;
}

// Gust를 읽는 시스템(id low)을 쿠킹한다. systemOverride면 Calm을 시스템 override로 둔다.
// gust·calm이 null이 아니면 같은 장면의 컬렉션·인스턴스 패키지 쿠킹 byte도 쓴다.
Array<uint8> CookGustSystem(Allocator& allocator, uint64 low, bool systemOverride,
                            Array<uint8>* gust, Array<uint8>* calm) noexcept {
    SystemCookScene scene;
    Need(scene.ready, "cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = low;
    shape.callScript = false;
    shape.collectionRead = GustSpeed;
    shape.spawnCount = GustSpawnCount;
    scene.Build(shape);
    GustObjects objects = MakeGust(scene);
    if (systemOverride) {
        scene.AddRef(scene.system, &PlumeSystem::parameterCollectionOverrides, objects.calm);
    }

    CollCookIndex made(scene);
    Need(made.AddCollection("Gust.rasset", objects.collection, GustLow,
                            objects.gustPackage.Handle()) &&
             made.Rebuild(),
         "collection index was not built");
    SystemCookOpener opener;
    opener.Add(SystemCookId(GustLow), objects.gustPackage.Handle());
    opener.Add(SystemCookId(CalmLow), objects.calmPackage.Handle());
    CollCookReadTags(scene, scene.entry, {"gust"});
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    CookContext context = scene.Context(out, &opener, ObjectHandle{}, AssetId{});
    context.index = &made.index;
    Need(static_cast<bool>(scene.processor.Cook(context)), "gust system cook failed");
    if (gust != nullptr) {
        *gust = CopyBytes(allocator, asset_test::Write(scene.env.allocator, scene.Objects(),
                                                       objects.gustPackage.Handle(), cooked)
                                         .View());
    }

    if (calm != nullptr) {
        *calm = CopyBytes(allocator, asset_test::Write(scene.env.allocator, scene.Objects(),
                                                       objects.calmPackage.Handle(), cooked)
                                         .View());
    }

    return CopyBytes(allocator, out.sink.Bytes());
}

// 컬렉션 패키지 둘과 시스템 둘을 로드 틀에 넣고 시작한다. collections면 World에
// PlumeCollectionSubsystem을 넣는다.
bool StartGust(CookLoadRig& rig, bool collections = true) noexcept {
    Array<uint8> gust(rig.allocator);
    Array<uint8> calm(rig.allocator);
    Array<uint8> plain = CookGustSystem(rig.allocator, PlainSystemLow, false, &gust, &calm);
    Array<uint8> overridden =
        CookGustSystem(rig.allocator, OverriddenSystemLow, true, nullptr, nullptr);
    const uint64 lows[] = {GustLow, CalmLow, PlainSystemLow, OverriddenSystemLow};
    Array<uint8>* bytes[] = {&gust, &calm, &plain, &overridden};
    for (usize index = 0; index < 4; ++index) {
        if (!rig.extraLows.TryPushBack(lows[index]) ||
            !rig.extraFiles.TryPushBack(Move(*bytes[index]))) {
            return false;
        }
    }

    if (collections) {
        rig.extraSubsystem = PlumeCollectionSubsystem::Type();
    }

    return rig.StartAssets() && rig.StartWorld() && rig.Settle();
}

// 효과를 붙이고 로드가 끝날 때까지 돌린 뒤 frames 프레임 tick한다.
ObjectHandle SpawnGust(CookLoadRig& rig, uint64 low, int32 frames = 3) noexcept {
    const ObjectHandle component = rig.Spawn(SystemCookId(low));
    Need(rig.Settle(), "system did not load");
    for (int32 frame = 0; frame < frames; ++frame) {
        Need(rig.Tick(), "world did not tick");
    }

    return component;
}

PlumeCollectionSubsystem& Collections(CookLoadRig& rig) noexcept {
    PlumeCollectionSubsystem* collections = rig.world->GetSubsystem<PlumeCollectionSubsystem>();
    Need(collections != nullptr, "collection subsystem is missing");
    return *collections;
}

// values의 저장소에 Speed를 쓴다.
bool SetSpeed(CookLoadRig& rig, ObjectHandle values, float value) noexcept {
    SharedPtr<PlumeCollectionStore> store = Collections(rig).StoreOf(values);
    return store && store->SetFloat("Speed", value).IsOk();
}

float PublishedSpeed(CookLoadRig& rig, ObjectHandle values) noexcept {
    SharedPtr<PlumeCollectionStore> store = Collections(rig).StoreOf(values);
    Need(static_cast<bool>(store), "values have no store");
    const PlumeCollectionLayout& layout = store->Layout();
    const int32 found = layout.Find("Speed");
    Need(found >= 0, "speed is not in the layout");
    // 반영 값은 store의 Get이 아니라(written을 읽는다) published byte다.
    const Span<const uint8> published = store->Published();
    const usize offset = layout.Entries()[static_cast<usize>(found)].offset;
    float value = 0.0f;
    uint8* const out = reinterpret_cast<uint8*>(&value);
    for (usize index = 0; index < sizeof(value); ++index) {
        out[index] = published[offset + index];
    }

    return value;
}

// 입자가 있고 모두 value를 읽었는가(새 입자는 생성 tick의 갱신도 거친다).
bool AllCollected(CookLoadRig& rig, ObjectHandle component, float value) noexcept {
    int32 particles = 0;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        if (const PlumeSystemInstance* instance = effect.Instance()) {
            particles = instance->Emitter(0).NumParticles();
        }
    });
    return particles > 0 && FloatRows(rig, component, "Collected", value) == particles;
}

} // namespace

// World 값: 기본 인스턴스 override(3)를 입힌 값을 읽고(컬렉션 기본 2가 아니다), Set은 다음 프레임
// 반영 뒤에 보인다. 자산은 바뀌지 않는다(새로 만든 값은 다시 3). World 값은 하나다.
TEST(PlumeCollectionLoad_WorldValues) {
    CookLoadRig rig;
    REQUIRE(StartGust(rig));
    const ObjectHandle component = SpawnGust(rig, PlainSystemLow);
    REQUIRE(rig.IsActive(component));
    CHECK(AllCollected(rig, component, GustInstanceValue));

    auto world = Collections(rig).WorldValues(SystemCookId(GustLow));
    REQUIRE(world);
    auto again = Collections(rig).WorldValues(SystemCookId(GustLow));
    REQUIRE(again);
    CHECK(again.Value().Handle() == world.Value().Handle());
    REQUIRE(SetSpeed(rig, world.Value().Handle(), 4.0f));
    // 반영 전이다: 시뮬레이션이 읽는 값은 옛 값이다.
    CHECK(PublishedSpeed(rig, world.Value().Handle()) == GustInstanceValue);
    REQUIRE(rig.Tick());
    CHECK(PublishedSpeed(rig, world.Value().Handle()) == 4.0f);
    CHECK(AllCollected(rig, component, 4.0f));

    auto fresh = Collections(rig).CreateValues(SystemCookId(GustLow));
    REQUIRE(fresh);
    CHECK(PublishedSpeed(rig, fresh.Value().Handle()) == GustInstanceValue);
    auto seeded = Collections(rig).CreateValues(SystemCookId(GustLow), SystemCookId(CalmLow));
    REQUIRE(seeded);
    CHECK(PublishedSpeed(rig, seeded.Value().Handle()) == CalmValue);
}

// 해석 순서: 시스템 override(Calm 5)가 World 값을 이기고, 컴포넌트 override가 둘 다 이긴다. 빼면 한
// 단계 아래로 돌아간다. 같은 묶음의 두 효과 중 하나에만 컴포넌트 override를 두면 값이 효과마다
// 다르고 둘 다 solo가 아니다.
TEST(PlumeCollectionLoad_ResolveOrder) {
    CookLoadRig rig;
    REQUIRE(StartGust(rig));
    const ObjectHandle overridden = SpawnGust(rig, OverriddenSystemLow);
    const ObjectHandle other = SpawnGust(rig, OverriddenSystemLow);
    REQUIRE(rig.IsActive(overridden));
    REQUIRE(rig.IsActive(other));
    CHECK(AllCollected(rig, overridden, CalmValue));
    CHECK(AllCollected(rig, other, CalmValue));

    auto own = Collections(rig).CreateValues(SystemCookId(GustLow));
    REQUIRE(own);
    REQUIRE(SetSpeed(rig, own.Value().Handle(), 7.0f));
    const WeakObjectRef<PlumeCollectionValues> ownRef(own.Value().Handle());
    bool set = false;
    rig.On(overridden, [&](EffectComponent& effect) noexcept {
        set = effect.SetCollectionOverride(ownRef).IsOk();
        CHECK(effect.CollectionOverride(SystemCookId(GustLow)).Handle() == ownRef.Handle());
    });
    REQUIRE(set);
    REQUIRE(rig.Tick());
    CHECK(AllCollected(rig, overridden, 7.0f));
    CHECK(AllCollected(rig, other, CalmValue));
    rig.On(overridden, [&](EffectComponent& effect) noexcept {
        CHECK(effect.Instance() != nullptr && !effect.Instance()->IsForcedSolo());
    });
    rig.On(other, [&](EffectComponent& effect) noexcept {
        CHECK(effect.Instance() != nullptr && !effect.Instance()->IsForcedSolo());
    });

    // 같은 값을 다시 두면 아무것도 하지 않고, 없는 값 빼기는 NotFound다.
    rig.On(overridden, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetCollectionOverride(ownRef).IsOk());
        CHECK(effect.RemoveCollectionOverride(WeakObjectRef<PlumeCollectionValues>()).Error() ==
              ErrorCode::NotFound);
        set = effect.RemoveCollectionOverride(ownRef).IsOk();
        CHECK(effect.CollectionOverride(SystemCookId(GustLow)).Handle().IsNull());
    });
    REQUIRE(set);
    REQUIRE(rig.Tick());
    CHECK(AllCollected(rig, overridden, CalmValue));

    // 시스템 override가 없는 시스템은 World 값(3)을 읽는다.
    const ObjectHandle plain = SpawnGust(rig, PlainSystemLow);
    CHECK(AllCollected(rig, plain, GustInstanceValue));
}

// 컴포넌트 override 값을 빼고 GC를 돌려도(만든 쪽이 놓음) 그 뒤 tick과 다시 묶기가 안전하다 —
// 저장소는 인스턴스가 쥔다.
TEST(PlumeCollectionLoad_ValuesLifetime) {
    CookLoadRig rig;
    REQUIRE(StartGust(rig));
    const ObjectHandle component = SpawnGust(rig, PlainSystemLow);
    REQUIRE(rig.IsActive(component));
    {
        auto own = Collections(rig).CreateValues(SystemCookId(GustLow));
        REQUIRE(own);
        REQUIRE(SetSpeed(rig, own.Value().Handle(), 8.0f));
        const WeakObjectRef<PlumeCollectionValues> ownRef(own.Value().Handle());
        bool set = false;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            set = effect.SetCollectionOverride(ownRef).IsOk();
        });
        REQUIRE(set);
        REQUIRE(rig.Tick());
        CHECK(AllCollected(rig, component, 8.0f));
        rig.On(component,
               [&](EffectComponent& effect) noexcept { effect.ClearCollectionOverrides(); });
    }

    REQUIRE(rig.world->Objects().Collect(rig.world->Access()));
    REQUIRE(rig.Tick());
    CHECK(AllCollected(rig, component, GustInstanceValue));
}

// 컬렉션 subsystem이 없는 World: 컬렉션을 읽는 효과는 Error 로그 뒤 활성하지 않는다.
TEST(PlumeCollectionLoad_NoSubsystem) {
    PlumeCompilerTestLogs logs;
    CookLoadRig rig;
    REQUIRE(StartGust(rig, false));
    const ObjectHandle component = SpawnGust(rig, PlainSystemLow, 1);
    CHECK(!rig.IsActive(component));
    CHECK(logs.CountContaining(LogLevel::Error, "no PlumeCollections subsystem") == 1);
}

} // namespace rocks::plume_collection_load_test

#endif
