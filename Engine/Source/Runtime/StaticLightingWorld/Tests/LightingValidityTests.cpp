#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <StaticLightingWorld/LightBakeInstanceQuery.h>
#include <StaticLightingWorld/LightingValidityProvider.h>
#include <StaticLightingWorld/LightingValidityTable.h>
#include "LevelLightingRegistryFixture.h"

// 등록부의 에디터 유효성 판정 시험이다(Docs/Design/Ignis 14.9.10절 "등록부의 유효성" — IG4b2):
// 판정 테이블, 관련 광원 판정 표의 줄마다, 광원 답 기억과 ValidityChanged 알림, hook 걸기·풀기,
// 광원 키 테이블. 지문은 눈에 보이는 값으로 대신한다 — 인스턴스는 상대 위치 X, 광원은 세기다.
using namespace rocks;
namespace lighting_validity_tests_file {

using namespace rocks::lighting_registry_test;

namespace {

#if ROCKS_WITH_EDITOR_DATA

// 판정 재료 패키지의 첫 id다(표마다 하나씩 오른다).
constexpr uint64 TablePackageId = 5801;

// 레벨 패키지 에셋 id다.
constexpr uint64 MainLevelId = 5901;
constexpr uint64 SubLevelId = 5902;

constexpr uint32 CurrentVersion = 3;
constexpr double PlaceX = 40.0;
constexpr double MovedX = 90.0;
constexpr float LightIntensity = 12.0f;
constexpr float OtherIntensity = 25.0f;

// 값의 지문이다(0이 아니다).
uint64 PrintOf(double value) noexcept {
    return static_cast<uint64>(value) + 1;
}

// 표를 돌려주고 지금 값의 지문을 견주는 시험 hook이다.
class FakeValidity final : public LightingValidityProvider {
public:
    uint32 FingerprintVersion() const noexcept override {
        return version;
    }

    uint64 Revision() const noexcept override {
        return revision;
    }

    const LightingValidityTable* FindTable(AssetId lightingData) noexcept override {
        for (const Slot& slot : slots) {
            if (slot.table != nullptr && slot.asset == lightingData) {
                return slot.table;
            }
        }

        return nullptr;
    }

    bool IsInstanceValid(World& world, ObjectHandle component,
                         const LightmapInstanceEntry& entry) noexcept override {
        auto x = world.With<SceneComponent>(component, [](SceneComponent& value) noexcept {
            return value.RelativeTransform().translation.x;
        });
        return x && PrintOf(x.Value()) == entry.inputFingerprint;
    }

    bool AreInstancesValid(World&, const LightBakeInstanceQuery& query,
                           const LightmapInstanceEntry& entry) noexcept override {
        return PrintOf(static_cast<double>(query.placedHash.bytes[0])) == entry.inputFingerprint;
    }

    bool IsLightValid(World& world, ObjectHandle light,
                      const LightBakeLightEntry& entry) noexcept override {
        ++lightCalls;
        auto intensity = world.With<LightComponent>(
            light, [](LightComponent& value) noexcept { return value.Intensity(); });
        CHECK(static_cast<bool>(intensity));
        return intensity &&
               PrintOf(static_cast<double>(intensity.Value())) == entry.inputFingerprint;
    }

    // lighting 자료의 표를 두고 답이 달라졌음을 알린다.
    void Use(uint64 lighting, const LightingValidityTable& table) noexcept {
        for (Slot& slot : slots) {
            if (slot.table == nullptr || slot.asset == FixedId(lighting)) {
                slot = Slot{FixedId(lighting), &table};
                break;
            }
        }

        ++revision;
    }

    // lighting 자료의 표를 없앤다(파일을 읽지 못한다).
    void Remove(uint64 lighting) noexcept {
        for (Slot& slot : slots) {
            if (slot.asset == FixedId(lighting)) {
                slot = Slot{};
            }
        }

        ++revision;
    }

    struct Slot {
        AssetId asset{};
        const LightingValidityTable* table = nullptr;
    };

    Slot slots[2];
    uint32 version = CurrentVersion;
    uint64 revision = 0;
    uint32 lightCalls = 0;
};

// hook을 바꾸고 끝날 때 되돌린다.
struct HookScope {
    explicit HookScope(LightingValidityProvider* provider) noexcept
        : previous(SetLightingValidityProvider(provider)) {
    }

    ~HookScope() {
        (void)SetLightingValidityProvider(previous);
    }

    HookScope(const HookScope&) = delete;
    HookScope& operator=(const HookScope&) = delete;

    LightingValidityProvider* previous;
};

// 판정 표 하나의 내용이다.
struct TableSpec {
    LightBakeKey instance;
    // 인스턴스와 볼륨 모두의 Static 광원이다.
    Span<const LightBakeKey> usedLights;
    // 표의 광원 항목이다(빈 키면 없음).
    LightBakeKey light;
    // Guid 순이다.
    Span<const Guid> bakedLevels;
    // Guid 순이다.
    Span<const Guid> bakedLevelInstances;
    // LitInstanceGuid 몫 볼륨에도 usedLights를 둔다.
    bool instanceVolume = false;
    // 표가 온 게시다. 올린 자료의 것과 다르면 그 자료는 지난 자료다.
    Guid publishId = LitPublishId(LitAId);
};

// spec의 LevelLightingData를 만들어 table에 옮긴다.
bool FillTable(AssetEnv& env, uint64 package, const TableSpec& spec,
               LightingValidityTable& table) noexcept {
    ObjectRegistry& registry = *env.source;
    auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(package), PackageKind::Cooked);
    if (!made) {
        return false;
    }

    const ObjectHandle handle = asset_test::Make<LevelLightingData>(
        registry, GeneratedType<LevelLightingData>::Id(), made.Value().Handle(), "");
    if (handle.IsNull()) {
        return false;
    }

    auto addVolume = [&](LevelLightingData& value, const Guid& instance) noexcept {
        auto volume = value.volumes.TryEmplaceBack(env.allocator);
        if (!volume) {
            return false;
        }

        volume.Value()->levelInstance = instance;
        return volume.Value()->data.includedStaticLights.TryAppend(spec.usedLights).IsOk();
    };
    return asset_test::WithBorrow<LevelLightingData>(
        registry, handle, [&](LevelLightingData& value) noexcept {
            value.fingerprintVersion = CurrentVersion;
            value.publishId = spec.publishId;
            auto instance = value.instances.TryEmplaceBack(env.allocator);
            if (!instance) {
                return false;
            }

            instance.Value()->key = spec.instance;
            instance.Value()->inputFingerprint = PrintOf(PlaceX);
            if (!instance.Value()->relevantStaticLights.TryAppend(spec.usedLights) ||
                !value.bakedLevels.TryAppend(spec.bakedLevels) ||
                !value.bakedLevelInstances.TryAppend(spec.bakedLevelInstances) ||
                !addVolume(value, Guid{}) ||
                (spec.instanceVolume && !addVolume(value, LitInstanceGuid))) {
                return false;
            }

            if (!spec.light.IsNull()) {
                LightBakeLightEntry light;
                light.key = spec.light;
                light.inputFingerprint = PrintOf(static_cast<double>(LightIntensity));
                if (!value.lights.TryPushBack(light)) {
                    return false;
                }
            }

            return table.Assign(value).IsOk();
        });
}

// world의 광원 컴포넌트다(하나만 있다고 본다. 없으면 null).
ObjectHandle OnlyLight(World& world) noexcept {
    ObjectHandle found;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                if (world.Resolve<LightComponent>(component)) {
                    found = component;
                }
            }
        });
    });
    return found;
}

// ValidityChanged를 Level마다 센다.
struct ValidityCounter {
    static void Record(void* owner, World& world, ObjectHandle level,
                       LevelLightingChange change) noexcept {
        auto* counter = static_cast<ValidityCounter*>(owner);
        if (change != LevelLightingChange::ValidityChanged) {
            return;
        }

        ++counter->total;
        counter->watched += level == counter->level ? 1 : 0;
        if (auto* registry = world.GetSubsystem<LevelLightingRegistry>()) {
            auto updated = registry->UpdateValidity();
            counter->busy = !updated && updated.Error() == ErrorCode::Busy;
        }
    }

    // 마지막으로 물은 뒤의 알림 수다.
    uint32 Take() noexcept {
        const uint32 taken = total;
        total = 0;
        watched = 0;
        return taken;
    }

    ObjectHandle level;
    uint32 total = 0;
    uint32 watched = 0;
    bool busy = false;
};

bool PlaceAt(World& world, ObjectHandle component, double x) noexcept {
    return world
        .With<SceneComponent>(component,
                              [x](SceneComponent& value) noexcept {
                                  return value.SetRelativeLocation(Vec3d(x, 0.0, 0.0));
                              })
        .IsOk();
}

bool Dim(World& world, ObjectHandle light, float intensity) noexcept {
    return world
        .With<LightComponent>(
            light,
            [intensity](LightComponent& value) noexcept { return value.SetIntensity(intensity); })
        .IsOk();
}

// 메시 자리 컴포넌트 하나와 광원 하나를 가진 author Level이다.
struct LitLevel {
    AuthoredLevel level;
    LightBakeKey instanceKey;
    LightBakeKey lightKey;
};

bool AuthorLit(RegistryScene& scene, bool main, LitLevel& out) noexcept {
    out.level = scene.Author(main);
    if (out.level.level.IsNull() || !PlaceAt(*scene.author, out.level.component, PlaceX)) {
        return false;
    }

    const ObjectHandle light = scene.AuthorLight(out.level);
    if (light.IsNull() || !Dim(*scene.author, light, LightIntensity)) {
        return false;
    }

    out.instanceKey = scene.AuthoredKey(out.level);
    out.lightKey = scene.AuthoredKey(light);
    return !out.instanceKey.IsNull() && !out.lightKey.IsNull();
}

// world의 WorldSettings 하나의 스트리밍을 켜거나 끈다.
bool SetStreaming(World& world, bool isEnabled) noexcept {
    bool set = false;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (world.Resolve<WorldSettings>(actor)) {
            set = world
                      .With<WorldSettings>(actor,
                                           [isEnabled](WorldSettings& settings) noexcept {
                                               settings.streaming.enabled = isEnabled;
                                           })
                      .IsOk();
        }
    });
    return set;
}

LitSpec SpecFor(uint64 id, const LitLevel& level) noexcept {
    LitSpec spec;
    spec.id = id;
    spec.instanceKey = level.instanceKey;
    spec.lightKey = level.lightKey;
    return spec;
}

#endif

} // namespace

#if ROCKS_WITH_EDITOR_DATA

// 판정 테이블은 EditorOnly 칸까지 옮기고, 테이블 규칙에 맞지 않는 자료는 CorruptData이고 비운다.
TEST(StaticLightingWorld_ValidityTableAssign) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    const LightBakeKey used[] = {LitKey(7), LitKey(8)};
    const Guid baked[] = {FixedId(MainLevelId).value};
    TableSpec spec;
    spec.instance = LitKey(1);
    spec.usedLights = used;
    spec.light = LitKey(7);
    spec.bakedLevels = baked;
    const Guid placed[] = {LitInstanceGuid};
    spec.bakedLevelInstances = placed;
    LightingValidityTable table(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, table));
    CHECK(table.FingerprintVersion() == CurrentVersion);
    CHECK(table.PublishId() == LitPublishId(LitAId));
    REQUIRE(table.BakedLevels().Size() == 1u);
    CHECK(table.BakedLevels()[0] == baked[0]);
    REQUIRE(table.BakedLevelInstances().Size() == 1u);
    CHECK(table.BakedLevelInstances()[0] == LitInstanceGuid);
    const LightmapInstanceEntry* instance = table.FindInstance(LitKey(1), 0);
    REQUIRE(instance != nullptr);
    CHECK(instance->inputFingerprint == PrintOf(PlaceX));
    CHECK(instance->relevantStaticLights.Size() == 2u);
    CHECK(table.FindInstance(LitKey(1), 1) == nullptr);
    const LightBakeLightEntry* light = table.FindLight(LitKey(7));
    REQUIRE(light != nullptr);
    CHECK(light->inputFingerprint == PrintOf(static_cast<double>(LightIntensity)));
    const VolumeLightmapEntry* volume = table.FindVolume(Guid{});
    REQUIRE(volume != nullptr);
    CHECK(volume->data.includedStaticLights.Size() == 2u);

    // 빈 키 인스턴스는 규칙 위반이다.
    spec.instance = LightBakeKey{};
    CHECK(!FillTable(env, TablePackageId + 1, spec, table));
    CHECK(table.Instances().IsEmpty() && table.BakedLevels().IsEmpty());
    CHECK(table.BakedLevelInstances().IsEmpty());
    CHECK((table.FingerprintVersion() == 0u && table.PublishId() == Guid{}));
}

// hook을 자료보다 늦게 걸면 알림이 온다. 테이블이 없거나 지문 버전이 다르면 유효하다. 옮긴
// 컴포넌트만 무효이고, 광원이 바뀌면 UpdateValidity가 한 번 알리며 그 광원을 쓰는 인스턴스와 볼륨이
// 무효다. 되돌리면 한 번 알리고 다시 유효하다. 지운 광원도 무효다. hook을 풀면 찾기와 같다.
TEST(StaticLightingWorld_ValidityFollowsValues) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    REQUIRE(AuthorLit(scene, true, main));
    const LitSpec specs[] = {SpecFor(LitAId, main)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    World& world = *scene.world;
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId));
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(level));
    const ObjectHandle component = scene.FindComponent(main.instanceKey);
    const ObjectHandle light = scene.FindComponent(main.lightKey);
    REQUIRE(!component.IsNull() && !light.IsNull());
    ValidityCounter counter;
    counter.level = level;
    REQUIRE(registry.AddChangeListener(&ValidityCounter::Record, &counter));
    auto instanceValid = [&]() noexcept {
        return registry.FindValidInstance(component, 0).IsFound();
    };
    auto lightValid = [&]() noexcept { return registry.FindValidLight(light).IsFound(); };
    auto volumeValid = [&]() noexcept { return registry.FindValidVolume(level).IsFound(); };

    // hook이 없으면 알리지 않고 찾기와 같다.
    HookScope none(nullptr);
    CHECK(registry.UpdateValidity());
    (void)counter.Take();
    CHECK(registry.UpdateValidity());
    CHECK(counter.Take() == 0u);
    CHECK(instanceValid() && lightValid() && volumeValid());

    FakeValidity validity;
    {
        HookScope installed(&validity);
        CHECK(registry.UpdateValidity());
        CHECK(counter.watched == 1u && counter.Take() == 1u);
        CHECK(counter.busy);
        // 테이블이 없으면 판정하지 않는다.
        REQUIRE(PlaceAt(world, component, MovedX));
        CHECK(instanceValid() && lightValid() && volumeValid());

        const LightBakeKey used[] = {main.lightKey};
        const Guid baked[] = {FixedId(MainLevelId).value};
        TableSpec spec;
        spec.instance = main.instanceKey;
        spec.usedLights = used;
        spec.light = main.lightKey;
        spec.bakedLevels = baked;
        LightingValidityTable table(env.allocator);
        REQUIRE(FillTable(env, TablePackageId, spec, table));
        validity.Use(LitAId, table);
        CHECK(registry.UpdateValidity());
        CHECK(counter.Take() == 1u);
        CHECK(!instanceValid());
        CHECK(registry.FindInstance(main.instanceKey, 0).IsFound());
        CHECK(lightValid() && volumeValid());
        // 지문 정의가 다르면 견줄 수 없다.
        validity.version = CurrentVersion + 1;
        CHECK(instanceValid());
        validity.version = CurrentVersion;
        REQUIRE(PlaceAt(world, component, PlaceX));
        CHECK(instanceValid());
        CHECK(registry.UpdateValidity());
        CHECK(counter.Take() == 0u);

        // 광원을 바꾸면 다음 갱신이 한 번 알린다. 그 전에는 광원 자신도 앞선 답이다(동적 직접광과
        // 구운 직접광이 겹치지 않는다).
        REQUIRE(Dim(world, light, 0.0f));
        CHECK(instanceValid() && lightValid() && volumeValid());
        CHECK(registry.UpdateValidity());
        CHECK(counter.Take() == 1u);
        CHECK(!instanceValid() && !lightValid() && !volumeValid());
        REQUIRE(Dim(world, light, OtherIntensity));
        CHECK(registry.UpdateValidity());
        CHECK(counter.Take() == 0u);
        CHECK(!instanceValid());
        REQUIRE(Dim(world, light, LightIntensity));
        CHECK(registry.UpdateValidity());
        CHECK(counter.Take() == 1u);
        CHECK(instanceValid() && lightValid() && volumeValid());

        REQUIRE(world.DestroyComponent(light));
        CHECK(registry.UpdateValidity());
        CHECK(counter.Take() == 1u);
        CHECK(!instanceValid() && !volumeValid());
        CHECK(registry.UpdateValidity());
        CHECK(counter.Take() == 0u);
    }

    CHECK(registry.UpdateValidity());
    CHECK(counter.Take() == 1u);
    CHECK(instanceValid() && volumeValid());
    REQUIRE(registry.RemoveChangeListener(&ValidityCounter::Record, &counter));
}

// 인스턴스 여럿을 대신하는 항목은 묶음의 키로 찾고, 컴포넌트가 아니라 물음의 값으로 판정한다.
// 묶음이 다르면 찾지 못하고, 묶음 없는 키와도 섞이지 않는다.
TEST(StaticLightingWorld_ValidityOfInstances) {
    for (const bool hasGroup : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterRegistryTypes(env));
        RegistryScene scene(env);
        REQUIRE(scene.MakeAuthor());
        LitLevel main;
        REQUIRE(AuthorLit(scene, true, main));
        LightBakeInstanceGroup group;
        group.asset = Guid{0x47, 0x52};
        group.part = 2;
        if (hasGroup) {
            auto ref = scene.author->MakeEntityRef(env.allocator, main.level.component);
            REQUIRE(static_cast<bool>(ref));
            main.instanceKey =
                MakeLightBakeKey(ref.Value().entity, ref.Value().subPath.View(), group);
        }

        const LitSpec specs[] = {SpecFor(LitAId, main)};
        REQUIRE((scene.Cook(Span<const LitSpec>(specs)) && scene.MakeWorld(true)));
        LevelLightingRegistry& registry = *scene.registry;
        const ObjectHandle level = scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId));
        REQUIRE(scene.rig.Settle());
        REQUIRE(registry.IsRegistered(level));
        // 키가 묶음의 것이면 컴포넌트를 키로 찾을 수 없으므로 같은 Actor의 것으로 얻는다.
        ObjectHandle component;
        scene.world->ForEachActor([&](ObjectHandle actor) noexcept {
            (void)scene.world->With<Actor>(actor, [&](Actor& value) noexcept {
                for (const ObjectHandle candidate : value.Components()) {
                    auto ref = scene.world->MakeEntityRef(env.allocator, candidate);
                    const bool isFound =
                        ref && (hasGroup ? MakeLightBakeKey(ref.Value().entity,
                                                            ref.Value().subPath.View(), group)
                                         : MakeLightBakeKey(ref.Value().entity,
                                                            ref.Value().subPath.View())) ==
                                   main.instanceKey;
                    component = isFound ? candidate : component;
                }
            });
        });
        REQUIRE(!component.IsNull());

        LightBakeInstanceQuery query;
        query.component = component;
        query.group = hasGroup ? Optional<LightBakeInstanceGroup>(group) : NullOpt;
        const auto isFound = [&]() noexcept {
            return registry.FindValidInstances(query).IsFound();
        };
        HookScope none(nullptr);
        CHECK(isFound());
        CHECK(registry.FindValidInstance(component, 0).IsFound() == !hasGroup);

        LightBakeInstanceGroup other = group;
        other.part = group.part + 1;
        const Optional<LightBakeInstanceGroup> own = query.group;
        query.group = other;
        CHECK(!isFound());
        query.group = own;

        const LightBakeKey used[] = {main.lightKey};
        const Guid baked[] = {FixedId(MainLevelId).value};
        TableSpec spec;
        spec.instance = main.instanceKey;
        spec.usedLights = used;
        spec.light = main.lightKey;
        spec.bakedLevels = baked;
        LightingValidityTable table(env.allocator);
        REQUIRE(FillTable(env, TablePackageId, spec, table));
        FakeValidity validity;
        HookScope installed(&validity);
        validity.Use(LitAId, table);
        REQUIRE(registry.UpdateValidity());
        query.placedHash.bytes[0] = static_cast<uint8>(PlaceX);
        CHECK(isFound());
        query.placedHash.bytes[0] = static_cast<uint8>(PlaceX) + 1;
        CHECK(!isFound());
        query.placedHash.bytes[0] = static_cast<uint8>(PlaceX);

        // 관련 광원이 바뀌어도 무효다.
        const ObjectHandle light = scene.FindComponent(main.lightKey);
        REQUIRE(Dim(*scene.world, light, OtherIntensity));
        REQUIRE(registry.UpdateValidity());
        CHECK(!isFound());
    }
}

// 다른 Level의 관련 광원 판정이다(14.9.10절 표의 줄마다): 굽던 Level이 빠져 있으면 유효, 모두
// 있는데 광원이 없으면 무효, 자료를 기다리면 유효, 항목과 광원이 있으면 지문 비교, Level을 내리면
// 다시 유효다. 뒤집힌 광원은 그 항목을 가진 자료와 그것을 쓰는 자료에 알린다.
TEST(StaticLightingWorld_ValidityOfOtherLevelLights) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    LitLevel sub;
    REQUIRE((AuthorLit(scene, true, main) && AuthorLit(scene, false, sub)));
    const LitSpec specs[] = {SpecFor(LitAId, main), SpecFor(LitBId, sub)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    World& world = *scene.world;
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle mainLevel = scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId));
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(mainLevel));
    const ObjectHandle component = scene.FindComponent(main.instanceKey);
    REQUIRE(!component.IsNull());
    auto instanceValid = [&]() noexcept {
        return registry.FindValidInstance(component, 0).IsFound();
    };

    // main의 인스턴스가 sub의 광원을 쓴다.
    const LightBakeKey used[] = {sub.lightKey};
    const Guid both[] = {FixedId(MainLevelId).value, FixedId(SubLevelId).value};
    TableSpec spec;
    spec.instance = main.instanceKey;
    spec.usedLights = used;
    spec.light = main.lightKey;
    spec.bakedLevels = both;
    LightingValidityTable withSub(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, withSub));
    spec.bakedLevels = Span<const Guid>(both, 1);
    LightingValidityTable mainOnly(env.allocator);
    REQUIRE(FillTable(env, TablePackageId + 1, spec, mainOnly));
    FakeValidity validity;
    HookScope installed(&validity);

    // 항목도 광원도 없다.
    validity.Use(LitAId, withSub);
    REQUIRE(registry.UpdateValidity());
    CHECK(instanceValid());
    validity.Use(LitAId, mainOnly);
    REQUIRE(registry.UpdateValidity());
    CHECK(!instanceValid());

    // 자료를 기다리는 동안은 유효하다.
    const ObjectHandle subLevel = scene.Adopt(sub.level, LitBId, {}, false, FixedId(SubLevelId));
    REQUIRE(registry.IsPending(subLevel));
    CHECK(instanceValid());
    REQUIRE(scene.rig.Settle());
    REQUIRE(registry.IsRegistered(subLevel));
    // 광원 자료의 테이블을 아직 모른다.
    CHECK(instanceValid());

    // 항목과 광원이 모두 있으면 견준다.
    TableSpec subSpec;
    subSpec.instance = sub.instanceKey;
    subSpec.light = sub.lightKey;
    subSpec.publishId = LitPublishId(LitBId);
    LightingValidityTable subTable(env.allocator);
    REQUIRE(FillTable(env, TablePackageId + 2, subSpec, subTable));
    validity.Use(LitBId, subTable);
    REQUIRE(registry.UpdateValidity());
    CHECK(instanceValid());
    ValidityCounter counter;
    counter.level = mainLevel;
    REQUIRE(registry.AddChangeListener(&ValidityCounter::Record, &counter));
    const ObjectHandle subLight = scene.FindComponent(sub.lightKey);
    REQUIRE(Dim(world, subLight, OtherIntensity));
    REQUIRE(registry.UpdateValidity());
    // main은 그 광원을 쓰고, sub는 그 광원을 가졌다.
    CHECK(counter.watched == 1u && counter.Take() == 2u);
    CHECK(!instanceValid());
    CHECK(!registry.FindValidLight(subLight).IsFound());

    // Level을 내리면 지워진 것인지 모른다.
    REQUIRE(world.DestroyLevel(subLevel));
    validity.Use(LitAId, withSub);
    REQUIRE(registry.UpdateValidity());
    CHECK(counter.Take() == 1u);
    CHECK(instanceValid());
    REQUIRE(registry.RemoveChangeListener(&ValidityCounter::Record, &counter));
}

// 관련 광원이 World에 있는데 올린 자료 어디에도 항목이 없으면(그 Level의 자료가 없다) 무효다.
TEST(StaticLightingWorld_ValidityOfUnbakedRelevantLight) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    LitLevel sub;
    REQUIRE((AuthorLit(scene, true, main) && AuthorLit(scene, false, sub)));
    const LitSpec specs[] = {SpecFor(LitAId, main)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    REQUIRE(!scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId)).IsNull());
    REQUIRE(scene.rig.Settle());
    const LightBakeKey used[] = {sub.lightKey};
    const Guid baked[] = {FixedId(MainLevelId).value, FixedId(SubLevelId).value};
    TableSpec spec;
    spec.instance = main.instanceKey;
    spec.usedLights = used;
    spec.bakedLevels = baked;
    LightingValidityTable table(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, table));
    FakeValidity validity;
    HookScope installed(&validity);
    validity.Use(LitAId, table);
    REQUIRE(registry.UpdateValidity());
    const ObjectHandle component = scene.FindComponent(main.instanceKey);
    CHECK(registry.FindValidInstance(component, 0).IsFound());
    REQUIRE(!scene.Adopt(sub.level, 0, {}, false, FixedId(SubLevelId)).IsNull());
    REQUIRE(registry.UpdateValidity());
    CHECK(!registry.FindValidInstance(component, 0).IsFound());
}

// 스트리밍 World에서 보이지 않는 광원은 내려간 셀의 것일 수 있으므로 무효로 보지 않는다. 셀은
// 구운 Level로 세지 않는다.
TEST(StaticLightingWorld_ValidityOfStreamedLights) {
    for (const bool isStreaming : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterRegistryTypes(env));
        RegistryScene scene(env);
        REQUIRE(scene.MakeAuthor());
        LitLevel main;
        LitLevel body;
        REQUIRE((AuthorLit(scene, true, main) && AuthorLit(scene, false, body)));
        REQUIRE(SetStreaming(*scene.author, isStreaming));
        // 셀 광원의 항목은 주 Level 자료에 있다.
        LitSpec cooked = SpecFor(LitAId, main);
        cooked.lightKey = body.lightKey;
        const LitSpec specs[] = {cooked};
        REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
        REQUIRE(scene.MakeWorld(true));
        World& world = *scene.world;
        LevelLightingRegistry& registry = *scene.registry;
        REQUIRE(!scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId)).IsNull());
        const ObjectHandle cell = scene.Adopt(body.level, 0, {}, false, FixedId(MainLevelId), 0);
        REQUIRE(!cell.IsNull());
        REQUIRE(scene.rig.Settle());
        const ObjectHandle component = scene.FindComponent(main.instanceKey);
        const LightBakeKey used[] = {body.lightKey};
        const Guid baked[] = {FixedId(MainLevelId).value};
        TableSpec spec;
        spec.instance = main.instanceKey;
        spec.usedLights = used;
        spec.light = body.lightKey;
        spec.bakedLevels = baked;
        LightingValidityTable table(env.allocator);
        REQUIRE(FillTable(env, TablePackageId, spec, table));
        FakeValidity validity;
        HookScope installed(&validity);
        validity.Use(LitAId, table);
        REQUIRE(registry.UpdateValidity());
        CHECK(registry.FindValidInstance(component, 0).IsFound());

        // 셀을 내렸다. 스트리밍이 아니면 지워진 광원이다.
        REQUIRE(world.DestroyLevel(cell));
        REQUIRE(registry.UpdateValidity());
        CHECK(registry.FindValidInstance(component, 0).IsFound() == isStreaming);
    }
}

// 셀만 있고 주 Level이 아직 없으면, 셀의 Level 에셋 id가 같아도 구운 Level이 있는 것이 아니다.
TEST(StaticLightingWorld_ValidityIgnoresCellsAsBakedLevels) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    LitLevel body;
    REQUIRE((AuthorLit(scene, true, main) && AuthorLit(scene, false, body)));
    const LitSpec specs[] = {SpecFor(LitAId, main)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    LevelLightingRegistry& registry = *scene.registry;
    REQUIRE(!scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId)).IsNull());
    REQUIRE(!scene.Adopt(body.level, 0, {}, false, FixedId(SubLevelId), 0).IsNull());
    REQUIRE(scene.rig.Settle());
    // 어느 자료에도 항목이 없고 World에도 없는 광원이다.
    const LightBakeKey used[] = {LitKey(0x77)};
    const Guid baked[] = {FixedId(MainLevelId).value, FixedId(SubLevelId).value};
    TableSpec spec;
    spec.instance = main.instanceKey;
    spec.usedLights = used;
    spec.bakedLevels = baked;
    LightingValidityTable table(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, table));
    FakeValidity validity;
    HookScope installed(&validity);
    validity.Use(LitAId, table);
    REQUIRE(registry.UpdateValidity());
    CHECK(registry.FindValidInstance(scene.FindComponent(main.instanceKey), 0).IsFound());
}

// 관련 광원으로 쓰는 곳이 없는 광원이 바뀌어도 그 광원의 Level에 알린다. 알리지 않으면 광원의
// proxy가 구운 것으로 남아 직접광이 빠진다.
TEST(StaticLightingWorld_ValidityNotifiesOwnLight) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    REQUIRE(AuthorLit(scene, true, main));
    const LitSpec specs[] = {SpecFor(LitAId, main)};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    World& world = *scene.world;
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle level = scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId));
    REQUIRE(scene.rig.Settle());
    TableSpec spec;
    spec.instance = main.instanceKey;
    spec.light = main.lightKey;
    LightingValidityTable table(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, table));
    FakeValidity validity;
    HookScope installed(&validity);
    validity.Use(LitAId, table);
    REQUIRE(registry.UpdateValidity());
    const ObjectHandle light = scene.FindComponent(main.lightKey);
    CHECK(registry.FindValidLight(light).IsFound());
    ValidityCounter counter;
    counter.level = level;
    REQUIRE(registry.AddChangeListener(&ValidityCounter::Record, &counter));
    REQUIRE(Dim(world, light, OtherIntensity));
    REQUIRE(registry.UpdateValidity());
    CHECK(counter.watched == 1u && counter.Take() == 1u);
    CHECK(!registry.FindValidLight(light).IsFound());
    CHECK(registry.FindValidInstance(scene.FindComponent(main.instanceKey), 0).IsFound());
    REQUIRE(registry.RemoveChangeListener(&ValidityCounter::Record, &counter));
}

// Level 인스턴스 안 광원의 항목은 주 Level 자료에 있다. 인스턴스가 World에 없으면 지워진 광원이
// 아니라 유효하고, 구울 때 있던 인스턴스가 다 있는데 광원이 없으면 무효다.
TEST(StaticLightingWorld_ValidityOfInstanceLights) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    LitLevel body;
    REQUIRE((AuthorLit(scene, true, main) && AuthorLit(scene, false, body)));

    // 인스턴스 안 광원의 키는 편입해야 정해진다.
    REQUIRE(scene.MakeWorld(false));
    World& world = *scene.world;
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle placed = scene.Adopt(body.level, 0, LitInstanceGuid);
    REQUIRE(!placed.IsNull());
    const ObjectHandle light = OnlyLight(world);
    REQUIRE(!light.IsNull());
    auto key = MakeLightBakeKey(world, env.allocator, light);
    REQUIRE(key);
    CHECK(!(key.Value() == body.lightKey));
    LitSpec cooked = SpecFor(LitAId, main);
    cooked.lightKey = key.Value();
    const LitSpec specs[] = {cooked};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(registry.BindManager(*scene.rig.manager));
    REQUIRE(!scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId)).IsNull());
    REQUIRE(scene.rig.Settle());
    const ObjectHandle component = scene.FindComponent(main.instanceKey);
    auto instanceValid = [&]() noexcept {
        return registry.FindValidInstance(component, 0).IsFound();
    };

    const LightBakeKey used[] = {key.Value()};
    const Guid baked[] = {FixedId(MainLevelId).value};
    const Guid instances[] = {LitInstanceGuid};
    TableSpec spec;
    spec.instance = main.instanceKey;
    spec.usedLights = used;
    spec.light = key.Value();
    spec.bakedLevels = baked;
    spec.bakedLevelInstances = instances;
    LightingValidityTable table(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, table));
    spec.bakedLevelInstances = Span<const Guid>();
    LightingValidityTable withoutInstance(env.allocator);
    REQUIRE(FillTable(env, TablePackageId + 1, spec, withoutInstance));
    FakeValidity validity;
    HookScope installed(&validity);
    validity.Use(LitAId, table);
    REQUIRE(registry.UpdateValidity());
    CHECK(instanceValid());
    REQUIRE(Dim(world, light, OtherIntensity));
    REQUIRE(registry.UpdateValidity());
    CHECK(!instanceValid());

    REQUIRE(world.DestroyLevel(placed));
    REQUIRE(registry.UpdateValidity());
    CHECK(instanceValid());
    REQUIRE(registry.UpdateValidity());
    CHECK(instanceValid());
    // 인스턴스 없이 구운 자료라면 지워진 광원이다.
    validity.Use(LitAId, withoutInstance);
    REQUIRE(registry.UpdateValidity());
    CHECK(!instanceValid());
}

// 알림은 자료를 가진 Level과 편입된 인스턴스 Level에 한 번씩 가고, 인스턴스 몫 볼륨도 담긴 광원으로
// 판정한다. 광원 키 테이블은 광원이 여럿인 Level을 편입해도 World를 한 번만 훑는다.
TEST(StaticLightingWorld_ValidityReachesInstanceLevels) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    LitLevel body;
    REQUIRE((AuthorLit(scene, true, main) && AuthorLit(scene, false, body)));
    REQUIRE(!scene.AuthorLight(body.level).IsNull());
    LitSpec cooked = SpecFor(LitAId, main);
    cooked.instanceVolume = true;
    const LitSpec specs[] = {cooked};
    REQUIRE(scene.Cook(Span<const LitSpec>(specs)));
    REQUIRE(scene.MakeWorld(true));
    World& world = *scene.world;
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle mainLevel = scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId));
    REQUIRE(scene.rig.Settle());
    const LightBakeKey used[] = {main.lightKey};
    TableSpec spec;
    spec.instance = main.instanceKey;
    spec.usedLights = used;
    spec.light = main.lightKey;
    spec.instanceVolume = true;
    LightingValidityTable table(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, table));
    FakeValidity validity;
    HookScope installed(&validity);
    validity.Use(LitAId, table);
    REQUIRE(registry.UpdateValidity());
    CHECK(registry.FindValidVolume(mainLevel).IsFound());
    CHECK(registry.Stats().lightScans == 1u);

    const uint64 lights = world.LightRevision();
    const ObjectHandle instance = scene.Adopt(body.level, 0, LitInstanceGuid);
    REQUIRE(!instance.IsNull());
    CHECK(world.LightRevision() == lights + 1);
    ValidityCounter counter;
    counter.level = instance;
    REQUIRE(registry.AddChangeListener(&ValidityCounter::Record, &counter));
    REQUIRE(registry.UpdateValidity());
    CHECK(counter.watched == 1u && counter.Take() == 2u);
    CHECK(registry.FindValidVolume(instance).IsFound());
    CHECK(registry.FindValidVolume(mainLevel).IsFound());
    CHECK(registry.Stats().lightScans == 2u);

    REQUIRE(Dim(world, scene.FindComponent(main.lightKey), OtherIntensity));
    REQUIRE(registry.UpdateValidity());
    CHECK(counter.watched == 1u && counter.Take() == 2u);
    CHECK(!registry.FindValidVolume(instance).IsFound());
    CHECK(!registry.FindValidVolume(mainLevel).IsFound());
    CHECK(registry.FindVolume(instance).IsFound());
    CHECK(registry.Stats().lightScans == 2u);
    REQUIRE(registry.RemoveChangeListener(&ValidityCounter::Record, &counter));
}

// 자료를 다시 구워 파일이 바뀌면, 새 판이 오를 때까지 올린 옛 자료는 지난 자료다: 인스턴스·광원·
// 볼륨이 비고, 그 광원을 쓰는 다른 Level의 인스턴스도 무효다. 지문은 같은 장면이라 그대로 맞는다.
// UpdateValidity 전에는 답이 바뀌지 않는다.
TEST(StaticLightingWorld_ValidityOfOutdatedData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    LitLevel sub;
    REQUIRE((AuthorLit(scene, true, main) && AuthorLit(scene, false, sub)));
    const LitSpec specs[] = {SpecFor(LitAId, main), SpecFor(LitBId, sub)};
    REQUIRE((scene.Cook(Span<const LitSpec>(specs)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    const ObjectHandle mainLevel = scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId));
    const ObjectHandle subLevel = scene.Adopt(sub.level, LitBId, {}, false, FixedId(SubLevelId));
    REQUIRE(scene.rig.Settle());
    REQUIRE((registry.IsRegistered(mainLevel) && registry.IsRegistered(subLevel)));
    const ObjectHandle mainMesh = scene.FindComponent(main.instanceKey);
    const ObjectHandle subMesh = scene.FindComponent(sub.instanceKey);
    const ObjectHandle subLight = scene.FindComponent(sub.lightKey);
    REQUIRE((!mainMesh.IsNull() && !subMesh.IsNull() && !subLight.IsNull()));

    // main의 인스턴스가 sub의 광원을 쓴다.
    const LightBakeKey used[] = {sub.lightKey};
    const Guid both[] = {FixedId(MainLevelId).value, FixedId(SubLevelId).value};
    TableSpec mainSpec;
    mainSpec.instance = main.instanceKey;
    mainSpec.usedLights = used;
    mainSpec.light = main.lightKey;
    mainSpec.bakedLevels = both;
    TableSpec subSpec;
    subSpec.instance = sub.instanceKey;
    subSpec.light = sub.lightKey;
    subSpec.publishId = LitPublishId(LitBId);
    LightingValidityTable mainTable(env.allocator);
    LightingValidityTable subTable(env.allocator);
    LightingValidityTable rebakedTable(env.allocator);
    REQUIRE((FillTable(env, TablePackageId, mainSpec, mainTable) &&
             FillTable(env, TablePackageId + 1, subSpec, subTable)));
    subSpec.publishId = LitPublishId(LitBId, 1);
    REQUIRE(FillTable(env, TablePackageId + 2, subSpec, rebakedTable));
    FakeValidity validity;
    HookScope installed(&validity);
    validity.Use(LitAId, mainTable);
    validity.Use(LitBId, subTable);
    REQUIRE(registry.UpdateValidity());
    const auto isSubValid = [&]() noexcept {
        const bool isInstance = registry.FindValidInstance(subMesh, 0).IsFound();
        CHECK(registry.FindValidLight(subLight).IsFound() == isInstance);
        CHECK(registry.FindValidVolume(subLevel).IsFound() == isInstance);
        CHECK(registry.FindValidInstance(mainMesh, 0).IsFound() == isInstance);
        return isInstance;
    };
    REQUIRE((isSubValid() && registry.Stats().outdated == 0u));
    const uint64 subSerial = registry.FindInstance(sub.instanceKey, 0).serial;
    const uint64 mainSerial = registry.FindInstance(main.instanceKey, 0).serial;
    ValidityCounter counter;
    counter.level = subLevel;
    REQUIRE(registry.AddChangeListener(&ValidityCounter::Record, &counter));

    // 게시가 파일을 바꿨다. 판정은 다음 UpdateValidity부터 바뀐다.
    LitSpec rebaked = SpecFor(LitBId, sub);
    rebaked.round = 1;
    LitVersion next;
    REQUIRE((next.Write(rebaked) && scene.Save(next.scene, {LitBId})));
    validity.Use(LitBId, rebakedTable);
    CHECK((isSubValid() && !registry.IsOutdated(subSerial)));
    REQUIRE(registry.UpdateValidity());
    CHECK((counter.watched == 1u && counter.Take() == 2u));
    CHECK((!isSubValid() && registry.IsOutdated(subSerial) && !registry.IsOutdated(mainSerial)));
    CHECK((registry.Stats().outdated == 1u && registry.Stats().pending == 0u));
    // main 자신의 광원과 볼륨 자료는 지난 것이 아니다.
    CHECK(registry.FindValidLight(scene.FindComponent(main.lightKey)).IsFound());
    // 지문 정의가 달라 지문을 견줄 수 없어도 지난 자료다.
    validity.version = CurrentVersion + 1;
    REQUIRE(registry.UpdateValidity());
    CHECK(!registry.FindValidInstance(subMesh, 0).IsFound());
    validity.version = CurrentVersion;
    REQUIRE(registry.UpdateValidity());

    // 새 판을 읽는 동안에도 같다.
    registry.RequestChangedData();
    REQUIRE(registry.UpdateValidity());
    CHECK((!isSubValid() && registry.Stats().outdated == 1u));
    REQUIRE(scene.SettleChanges());
    REQUIRE(registry.UpdateValidity());
    CHECK((isSubValid() && registry.Stats().outdated == 0u));
    const uint64 nextSerial = registry.FindInstance(sub.instanceKey, 0).serial;
    CHECK((nextSerial > subSerial && !registry.IsOutdated(nextSerial)));
    CHECK((logs.Undelivered() == 0u && logs.Unloadable() == 0u));
    REQUIRE(registry.RemoveChangeListener(&ValidityCounter::Record, &counter));
}

// 새 판이 끝내 오지 않으면 Warning을 한 번 남기고 기다리는 수에서 뺀다. 조명은 비어 있는 채다.
// 파일이 되돌아오면(판 번호가 같은 표) 다시 유효하다.
TEST(StaticLightingWorld_ValidityOfUndeliveredData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    REQUIRE(AuthorLit(scene, true, main));
    const LitSpec specs[] = {SpecFor(LitAId, main)};
    REQUIRE((scene.Cook(Span<const LitSpec>(specs)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    REQUIRE(!scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId)).IsNull());
    REQUIRE(scene.rig.Settle());
    const ObjectHandle component = scene.FindComponent(main.instanceKey);
    TableSpec spec;
    spec.instance = main.instanceKey;
    spec.light = main.lightKey;
    LightingValidityTable current(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, current));
    spec.publishId = LitPublishId(LitAId, 1);
    LightingValidityTable rebaked(env.allocator);
    REQUIRE(FillTable(env, TablePackageId + 1, spec, rebaked));
    FakeValidity validity;
    HookScope installed(&validity);
    validity.Use(LitAId, rebaked);
    for (uint32 update = 0; update < LevelLightingRegistry::MaxOutdatedUpdates; ++update) {
        REQUIRE(registry.UpdateValidity());
    }

    CHECK((registry.Stats().outdated == 1u && logs.Undelivered() == 0u));
    constexpr uint32 Later = 3;
    for (uint32 update = 0; update < Later; ++update) {
        REQUIRE(registry.UpdateValidity());
        CHECK((registry.Stats().outdated == 0u && logs.Undelivered() == 1u));
        CHECK(!registry.FindValidInstance(component, 0).IsFound());
    }

    validity.Use(LitAId, current);
    REQUIRE(registry.UpdateValidity());
    CHECK(registry.FindValidInstance(component, 0).IsFound());
    // 다시 지난 자료가 되면 처음부터 센다.
    validity.Use(LitAId, rebaked);
    REQUIRE(registry.UpdateValidity());
    CHECK((registry.Stats().outdated == 1u && logs.Undelivered() == 1u));

    // 기다리기를 그만둔 뒤 또 구워도 처음부터 센다.
    for (uint32 update = 0; update < LevelLightingRegistry::MaxOutdatedUpdates; ++update) {
        REQUIRE(registry.UpdateValidity());
    }

    REQUIRE((registry.Stats().outdated == 0u && logs.Undelivered() == 2u));
    spec.publishId = LitPublishId(LitAId, 2);
    LightingValidityTable again(env.allocator);
    REQUIRE(FillTable(env, TablePackageId + 2, spec, again));
    validity.Use(LitAId, again);
    REQUIRE(registry.UpdateValidity());
    CHECK((registry.Stats().outdated == 1u && logs.Undelivered() == 2u));
    CHECK(!registry.FindValidInstance(component, 0).IsFound());
}

// 새 판을 쿠킹하고 읽는 동안은 아무리 걸려도 기다리기를 그만두지 않는다. 표가 사라져도 지난
// 자료라는 답은 새 판이 오를 때까지 그대로다.
TEST(StaticLightingWorld_ValidityWaitsForSlowData) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryLogs logs;
    REQUIRE(logs.started);
    RegistryScene scene(env);
    scene.isRefreshable = true;
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    REQUIRE(AuthorLit(scene, true, main));
    LitSpec cooked = SpecFor(LitAId, main);
    REQUIRE((scene.Cook(Span<const LitSpec>(&cooked, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    REQUIRE(!scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId)).IsNull());
    REQUIRE(scene.rig.Settle());
    const ObjectHandle component = scene.FindComponent(main.instanceKey);
    TableSpec spec;
    spec.instance = main.instanceKey;
    spec.light = main.lightKey;
    spec.publishId = LitPublishId(LitAId, 1);
    LightingValidityTable rebaked(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, rebaked));
    cooked.round = 1;
    LitVersion next;
    REQUIRE((next.Write(cooked) && scene.Save(next.scene, {LitAId})));
    scene.preparer.held = FixedId(LitAId);
    registry.RequestChangedData();
    FakeValidity validity;
    HookScope installed(&validity);
    validity.Use(LitAId, rebaked);
    for (uint32 update = 0; update < LevelLightingRegistry::MaxOutdatedUpdates * 2; ++update) {
        REQUIRE(registry.UpdateValidity());
    }

    CHECK((registry.Stats().outdated == 1u && logs.Undelivered() == 0u));
    validity.Remove(LitAId);
    REQUIRE(registry.UpdateValidity());
    CHECK((!registry.FindValidInstance(component, 0).IsFound() && registry.Stats().outdated == 1u));
    validity.Use(LitAId, rebaked);
    scene.preparer.held = AssetId{};
    REQUIRE(scene.SettleChanges());
    REQUIRE(registry.UpdateValidity());
    CHECK((registry.FindValidInstance(component, 0).IsFound() && registry.Stats().outdated == 0u &&
           logs.Undelivered() == 0u));
}

// publishId가 없는 자료끼리는 견주지 못하므로 지난 자료가 아니다. 한쪽만 있으면 지난 자료다. 표가
// 없거나 hook이 없으면 견주지 않는다.
TEST(StaticLightingWorld_ValidityOfDataWithoutPublishId) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.MakeAuthor());
    LitLevel main;
    REQUIRE(AuthorLit(scene, true, main));
    LitSpec cooked = SpecFor(LitAId, main);
    cooked.hasPublishId = false;
    REQUIRE((scene.Cook(Span<const LitSpec>(&cooked, 1)) && scene.MakeWorld(true)));
    LevelLightingRegistry& registry = *scene.registry;
    REQUIRE(!scene.Adopt(main.level, LitAId, {}, true, FixedId(MainLevelId)).IsNull());
    REQUIRE(scene.rig.Settle());
    const ObjectHandle component = scene.FindComponent(main.instanceKey);
    const auto isValid = [&]() noexcept {
        return registry.FindValidInstance(component, 0).IsFound();
    };
    TableSpec spec;
    spec.instance = main.instanceKey;
    spec.light = main.lightKey;
    LightingValidityTable rebaked(env.allocator);
    REQUIRE(FillTable(env, TablePackageId, spec, rebaked));
    spec.publishId = Guid{};
    LightingValidityTable current(env.allocator);
    REQUIRE(FillTable(env, TablePackageId + 1, spec, current));
    FakeValidity validity;
    {
        HookScope installed(&validity);
        REQUIRE(registry.UpdateValidity());
        CHECK((isValid() && registry.Stats().outdated == 0u));
        validity.Use(LitAId, current);
        REQUIRE(registry.UpdateValidity());
        CHECK((isValid() && registry.Stats().outdated == 0u));
        validity.Use(LitAId, rebaked);
        REQUIRE(registry.UpdateValidity());
        CHECK((!isValid() && registry.Stats().outdated == 1u));
    }

    REQUIRE(registry.UpdateValidity());
    CHECK((isValid() && registry.Stats().outdated == 0u));
}

#else

// 쿠킹한 게임은 판정하지 않는다: UpdateValidity는 아무 일도 하지 않는다.
TEST(StaticLightingWorld_ValidityIsEditorOnly) {
    AssetEnv env;
    REQUIRE(RegisterRegistryTypes(env));
    RegistryScene scene(env);
    REQUIRE(scene.Cook(Span<const LitSpec>()));
    REQUIRE(scene.MakeWorld(true));
    CHECK(scene.registry->UpdateValidity());
}

#endif

} // namespace lighting_validity_tests_file
