#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetRuntime/PackageReader.h>
#include <Attenuation/ShapeAttenuationSettings.h>
#include <Gameplay/Components/HapticComponent.generated.h>
#include <Gameplay/Components/HapticComponent.h>
#include <Gameplay/LocalPlayer.h>
#include <InputActions/Haptics/HapticAttenuation.generated.h>
#include <InputActions/Haptics/HapticAttenuation.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <World/Actor.generated.h>

// 레벨에 놓은 진동 컴포넌트가 저장과 쿠킹을 지나 그대로인지 보는 시험이다(Docs/Design/InputActions
// 10.8절).
namespace rocks::level_haptic_component_tests_file {

using namespace cooked_streaming_level_test;

namespace {

constexpr uint64 EffectId = 5484;
constexpr uint64 AttenuationId = 5485;
constexpr uint32 CurveKeys = 2;
constexpr float CurveStart = 0.75f;
constexpr Vec3d Place(100.0, 200.0, 300.0);

// 저장하는 필드를 모두 기본값과 다르게 둔다.
bool Fill(HapticComponent& haptic) noexcept {
    SystemAllocator allocator;
    SoftObjectRef<input::HapticEffectAsset> effect(allocator);
    SoftObjectRef<input::HapticAttenuation> attenuation(allocator);
    haptic.autoActivate = false;
    haptic.stopOnDisable = false;
    haptic.autoDestroy = true;
    haptic.stopWhenOwnerDestroyed = true;
    haptic.looping = false;
    haptic.ignoreTimeDilation = true;
    haptic.intensityMultiplier = 0.5f;
    haptic.overrideAttenuation = true;
    ShapeAttenuationSettings& values = haptic.attenuationOverrides;
    values.model = AttenuationModel::Custom;
    values.shape = AttenuationShape::Capsule;
    values.shapeExtents = Vec3(50.0f, 20.0f, 0.0f);
    values.falloffDistance = 123.0f;
    return values.customCurve.TryAddKey(0.0f, CurveStart) &&
           values.customCurve.TryAddKey(1.0f, 0.0f) && effect.TryAssign(FixedId(EffectId), "") &&
           attenuation.TryAssign(FixedId(AttenuationId), "") && haptic.SetEffectAsset(effect) &&
           haptic.SetAttenuationAsset(attenuation);
}

void CheckFilled(const HapticComponent& haptic) noexcept {
    CHECK(!haptic.autoActivate && !haptic.stopOnDisable);
    CHECK(haptic.autoDestroy && haptic.stopWhenOwnerDestroyed);
    CHECK(!haptic.looping && haptic.ignoreTimeDilation);
    CHECK(haptic.intensityMultiplier == 0.5f && haptic.overrideAttenuation);
    const ShapeAttenuationSettings& values = haptic.attenuationOverrides;
    CHECK(values.model == AttenuationModel::Custom && values.shape == AttenuationShape::Capsule);
    CHECK(values.shapeExtents == Vec3(50.0f, 20.0f, 0.0f) && values.falloffDistance == 123.0f);
    CHECK(values.customCurve.KeyCount() == CurveKeys);
    CHECK(values.customCurve.Evaluate(0.0f) == CurveStart);
    CHECK(haptic.EffectAsset().asset == FixedId(EffectId));
    CHECK(haptic.AttenuationAsset().asset == FixedId(AttenuationId));
    CHECK((haptic.RelativeLocation() - Place).Length() == 0.0);
}

// level에서 entity Actor의 root인 진동 컴포넌트다(없으면 null).
const HapticComponent* FindHaptic(ObjectRegistry& registry, const Level& level,
                                  const Guid& entity) noexcept {
    for (const ObjectHandle handle : level.Actors()) {
        const Actor* actor = Pointer<Actor>(registry, handle);
        if (actor != nullptr && actor->GetEntityGuid() == entity) {
            return Pointer<HapticComponent>(registry, actor->RootComponent());
        }
    }

    return nullptr;
}

bool AddAsset(DescriptorScene& scene, const char* path, TypeId type, uint64 id) noexcept {
    auto logical = ParseLogicalPath(scene.env.allocator, path);
    return logical && scene.set.Create(logical.Value(), type, FixedId(id)) &&
           scene.set.Save(FixedId(id), scene.lock, EditorSaveOptions{});
}

// 쿠킹한 레벨이 asset을 함께 읽는지다(LazyLoad가 아닌 값 — AssetSystem 6.3절).
bool DependsHard(const PackageContents& contents, uint64 asset) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset)) {
            return entry.kind == PackageDependencyKind::Hard;
        }
    }

    return false;
}

} // namespace

TEST(HapticComponent_LevelSaveAndCook) {
    DescriptorScene scene("level-haptic");
    REQUIRE(scene.ready);
    REQUIRE(RegisterGameplayTypes(scene.env.modules));
    REQUIRE(AddAsset(scene, "/Game/Rumble", ObjectTypeIdOf<input::HapticEffectAsset>(), EffectId));
    REQUIRE(AddAsset(scene, "/Game/RumbleAttenuation", ObjectTypeIdOf<input::HapticAttenuation>(),
                     AttenuationId));

    const ObjectHandle actor = scene.Spawn<Actor>();
    const ObjectHandle placed = scene.AddScene<HapticComponent>(actor, Place, true);
    REQUIRE(!placed.IsNull());
    REQUIRE(Done(scene.world->With<HapticComponent>(placed, &Fill)));
    const Guid entity = scene.world->GetEntityId(actor);
    REQUIRE(scene.Save());

    // 편집 World를 새로 열어 저장한 것을 읽는다.
    scene.StopWorld();
    REQUIRE(scene.StartWorld(2));
    ObjectRegistry& reopened = scene.world->Objects();
    const Level* level = Pointer<Level>(reopened, scene.level);
    REQUIRE(level != nullptr);
    const HapticComponent* opened = FindHaptic(reopened, *level, entity);
    REQUIRE(opened != nullptr);
    CheckFilled(*opened);

    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CHECK(cooked.warnings.IsEmpty());
    auto contents = ReadPackage(scene.env.allocator, cooked.sink.Bytes(), {});
    REQUIRE(contents);
    CHECK(DependsHard(contents.Value(), EffectId));
    CHECK(DependsHard(contents.Value(), AttenuationId));

    CookedStreamingLevel cookedLevel(scene, cooked, 70);
    bool found = false;
    CHECK(cookedLevel.Visit(nullptr, [&](ObjectRegistry& registry, const Level& body) noexcept {
        const HapticComponent* haptic = FindHaptic(registry, body, entity);
        found = haptic != nullptr;
        if (found) {
            CheckFilled(*haptic);
        }

        return found;
    }));
    CHECK(found);
}

} // namespace rocks::level_haptic_component_tests_file
