#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/PlumeCookCollectionReads.h"
#include "../Private/PlumeCookCollectionResolver.h"
#include "PlumeCollectionCookSupport.h"
#include "PlumeSystemCookLoadRig.h"

#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeCollectionSubsystem.h>
#include <EnginePlume/PlumeCollectionValues.generated.h>
#include <EnginePlume/PlumeCollectionValues.h>
#include <Material/MaterialModule.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/ParameterCollectionFlatten.h>
#include <Plume/PlumeCollectionStore.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeParameterCollectionInstance.generated.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <Plume/PlumeRefreshFromMaterialCollection.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeCollectionReads.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>

// PU11a3 머티리얼 컬렉션 연결 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.13-Pu11a3MaterialCollectionLink.ko.md 12.13.9절): 쿠킹 검사(맞는 연결·타입 다름·없는 이름·
// scalar와 vector 둘 다·순환), 새로 고침 도구, World 값이 머티리얼 컬렉션을 따라가기(처음 값·Set·
// ResetValues·Set 막기·만든 값과 사본·머티리얼 subsystem 없는 World).
//
// 장면: 머티리얼 컬렉션 Weather(scalar speed 7, vector Tint)의 base Climate(scalar Gusty 1.5 —
// Weather가 2.5로 덮는다). Plume 컬렉션 Gust(Speed·Tint·Gusty·Free, 기본 인스턴스 Speed 3, Calm
// 인스턴스 Speed 5)가 Weather를 따른다. 시스템은 NPC.Gust.Speed를 Particles.Collected에 쓴다.
namespace rocks::plume_collection_material_link_test {

using namespace rocks::plume_system_cook_load_test;
using namespace rocks::plume_collection_cook_test;

namespace {

constexpr uint64 WeatherLow = 0x7c01;
constexpr uint64 ClimateLow = 0x7c02;
constexpr uint64 GustLow = 0x7c03;
constexpr uint64 CalmLow = 0x7c04;
constexpr uint64 SystemLow = 0x7c10;
constexpr float WeatherSpeed = 7.0f;
constexpr float ClimateGusty = 1.5f;
constexpr float WeatherGusty = 2.5f;
constexpr float GustDefault = 2.0f;
constexpr float GustInstanceValue = 3.0f;
constexpr float CalmValue = 5.0f;
constexpr float FreeDefault = 4.0f;
constexpr int32 SpawnCount = 2;
constexpr LinearColor WeatherTint{0.1f, 0.2f, 0.3f, 1.0f};

constexpr Guid ScalarId(uint64 collection, usize index) noexcept {
    return Guid{collection, 1 + index};
}

constexpr Guid VectorId(uint64 collection, usize index) noexcept {
    return Guid{collection, 0x100 + index};
}

// 머티리얼 컬렉션 패키지(id low)를 만든다.
ObjectHandle MakeMaterial(SystemCookScene& scene, uint64 low, RootRef<Package>& root) noexcept {
    return scene.NewRepresentative(SystemCookId(low), TypeIdOf<ParameterCollection>(), root);
}

void AddScalar(SystemCookScene& scene, ObjectHandle material, uint64 low, StringView name,
               float value) noexcept {
    ParameterCollection& target = scene.At<ParameterCollection>(material);
    material::ScalarCollectionParameter parameter;
    parameter.id = ScalarId(low, target.scalars.Size());
    parameter.name = scene.env.Intern(name);
    parameter.defaultValue = value;
    Need(target.scalars.TryPushBack(parameter).IsOk(), "scalar was not added");
}

void AddVector(SystemCookScene& scene, ObjectHandle material, uint64 low, StringView name,
               const LinearColor& value) noexcept {
    ParameterCollection& target = scene.At<ParameterCollection>(material);
    material::VectorCollectionParameter parameter;
    parameter.id = VectorId(low, target.vectors.Size());
    parameter.name = scene.env.Intern(name);
    parameter.defaultValue = value;
    Need(target.vectors.TryPushBack(parameter).IsOk(), "vector was not added");
}

void SetBase(SystemCookScene& scene, ObjectHandle material, ObjectHandle base) noexcept {
    Need(scene.Objects()
             .SetReference(scene.Access(), material, scene.At<ParameterCollection>(material).base,
                           base)
             .IsOk(),
         "material base was not set");
}

void Follow(SystemCookScene& scene, ObjectHandle collection, ObjectHandle material) noexcept {
    Need(scene.Objects()
             .SetReference(scene.Access(), collection,
                           scene.At<PlumeParameterCollection>(collection).sourceMaterialCollection,
                           material)
             .IsOk(),
         "source material collection was not set");
}

void SetFloatDefault(SystemCookScene& scene, ObjectHandle collection, usize index,
                     float value) noexcept {
    scene.At<PlumeParameterCollection>(collection).parameters[index].value = FloatBytes({value});
}

void AddSpeed(SystemCookScene& scene, ObjectHandle instance, float value) noexcept {
    PlumeParameterCollectionInstance& target = scene.At<PlumeParameterCollectionInstance>(instance);
    auto added = target.overrides.TryEmplaceBack(scene.env.allocator);
    Need(static_cast<bool>(added), "override was not added");
    added.Value()->name = scene.env.Intern("NPC.Gust.Speed");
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

struct LinkedObjects {
    ObjectHandle weather;
    ObjectHandle climate;
    ObjectHandle gust;
    ObjectHandle calm;
    RootRef<Package> weatherPackage;
    RootRef<Package> climatePackage;
    RootRef<Package> gustPackage;
    RootRef<Package> calmPackage;
};

// 위 장면을 scene에 만든다.
LinkedObjects MakeLinked(SystemCookScene& scene) noexcept {
    Need(RegisterMaterialTypes(scene.env.modules).IsOk(), "material types were not registered");
    LinkedObjects out;
    out.climate = MakeMaterial(scene, ClimateLow, out.climatePackage);
    AddScalar(scene, out.climate, ClimateLow, "Gusty", ClimateGusty);
    out.weather = MakeMaterial(scene, WeatherLow, out.weatherPackage);
    AddScalar(scene, out.weather, WeatherLow, "speed", WeatherSpeed);
    AddVector(scene, out.weather, WeatherLow, "Tint", WeatherTint);
    SetBase(scene, out.weather, out.climate);
    material::ScalarCollectionBaseOverride gusty;
    gusty.parameterId = ScalarId(ClimateLow, 0);
    gusty.value = WeatherGusty;
    Need(scene.At<ParameterCollection>(out.weather).scalarBaseOverrides.TryPushBack(gusty).IsOk(),
         "base override was not added");

    out.gust = CollCookCollection(scene, GustLow, "Gust",
                                  {{"NPC.Gust.Speed", "float"},
                                   {"NPC.Gust.Tint", "color"},
                                   {"NPC.Gust.Gusty", "float"},
                                   {"NPC.Gust.Free", "float"}},
                                  out.gustPackage);
    SetFloatDefault(scene, out.gust, 0, GustDefault);
    scene.At<PlumeParameterCollection>(out.gust).parameters[1].value =
        FloatBytes({0.0f, 0.0f, 0.0f, 0.0f});
    SetFloatDefault(scene, out.gust, 2, 0.0f);
    SetFloatDefault(scene, out.gust, 3, FreeDefault);
    Follow(scene, out.gust, out.weather);
    const ObjectHandle defaults =
        scene.NewInner<PlumeParameterCollectionInstance>(out.gust, "Default");
    Need(scene.Objects()
             .SetReference(scene.Access(), out.gust,
                           scene.At<PlumeParameterCollection>(out.gust).defaultInstance, defaults)
             .IsOk(),
         "default instance was not set");
    PointAt(scene, defaults, out.gust);
    AddSpeed(scene, defaults, GustInstanceValue);
    out.calm = scene.NewRepresentative(
        SystemCookId(CalmLow), TypeIdOf<PlumeParameterCollectionInstance>(), out.calmPackage);
    PointAt(scene, out.calm, out.gust);
    AddSpeed(scene, out.calm, CalmValue);
    return out;
}

void OpenAll(SystemCookOpener& opener, const LinkedObjects& objects) noexcept {
    opener.Add(SystemCookId(GustLow), objects.gustPackage.Handle());
    opener.Add(SystemCookId(CalmLow), objects.calmPackage.Handle());
    opener.Add(SystemCookId(WeatherLow), objects.weatherPackage.Handle());
    opener.Add(SystemCookId(ClimateLow), objects.climatePackage.Handle());
}

// 쿠킹 찾기로 "gust"를 연다(resolver는 장면 색인에 Gust를 둔다).
struct LinkedResolve {
    explicit LinkedResolve(SystemCookScene& scene, const LinkedObjects& objects) noexcept
        : made(scene), resolver(scene.env.allocator, scene.Objects(), scene.Access(), opener,
                                scene.systemId, &made.index, &scene.entry, {}) {
        Need(made.AddCollection("Gust.rasset", objects.gust, GustLow,
                                objects.gustPackage.Handle()) &&
                 made.Rebuild(),
             "collection index was not built");
        OpenAll(opener, objects);
        scene.entry.id = scene.systemId;
        PlumeCookCollectionReads reads(scene.env.allocator);
        Need(AddPlumeCollectionSpace("gust", scene.env.allocator, reads.spaces).IsOk(),
             "space was not added");
        Need(resolver.Open(reads).IsOk(), "resolver did not open");
    }

    ErrorCode Resolve() const noexcept {
        auto found = resolver.ResolveCollection("gust");
        return found ? ErrorCode::None : found.Error();
    }

    CollCookIndex made;
    SystemCookOpener opener;
    PlumeCookCollectionResolver resolver;
};

} // namespace

// 맞는 연결: 대소문자만 다른 scalar(speed ↔ Speed), vector(Tint ↔ color), base 것(Gusty)은 메시지가
// 없다. 머티리얼과 base를 쿠킹 의존으로 연다. 연결 안 된 Plume 이름(Free)은 그대로다.
TEST(PlumeCollectionMaterialLink_CookMatches) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    LinkedObjects objects = MakeLinked(scene);
    LinkedResolve resolve(scene, objects);
    CHECK(resolve.Resolve() == ErrorCode::None);
    CHECK(resolve.opener.opened >= 3);
    CHECK(logs.CountContaining(LogLevel::Error, "material") == 0);
    CHECK(logs.CountContaining(LogLevel::Warning, "material") == 0);
}

// 타입 다름(Plume Speed가 color, 머티리얼 speed는 scalar)은 Error와 찾기 실패(시스템 쿠킹 실패)다.
TEST(PlumeCollectionMaterialLink_CookTypeMismatch) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    LinkedObjects objects = MakeLinked(scene);
    PlumeStoredParameter& speed = scene.At<PlumeParameterCollection>(objects.gust).parameters[0];
    speed.type = scene.env.Intern("color");
    speed.value = FloatBytes({0.0f, 0.0f, 0.0f, 0.0f});
    LinkedResolve resolve(scene, objects);
    CHECK(resolve.Resolve() == ErrorCode::CorruptData);
    CHECK(logs.CountContaining(LogLevel::Error, "gives it as {Kind}") == 1);
}

// Plume에 없는 머티리얼 이름은 Warning 하나이고 찾기는 된다.
TEST(PlumeCollectionMaterialLink_CookMissingName) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    LinkedObjects objects = MakeLinked(scene);
    AddScalar(scene, objects.weather, WeatherLow, "Extra", 1.0f);
    LinkedResolve resolve(scene, objects);
    CHECK(resolve.Resolve() == ErrorCode::None);
    CHECK(logs.CountContaining(LogLevel::Warning, "does not carry material parameter") == 1);
}

// 같은 이름이 scalar와 vector 둘 다면 Warning 하나이고, 항목 타입에 맞는 쪽이 연결된다.
TEST(PlumeCollectionMaterialLink_CookBothKinds) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    LinkedObjects objects = MakeLinked(scene);
    AddVector(scene, objects.weather, WeatherLow, "Speed", WeatherTint);
    LinkedResolve resolve(scene, objects);
    CHECK(resolve.Resolve() == ErrorCode::None);
    CHECK(logs.CountContaining(LogLevel::Warning, "is both a scalar and a vector") == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "material") == 0);
}

// 머티리얼 base 순환은 Error와 찾기 실패다.
TEST(PlumeCollectionMaterialLink_CookCycle) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    LinkedObjects objects = MakeLinked(scene);
    SetBase(scene, objects.climate, objects.weather);
    LinkedResolve resolve(scene, objects);
    CHECK(resolve.Resolve() == ErrorCode::CorruptData);
    CHECK(logs.CountContaining(LogLevel::Error, "could not be flattened") == 1);
}

// 새로 고침: 없는 이름을 더하고(scalar는 float, vector는 color), 있는 이름은 펼친 기본값(base
// override 입힘)으로 맞춘다. 타입 다름은 건너뛰고 issue다. 연결 안 된 Plume 이름은 그대로다.
TEST(PlumeCollectionMaterialLink_Refresh) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    LinkedObjects objects = MakeLinked(scene);
    AddScalar(scene, objects.weather, WeatherLow, "Rain", 0.75f);
    AddVector(scene, objects.weather, WeatherLow, "Rain", WeatherTint);
    AddScalar(scene, objects.weather, WeatherLow, "Free", 9.0f);
    PlumeParameterCollection& gust = scene.At<PlumeParameterCollection>(objects.gust);
    gust.parameters[3].type = scene.env.Intern("int");
    gust.parameters[3].value = IntBytes({4});
    FlattenedParameterCollection flat(scene.env.allocator);
    REQUIRE(FlattenParameterCollection(scene.Objects(), scene.Access(), objects.weather, flat));
    Array<PlumeMaterialLinkIssue> issues(scene.env.allocator);
    REQUIRE(PlumeRefreshFromMaterialCollection(gust, flat, scene.env.names, issues));
    REQUIRE(issues.Size() == 2);
    usize mismatches = 0;
    usize both = 0;
    for (const PlumeMaterialLinkIssue& issue : issues) {
        if (issue.kind == PlumeMaterialLinkIssueKind::TypeMismatch) {
            ++mismatches;
            CHECK(issue.material == scene.env.Intern("Free"));
        } else if (issue.kind == PlumeMaterialLinkIssueKind::BothKinds) {
            ++both;
            CHECK(issue.material == scene.env.Intern("Rain"));
        }
    }

    CHECK(mismatches == 1);
    CHECK(both == 1);
    REQUIRE(gust.parameters.Size() == 5);
    CHECK(gust.parameters[0].value == FloatBytes({WeatherSpeed}));
    CHECK(gust.parameters[1].value ==
          FloatBytes({WeatherTint.r, WeatherTint.g, WeatherTint.b, WeatherTint.a}));
    CHECK(gust.parameters[2].value == FloatBytes({WeatherGusty}));
    CHECK(gust.parameters[3].value == IntBytes({4}));
    CHECK(gust.parameters[4].name == scene.env.Intern("NPC.Gust.Rain"));
    CHECK(gust.parameters[4].type == scene.env.Intern("float"));
    CHECK(gust.parameters[4].value == FloatBytes({0.75f}));
}

namespace {

Array<uint8> CopyBytes(Allocator& allocator, Span<const uint8> bytes) noexcept {
    Array<uint8> copy(allocator);
    Need(copy.TryAppend(bytes).IsOk(), "bytes were not copied");
    return copy;
}

// 시스템(id SystemLow)과 그 장면의 패키지 넷을 쿠킹 byte로 쓴다. 차례: Weather·Climate·Gust·Calm·
// 시스템(id 오름차순).
void CookLinked(Allocator& allocator, Array<uint64>& lows, Array<Array<uint8>>& files) noexcept {
    SystemCookScene scene;
    Need(scene.ready, "cook scene did not start");
    SystemCookShape shape;
    shape.systemLow = SystemLow;
    shape.callScript = false;
    shape.collectionRead = "NPC.Gust.Speed";
    shape.spawnCount = SpawnCount;
    scene.Build(shape);
    LinkedObjects objects = MakeLinked(scene);
    CollCookIndex made(scene);
    Need(made.AddCollection("Gust.rasset", objects.gust, GustLow, objects.gustPackage.Handle()) &&
             made.Rebuild(),
         "collection index was not built");
    SystemCookOpener opener;
    OpenAll(opener, objects);
    CollCookReadTags(scene, scene.entry, {"gust"});
    const PackageWriteOptions cooked = CookedOptions();
    scene.profileSettings = cooked.profileSettings;
    scene.cookerVersion = cooked.cookerVersion;
    SystemCookOut out(scene.env.allocator);
    CookContext context = scene.Context(out, &opener, ObjectHandle{}, AssetId{});
    context.index = &made.index;
    Need(static_cast<bool>(scene.processor.Cook(context)), "linked system cook failed");
    const uint64 packageLows[] = {WeatherLow, ClimateLow, GustLow, CalmLow};
    const ObjectHandle packages[] = {objects.weatherPackage.Handle(),
                                     objects.climatePackage.Handle(), objects.gustPackage.Handle(),
                                     objects.calmPackage.Handle()};
    for (usize index = 0; index < 4; ++index) {
        Need(lows.TryPushBack(packageLows[index]).IsOk() &&
                 files
                     .TryPushBack(CopyBytes(allocator,
                                            asset_test::Write(scene.env.allocator, scene.Objects(),
                                                              packages[index], cooked)
                                                .View()))
                     .IsOk(),
             "package was not written");
    }

    Need(lows.TryPushBack(SystemLow).IsOk() &&
             files.TryPushBack(CopyBytes(allocator, out.sink.Bytes())).IsOk(),
         "system was not kept");
}

// 로드 틀을 시작한다. materials면 World에 머티리얼 컬렉션 값을 넣는다.
bool StartLinked(CookLoadRig& rig, bool materials = true) noexcept {
    Array<uint64> lows(rig.allocator);
    Array<Array<uint8>> files(rig.allocator);
    CookLinked(rig.allocator, lows, files);
    for (usize index = 0; index < lows.Size(); ++index) {
        if (!rig.extraLows.TryPushBack(lows[index]) ||
            !rig.extraFiles.TryPushBack(Move(files[index]))) {
            return false;
        }
    }

    rig.extraSubsystem = PlumeCollectionSubsystem::Type();
    rig.materialCollections = materials;
    return rig.StartAssets() && rig.StartWorld() && rig.Settle() &&
           rig.Hold(SystemCookId(GustLow)) && rig.Hold(SystemCookId(CalmLow)) &&
           rig.Hold(SystemCookId(WeatherLow));
}

PlumeCollectionSubsystem& Collections(CookLoadRig& rig) noexcept {
    PlumeCollectionSubsystem* collections = rig.world->GetSubsystem<PlumeCollectionSubsystem>();
    Need(collections != nullptr, "collection subsystem is missing");
    return *collections;
}

ParameterCollectionSubsystem& Materials(CookLoadRig& rig) noexcept {
    ParameterCollectionSubsystem* materials =
        rig.world->GetSubsystem<ParameterCollectionSubsystem>();
    Need(materials != nullptr, "material collection subsystem is missing");
    return *materials;
}

Name NameOf(CookLoadRig& rig, StringView text) noexcept {
    auto name = rig.names.TryIntern(text);
    Need(static_cast<bool>(name), "name was not interned");
    return name.Value();
}

SharedPtr<PlumeCollectionStore> StoreOf(CookLoadRig& rig, ObjectHandle values) noexcept {
    SharedPtr<PlumeCollectionStore> store = Collections(rig).StoreOf(values);
    Need(static_cast<bool>(store), "values have no store");
    return store;
}

// 반영한(published) float 값이다.
float Published(CookLoadRig& rig, ObjectHandle values, StringView name) noexcept {
    SharedPtr<PlumeCollectionStore> store = StoreOf(rig, values);
    const PlumeCollectionLayout& layout = store->Layout();
    const int32 found = layout.Find(name);
    Need(found >= 0, "name is not in the layout");
    const Span<const uint8> published = store->Published();
    const usize offset = layout.Entries()[static_cast<usize>(found)].offset;
    float value = 0.0f;
    uint8* const out = reinterpret_cast<uint8*>(&value);
    for (usize index = 0; index < sizeof(value); ++index) {
        out[index] = published[offset + index];
    }

    return value;
}

float Written(CookLoadRig& rig, ObjectHandle values, StringView name) noexcept {
    auto value = StoreOf(rig, values)->GetFloat(name);
    Need(static_cast<bool>(value), "value was not read");
    return value.Value();
}

ObjectHandle SpawnLinked(CookLoadRig& rig) noexcept {
    const ObjectHandle component = rig.Spawn(SystemCookId(SystemLow));
    Need(rig.Settle(), "system did not load");
    for (int32 frame = 0; frame < 3; ++frame) {
        Need(rig.Tick(), "world did not tick");
    }

    return component;
}

// 갱신을 거친 입자가 모두 value를 읽었는가(그 tick에 생긴 입자는 0 — PlumeCollectionLoadTests와
// 같다).
bool AllCollected(CookLoadRig& rig, ObjectHandle component, float value) noexcept {
    int32 particles = 0;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        if (const PlumeSystemInstance* instance = effect.Instance()) {
            particles = instance->Emitter(0).NumParticles();
        }
    });
    const int32 updated = particles - SpawnCount;
    return updated > 0 && FloatRows(rig, component, "Particles.Collected", value) == updated;
}

} // namespace

// World 값이 머티리얼을 따른다: 처음 값이 첫 묶기부터 머티리얼 값이다(기본 인스턴스 3을 이긴다,
// base override 기본값 2.5, vector). 머티리얼 Set은 바로 written이고 반영은 다음 프레임 처음이다.
// 비트가 같은 Set은 revision을 올리지 않고, ResetValues를 따른다. 연결 안 된 이름(Free)은 컬렉션
// 기본값이다.
TEST(PlumeCollectionMaterialLink_WorldFollows) {
    CookLoadRig rig;
    REQUIRE(StartLinked(rig));
    const ObjectHandle component = SpawnLinked(rig);
    REQUIRE(rig.IsActive(component));
    CHECK(AllCollected(rig, component, WeatherSpeed));
    auto world = Collections(rig).WorldValues(SystemCookId(GustLow));
    REQUIRE(world);
    const ObjectHandle values = world.Value().Handle();
    CHECK(Published(rig, values, "Speed") == WeatherSpeed);
    CHECK(Published(rig, values, "Gusty") == WeatherGusty);
    CHECK(Published(rig, values, "Free") == FreeDefault);
    auto tint = StoreOf(rig, values)->GetColor("Tint");
    REQUIRE(tint);
    CHECK(tint.Value().r == WeatherTint.r);
    CHECK(tint.Value().b == WeatherTint.b);

    const AssetId weather = SystemCookId(WeatherLow);
    REQUIRE(Materials(rig).SetScalar(weather, NameOf(rig, "Speed"), 9.0f));
    CHECK(Written(rig, values, "Speed") == 9.0f);
    CHECK(Published(rig, values, "Speed") == WeatherSpeed);
    REQUIRE(rig.Tick());
    CHECK(Published(rig, values, "Speed") == 9.0f);
    CHECK(AllCollected(rig, component, 9.0f));

    const uint64 revision = StoreOf(rig, values)->Revision();
    REQUIRE(Materials(rig).SetScalar(weather, NameOf(rig, "Speed"), 9.0f));
    CHECK(!StoreOf(rig, values)->IsDirty());
    REQUIRE(rig.Tick());
    CHECK(StoreOf(rig, values)->Revision() == revision);

    REQUIRE(Materials(rig).ResetValues(weather));
    CHECK(Written(rig, values, "Speed") == WeatherSpeed);
    REQUIRE(rig.Tick());
    CHECK(AllCollected(rig, component, WeatherSpeed));
}

// 연결 이름의 Plume Set은 Unsupported와 Warning 한 번이다(둘째는 로그 없음, 값 그대로). 연결 안 된
// 이름은 Set된다.
TEST(PlumeCollectionMaterialLink_SetBlocked) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    REQUIRE(StartLinked(rig));
    auto world = Collections(rig).WorldValues(SystemCookId(GustLow));
    REQUIRE(world);
    SharedPtr<PlumeCollectionStore> store = StoreOf(rig, world.Value().Handle());
    auto first = store->SetFloat("Speed", 1.0f);
    REQUIRE(!first);
    CHECK(first.Error() == ErrorCode::Unsupported);
    auto second = store->SetFloat("Speed", 1.0f);
    REQUIRE(!second);
    CHECK(second.Error() == ErrorCode::Unsupported);
    CHECK(logs.CountContaining(LogLevel::Warning, "is driven by material collection") == 1);
    CHECK(Written(rig, world.Value().Handle(), "Speed") == WeatherSpeed);
    CHECK(store->SetFloat("Free", 6.0f).IsOk());
    CHECK(Written(rig, world.Value().Handle(), "Free") == 6.0f);

    // Sparks가 부르는 값 객체 Set(bool)도 연결 이름이면 false다(12.13.7절).
    bool scripted = true;
    bool freeScripted = false;
    REQUIRE(rig.world->With<PlumeCollectionValues>(world.Value().Handle(),
                                                   [&](PlumeCollectionValues& values) noexcept {
                                                       scripted = values.SetFloat("Speed", 2.0f);
                                                       freeScripted = values.SetFloat("Free", 7.0f);
                                                   }));
    CHECK(!scripted);
    CHECK(freeScripted);
    CHECK(logs.CountContaining(LogLevel::Warning, "is driven by material collection") == 1);
}

// 만든 값은 만들 때의 머티리얼 값이고 따라가지 않는다. 사본(시스템 override Calm)은 자산 값이다.
// 둘 다 연결 이름 Set이 막힌다.
TEST(PlumeCollectionMaterialLink_CreatedAndCopies) {
    CookLoadRig rig;
    REQUIRE(StartLinked(rig));
    const AssetId weather = SystemCookId(WeatherLow);
    REQUIRE(Materials(rig).SetScalar(weather, NameOf(rig, "Speed"), 9.0f));
    auto created = Collections(rig).CreateValues(SystemCookId(GustLow));
    REQUIRE(created);
    const ObjectHandle handle = created.Value().Handle();
    CHECK(Published(rig, handle, "Speed") == 9.0f);
    REQUIRE(Materials(rig).SetScalar(weather, NameOf(rig, "Speed"), 11.0f));
    REQUIRE(rig.Tick());
    CHECK(Written(rig, handle, "Speed") == 9.0f);
    CHECK(StoreOf(rig, handle)->SetFloat("Speed", 1.0f).Error() == ErrorCode::Unsupported);

    auto copy = Collections(rig).InstanceValues(SystemCookId(CalmLow));
    REQUIRE(copy);
    CHECK(Published(rig, copy.Value().Handle(), "Speed") == CalmValue);
    CHECK(StoreOf(rig, copy.Value().Handle())->SetFloat("Speed", 1.0f).Error() ==
          ErrorCode::Unsupported);
}

namespace {

// Free 기본값만 바꾼 Gust 패키지 새 판이다(모양 같음).
Array<uint8> CookGustVersion(Allocator& allocator, float freeDefault) noexcept {
    SystemCookScene scene;
    Need(scene.ready, "cook scene did not start");
    LinkedObjects objects = MakeLinked(scene);
    SetFloatDefault(scene, objects.gust, 3, freeDefault);
    return CopyBytes(allocator, asset_test::Write(scene.env.allocator, scene.Objects(),
                                                  objects.gustPackage.Handle(), CookedOptions())
                                    .View());
}

} // namespace

// Plume 컬렉션 제자리 새 판(12.12.8절)이 연결 값을 컬렉션 기본값으로 덮어도, 반영 1이 지금 머티리얼
// 값을 다시 쓴다(12.13.6절). 연결 안 된 Free는 새 기본값이다.
TEST(PlumeCollectionMaterialLink_PlumeReloadKeepsMaterial) {
    CookLoadRig rig;
    rig.refreshable = true;
    REQUIRE(StartLinked(rig));
    auto world = Collections(rig).WorldValues(SystemCookId(GustLow));
    REQUIRE(world);
    const ObjectHandle values = world.Value().Handle();
    REQUIRE(Materials(rig).SetScalar(SystemCookId(WeatherLow), NameOf(rig, "Speed"), 9.0f));
    REQUIRE(rig.Tick());
    const SharedPtr<PlumeCollectionStore> before = StoreOf(rig, values);
    auto created = Collections(rig).CreateValues(SystemCookId(GustLow));
    REQUIRE(created);
    CHECK(Published(rig, created.Value().Handle(), "Speed") == 9.0f);

    constexpr float NewFree = 8.0f;
    REQUIRE(rig.Resave(GustLow, CookGustVersion(rig.allocator, NewFree)));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    CHECK(StoreOf(rig, values) == before);
    CHECK(Published(rig, values, "Free") == NewFree);
    CHECK(Published(rig, values, "Speed") == 9.0f);
    CHECK(Published(rig, values, "Gusty") == WeatherGusty);
    CHECK(Published(rig, created.Value().Handle(), "Speed") == 9.0f);
    CHECK(Published(rig, created.Value().Handle(), "Free") == NewFree);
}

namespace {

// scalar Free(12)를 더한 Weather 패키지 새 판이다(머티리얼 이름이 바뀐다 — Reloaded).
Array<uint8> CookWeatherVersion(Allocator& allocator) noexcept {
    SystemCookScene scene;
    Need(scene.ready, "cook scene did not start");
    LinkedObjects objects = MakeLinked(scene);
    AddScalar(scene, objects.weather, WeatherLow, "Free", 12.0f);
    return CopyBytes(allocator, asset_test::Write(scene.env.allocator, scene.Objects(),
                                                  objects.weatherPackage.Handle(), CookedOptions())
                                    .View());
}

} // namespace

// 머티리얼 컬렉션 새 판이 이름을 더하면 다시 연결된다(12.13.6절 반영 2): 전에 연결 안 된 Free가
// 머티리얼 값(12)을 따르고 Plume Set이 막힌다. 연결되어 있던 Speed는 그대로 따른다.
TEST(PlumeCollectionMaterialLink_MaterialReloadRelinks) {
    CookLoadRig rig;
    rig.refreshable = true;
    REQUIRE(StartLinked(rig));
    auto world = Collections(rig).WorldValues(SystemCookId(GustLow));
    REQUIRE(world);
    const ObjectHandle values = world.Value().Handle();
    REQUIRE(StoreOf(rig, values)->SetFloat("Free", 6.0f));
    REQUIRE(rig.Tick());
    CHECK(Published(rig, values, "Free") == 6.0f);

    REQUIRE(rig.Resave(WeatherLow, CookWeatherVersion(rig.allocator)));
    for (int32 frame = 0; frame < 6; ++frame) {
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
    }

    CHECK(Published(rig, values, "Free") == 12.0f);
    CHECK(Published(rig, values, "Speed") == WeatherSpeed);
    auto blocked = StoreOf(rig, values)->SetFloat("Free", 1.0f);
    REQUIRE(!blocked);
    CHECK(blocked.Error() == ErrorCode::Unsupported);
}

// 머티리얼 컬렉션 값이 없는 World: Warning 한 번, 컬렉션 값(기본 인스턴스 3)이고 효과는 돈다.
TEST(PlumeCollectionMaterialLink_NoMaterialSubsystem) {
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    REQUIRE(StartLinked(rig, false));
    CHECK(rig.world->GetSubsystem<ParameterCollectionSubsystem>() == nullptr);
    const ObjectHandle component = SpawnLinked(rig);
    REQUIRE(rig.IsActive(component));
    CHECK(AllCollected(rig, component, GustInstanceValue));
    auto created = Collections(rig).CreateValues(SystemCookId(GustLow));
    REQUIRE(created);
    CHECK(logs.CountContaining(LogLevel::Warning, "has no material parameter collections") == 1);
}

} // namespace rocks::plume_collection_material_link_test

#endif
