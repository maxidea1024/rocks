#include "SkinnedMeshTestSupport.h"

#include <Base/Compiler.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Components/ArrowComponent.generated.h>
#include <WorldIntegration/Components/ArrowComponent.h>
#include <WorldIntegration/Components/BillboardComponent.generated.h>
#include <WorldIntegration/Components/BillboardComponent.h>
#include <WorldIntegration/Components/DrawFrustumComponent.generated.h>
#include <WorldIntegration/Components/DrawFrustumComponent.h>
#include <WorldIntegration/Components/PhysicalAnimationComponent.generated.h>
#include <WorldIntegration/Components/PhysicalAnimationComponent.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>

// 표시 컴포넌트, LOD 맞추기, 물리 애니메이션의 필드 편집 시험이다(Docs/Design/EngineRuntime
// 30.8절 — CR8).
#if ROCKS_WITH_EDITOR_DATA
namespace component_field_edit_tests_file {

using namespace rocks;
using namespace component_edit_test_support;
using rocks::test::skinned_mesh_component_tests_file::EmptyActor;
using rocks::test::skinned_mesh_component_tests_file::Fixture;

namespace {

// 쓸 때 읽는 필드다(Primitive의 다섯과 이 컴포넌트들의 것).
constexpr const char* FieldsWithoutApply[] = {"canCharacterStepUpOn_",
                                              "ignoreRadialImpulse_",
                                              "ignoreRadialForce_",
                                              "returnMaterialOnMove_",
                                              "traceComplexOnMove_",
                                              "texture_",
                                              "forcedLod_",
                                              "minLod_"};

template <class T>
bool AddTarget(Fixture& fixture, ComponentEditTarget& target) noexcept {
    World& world = *fixture.world;
    auto actor = world.SpawnActor<EmptyActor>();
    if (!actor) {
        return false;
    }

    auto added = world.AddComponent<T>(actor.Value());
    if (!added) {
        return false;
    }

    target.world = &world;
    target.types = &fixture.types;
    target.allocator = &fixture.allocator;
    target.component = added.Value();
    target.type = GeneratedType<T>::Id();
    return true;
}

} // namespace

TEST(ComponentFieldEdit_EveryEditFieldHasASetter) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world->Initialize());
    ComponentEditTarget target;
    REQUIRE(AddTarget<ArrowComponent>(fixture, target));
    CHECK(BrokenEditFields<ArrowComponent>(target, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<BillboardComponent>(target, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<DrawFrustumComponent>(target, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<LodSyncComponent>(target, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<PhysicalAnimationComponent>(target) == 0);
    CHECK(BrokenEditFields<VirtualTextureVolumeComponent>(target) == 0);
}

TEST(ComponentFieldEdit_VirtualTextureVolumeClampsItsGroup) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world->Initialize());
    ComponentEditTarget target;
    using Volume = VirtualTextureVolumeComponent;
    REQUIRE(AddTarget<Volume>(fixture, target));
    constexpr int32 Largest = static_cast<int32>(Volume::MaxScalabilityGroup);
    CHECK(
        Settles<Volume>(target, "scalabilityGroup", 9, Largest, [](const Volume& volume) noexcept {
            return static_cast<int32>(volume.ScalabilityGroup());
        }));
}

TEST(ComponentFieldEdit_SkeletalMeshActorNotifies) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world->Initialize());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<SkeletalMeshActor>();
    REQUIRE(actor);
    ComponentEditTarget target{&world, &fixture.types, &fixture.allocator, actor.Value(),
                               GeneratedType<SkeletalMeshActor>::Id()};
    const auto notifies = [&]() noexcept {
        return target.Of<SkeletalMeshActor>(
            [](const SkeletalMeshActor& value) noexcept { return value.ShouldDoAnimNotifies(); });
    };
    REQUIRE(notifies());
    EditRecorder recorder(target);
    REQUIRE(target.Edit("shouldDoAnimNotifies", false));
    CHECK(!notifies());
    REQUIRE(recorder.ready && recorder.Undo());
    CHECK(notifies());
}

TEST(ComponentFieldEdit_VisualizersClamp) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world->Initialize());
    ComponentEditTarget target;
    REQUIRE(AddTarget<ArrowComponent>(fixture, target));
    CHECK(Settles<ArrowComponent>(target, "arrowSize", 0.0f, ArrowComponent::MinArrowScale,
                                  [](const ArrowComponent& c) noexcept { return c.ArrowSize(); }));
    REQUIRE(AddTarget<BillboardComponent>(fixture, target));
    CHECK(Settles<BillboardComponent>(
        target, "opacityMaskRefVal", 3.0f, 1.0f,
        [](const BillboardComponent& c) noexcept { return c.OpacityMaskReference(); }));
    CHECK(Settles<BillboardComponent>(target, "ul", -4.0f, 0.0f,
                                      [](const BillboardComponent& c) noexcept { return c.Ul(); }));
    REQUIRE(AddTarget<DrawFrustumComponent>(fixture, target));
    CHECK(Settles<DrawFrustumComponent>(
        target, "frustumAngle", 200.0f, DrawFrustumComponent::MaxFrustumAngle,
        [](const DrawFrustumComponent& c) noexcept { return c.FrustumAngle(); }));
}

TEST(ComponentFieldEdit_LodSyncRefreshesAfterTheFlush) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world->Initialize());
    ComponentEditTarget target;
    REQUIRE(AddTarget<LodSyncComponent>(fixture, target));
    const auto lods = [](const LodSyncComponent& c) noexcept { return c.CurrentNumLods(); };
    const int32 before = target.Of<LodSyncComponent>(lods);
    EditRecorder recorder(target);
    REQUIRE(target.Edit("numLods", 3));
    CHECK(target.Of<LodSyncComponent>(lods) == before);
    fixture.world->FlushDeferredEditEffects();
    CHECK(target.Of<LodSyncComponent>(lods) == 3);
    REQUIRE(recorder.ready && recorder.Undo());
    fixture.world->FlushDeferredEditEffects();
    CHECK(target.Of<LodSyncComponent>(lods) == before);
    CHECK(Settles<LodSyncComponent>(
        target, "forcedLod", -9, LodSyncComponent::AutomaticLod,
        [](const LodSyncComponent& c) noexcept { return c.ForcedLod(); }));

    // 대응의 음수 LOD는 0이 된다.
    REQUIRE(target.Of<LodSyncComponent>([&](LodSyncComponent& c) noexcept {
        LodSyncMapping mapping(fixture.allocator);
        return mapping.component.TryAssign("Body").IsOk() &&
               mapping.mapping.TryPushBack(2).IsOk() &&
               c.SetCustomLodMapping(Span<const LodSyncMapping>(&mapping, 1)).IsOk();
    }));
    REQUIRE(target.Edit("customLodMapping[0].mapping[0]", -3));
    CHECK(target.Of<LodSyncComponent>([](const LodSyncComponent& c) noexcept {
        return c.CustomLodMapping()[0].mapping[0] == 0;
    }));
}

} // namespace component_field_edit_tests_file
#endif
