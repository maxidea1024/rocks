#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/EffectActor.generated.h>
#include <EnginePlume/EffectActor.h>
#include <EnginePlume/EffectSpawn.h>
#include <Meta/EditorMetadata.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeExecutionState.h>
#include <World/Component.generated.h>
#include <World/Component.h>

#include "EnginePlumeEffectFixture.h"

// PU5h4 효과 생성 함수·효과 Actor·카탈로그 시험이다(Docs/Design/Plume/08-Simulation/
// 08.24-Pu5h4SpawnFunctions.ko.md 8.24.5절).
namespace engine_plume_effect_spawn_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

constexpr double TransformTolerance = 1.0e-6;
constexpr double ParentScale = 2.0;
constexpr double ZeroScale = 0.0;
constexpr float NoAge = 0.0f;
constexpr double HalfScale = 0.5;
constexpr bool StartPlay = true;
constexpr bool WithoutPlume = false;
constexpr const char* EffectDisplayName = "Effect";
constexpr const char* MuzzleSocket = "Muzzle";
constexpr const char* UserStateName = "User.State";
constexpr const char* EffectsCategory = "Effects";
constexpr const char* AutoReleaseWarning =
    "Effect pool method AutoRelease is not supported yet; the effect runs without pooling";
constexpr int32 CompleteState = static_cast<int32>(PlumeExecutionState::Complete);
// 파괴 요청은 프레임 끝 정리가 처리한다(효과 Actor 파괴는 같은 정리의 다음 round). 회수까지 넉넉히
// 두 프레임을 돌린다(IsAlive는 파괴 대기도 죽은 것으로 본다).
constexpr uint32 DestroyFrames = 2;
const Vec3d SpawnLocation(100.0, 200.0, 300.0);
const Vec3d SpawnScale(2.0, 2.0, 2.0);
const Vec3d ParentLocation(10.0, 0.0, 0.0);
const Vec3d EffectOffset(5.0, 0.0, 0.0);
// 부모(ParentLocation, 크기 ParentScale) 기준 EffectOffset의 월드 위치다.
const Vec3d AttachedWorldLocation(20.0, 0.0, 0.0);
// 반사(y 뒤집힘) socket 크기와 비균일 인자 크기다(SnapToTarget 축별 역수 — PUD193).
const Vec3d MirroredScale(1.0, -1.0, 1.0);
const Vec3d UnevenScale(1.0, 2.0, 4.0);
const Vec3d UnevenRelativeScale(0.5, 1.0, 2.0);

Vec3d Uniform(double scale) noexcept {
    return Vec3d(scale, scale, scale);
}

Transform SpawnTransform() noexcept {
    return Transform(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double>),
                     SpawnLocation, SpawnScale);
}

bool SameTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation.Equals(right.translation, TransformTolerance) &&
           left.scale.Equals(right.scale, TransformTolerance) &&
           left.rotation.Equals(right.rotation, TransformTolerance);
}

SoftObjectRef<PlumeSystem> SystemRef(EffectFixture& fixture) noexcept {
    SoftObjectRef<PlumeSystem> reference(fixture.allocator);
    Need(reference.TryAssign(EffectFixtureAsset, StringView()).IsOk(),
         "system reference was not assigned");
    return reference;
}

// 효과든 부모든 Component의 소유 Actor다(없으면 null).
ObjectHandle OwnerOf(EffectFixture& fixture, ObjectHandle component) noexcept {
    ObjectHandle owner;
    (void)fixture.world->With<Component>(
        component, [&](Component& value) noexcept { owner = value.GetOwner(); });
    return owner;
}

// 준비 통지 대신 공유 값을 넣는다(로더 없는 시험 World — 대기 중 활성을 이어 한다).
bool Ready(EffectFixture& fixture, ObjectHandle component) noexcept {
    bool applied = false;
    const bool reached = fixture.On(component, [&](EffectComponent& value) noexcept {
        applied = value.ApplyLoadedSystem(EffectFixtureAsset, fixture.data).IsOk();
    });
    return reached && applied;
}

// 장부에 있고 파괴 대기가 아닌가(Actor·Component 모두 — 회수되면 With가 실패한다).
template <class Type>
bool IsAlive(EffectFixture& fixture, ObjectHandle object) noexcept {
    return fixture.world->With<Type>(object, [](Type&) noexcept {}).IsOk() &&
           !fixture.world->IsPendingDestroy(object);
}

bool TickFrames(EffectFixture& fixture, uint32 frames) noexcept {
    for (uint32 frame = 0; frame < frames; ++frame) {
        if (!fixture.Tick()) {
            return false;
        }
    }

    return true;
}

bool Complete(EffectFixture& fixture, ObjectHandle component) noexcept {
    bool set = false;
    const bool reached = fixture.On(component, [&](EffectComponent& value) noexcept {
        set = value.Instance() != nullptr &&
              value.Instance()->Users().SetInt(UserStateName, CompleteState);
    });
    return reached && set;
}

usize ActorCount(EffectFixture& fixture) noexcept {
    usize count = 0;
    fixture.world->ForEachActor([&](ObjectHandle) noexcept { ++count; });
    return count;
}

Result<Transform> WorldOf(EffectFixture& fixture, ObjectHandle component) noexcept {
    return fixture.world->With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.TryWorldTransform(); });
}

Transform RelativeOf(EffectFixture& fixture, ObjectHandle component) noexcept {
    Transform relative;
    (void)fixture.world->With<SceneComponent>(
        component, [&](SceneComponent& scene) noexcept { relative = scene.RelativeTransform(); });
    return relative;
}

// 부착 시험의 부모다(크기 scale, 위치 ParentLocation).
ObjectHandle SpawnParent(EffectFixture& fixture, const Vec3d& scale) noexcept {
    auto actor = fixture.world->SpawnActor<EffectFixtureActor>();
    Need(static_cast<bool>(actor), "parent actor was not spawned");
    auto parent = fixture.world->AddComponent<EffectFixtureParent>(actor.Value());
    Need(static_cast<bool>(parent), "parent component was not added");
    const Transform placed(Quatd::Identity(), ParentLocation, scale);
    Need(fixture.world
             ->With<SceneComponent>(
                 parent.Value(),
                 [&](SceneComponent& scene) noexcept { return scene.SetRelativeTransform(placed); })
             .IsOk(),
         "parent transform was not set");
    return parent.Value();
}

// SpawnEffectAt은 효과 Actor의 root 컴포넌트를 transform에 두고 system·autoDestroy를 넣은 뒤
// 활성한다(준비 뒤).
TEST(EnginePlume_SpawnEffectAtPlaces) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    auto spawned = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform());
    REQUIRE(spawned);
    const ObjectHandle component = spawned.Value();
    REQUIRE(!component.IsNull());
    const ObjectHandle owner = OwnerOf(fixture, component);
    REQUIRE(fixture.world
                ->With<EffectActor>(owner,
                                    [&](EffectActor& actor) noexcept {
                                        CHECK(actor.RootComponent() == component);
                                        CHECK(!actor.SavesWithWorld());
                                    })
                .IsOk());
    auto world = WorldOf(fixture, component);
    REQUIRE(world);
    CHECK(SameTransform(world.Value(), SpawnTransform()));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.autoDestroy);
        CHECK(!value.autoActivate);
    }));
    // 준비 통지가 시스템(같은 자산)을 받아 대기 중 활성을 이어 한다.
    REQUIRE(Ready(fixture, component));
    REQUIRE(
        fixture.On(component, [](EffectComponent& value) noexcept { CHECK(value.IsActive()); }));
    REQUIRE(fixture.Tick());
    CHECK(fixture.AgeOf(component) > NoAge);
}

// autoActivate 거짓이면 준비 뒤에도 활성하지 않는다.
TEST(EnginePlume_SpawnEffectAtInactive) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    EffectSpawnOptions options;
    options.autoActivate = false;
    auto spawned = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform(), options);
    REQUIRE(spawned);
    REQUIRE(Ready(fixture, spawned.Value()));
    REQUIRE(fixture.On(spawned.Value(),
                       [](EffectComponent& value) noexcept { CHECK(!value.IsActive()); }));
}

// 자동 파괴 효과는 완료하면 효과 Actor와 함께 없어지고, autoDestroy 거짓이면 둘 다 남는다.
TEST(EnginePlume_SpawnEffectAtAutoDestroy) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    EffectSpawnOptions keep;
    keep.autoDestroy = false;
    auto destroyed = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform());
    auto kept = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform(), keep);
    REQUIRE(destroyed);
    REQUIRE(kept);
    const ObjectHandle destroyedOwner = OwnerOf(fixture, destroyed.Value());
    const ObjectHandle keptOwner = OwnerOf(fixture, kept.Value());
    REQUIRE(Ready(fixture, destroyed.Value()));
    REQUIRE(Ready(fixture, kept.Value()));
    REQUIRE(fixture.Tick());
    REQUIRE(Complete(fixture, destroyed.Value()));
    REQUIRE(Complete(fixture, kept.Value()));
    REQUIRE(TickFrames(fixture, DestroyFrames));
    CHECK(!IsAlive<Component>(fixture, destroyed.Value()));
    CHECK(!IsAlive<Actor>(fixture, destroyedOwner));
    CHECK(IsAlive<Component>(fixture, kept.Value()));
    CHECK(IsAlive<Actor>(fixture, keptOwner));
    REQUIRE(fixture.On(kept.Value(),
                       [](EffectComponent& value) noexcept { CHECK(value.IsComplete()); }));
}

// 쓰는 쪽이 효과 컴포넌트를 없애도 효과 Actor가 함께 없어진다(PUD192). 다른 Actor의 효과 컴포넌트를
// 없애도 그 Actor는 남는다.
TEST(EnginePlume_SpawnEffectAtDestroyComponent) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    auto spawned = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform());
    REQUIRE(spawned);
    const ObjectHandle owner = OwnerOf(fixture, spawned.Value());
    const ObjectHandle plain = fixture.Spawn();
    const ObjectHandle plainOwner = OwnerOf(fixture, plain);
    REQUIRE(fixture.world->DestroyComponent(spawned.Value()));
    REQUIRE(fixture.world->DestroyComponent(plain));
    REQUIRE(TickFrames(fixture, DestroyFrames));
    CHECK(!IsAlive<Actor>(fixture, owner));
    CHECK(IsAlive<Actor>(fixture, plainOwner));
}

// 서버가 살려 둔 효과 Actor는 효과가 끝나도 남는다. 서버가 놓은 뒤에는 함께 없어진다.
TEST(EnginePlume_SpawnEffectAtLeavesReceivedActors) {
    for (const bool released : {false, true}) {
        EffectFixture fixture;
        REQUIRE(fixture.started);
        auto finished = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform());
        auto removed = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform());
        REQUIRE((finished && removed));
        const ObjectHandle owners[] = {OwnerOf(fixture, finished.Value()),
                                       OwnerOf(fixture, removed.Value())};
        for (const ObjectHandle owner : owners) {
            REQUIRE(fixture.world->MarkActorReceived(owner));
            REQUIRE((!released || fixture.world->ReleaseReceivedActor(owner).IsOk()));
        }

        REQUIRE(Ready(fixture, finished.Value()));
        REQUIRE(fixture.Tick());
        REQUIRE(Complete(fixture, finished.Value()));
        REQUIRE(fixture.world->DestroyComponent(removed.Value()));
        REQUIRE(TickFrames(fixture, DestroyFrames));
        CHECK((!IsAlive<Component>(fixture, finished.Value()) &&
               !IsAlive<Component>(fixture, removed.Value())));
        for (const ObjectHandle owner : owners) {
            CHECK(IsAlive<Actor>(fixture, owner) == !released);
        }
    }
}

// PlumeWorldSubsystem 없는 World는 아무것도 만들지 않고 null handle이다(인자도 보지 않는다 —
// PUD194).
TEST(EnginePlume_SpawnEffectWithoutPlume) {
    EffectFixture fixture(HandOptions(), StartPlay, WithoutPlume);
    REQUIRE(fixture.started);
    const usize actors = ActorCount(fixture);
    auto at = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform());
    REQUIRE(at);
    CHECK(at.Value().IsNull());
    auto attached =
        SpawnEffectAttached(*fixture.world, SystemRef(fixture), ObjectHandle(), StringView(),
                            Transform(), EffectAttachLocation::KeepRelativeOffset);
    REQUIRE(attached);
    CHECK(attached.Value().IsNull());
    CHECK(ActorCount(fixture) == actors);
}

// World가 끝나 subsystem이 정리됐으면(UE bIsTearingDown) null handle이다.
TEST(EnginePlume_SpawnEffectAfterCleanup) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    REQUIRE(fixture.world->EndPlay(EndPlayReason::Quit));
    REQUIRE(fixture.plume->IsCleanedUp());
    auto at = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform());
    REQUIRE(at);
    CHECK(at.Value().IsNull());
}

// 무효 변환은 InvalidArgument이고 아무것도 만들지 않는다.
TEST(EnginePlume_SpawnEffectAtInvalidTransform) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const usize actors = ActorCount(fixture);
    Transform broken = SpawnTransform();
    broken.translation.x = platform::PlatformMath::QuietNaN<double>();
    CHECK(SpawnEffectAt(*fixture.world, SystemRef(fixture), broken).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ActorCount(fixture) == actors);
}

// 부착 위치 방식 넷: 상대 offset, 월드 위치, 월드 크기 유지, 상대 크기(부모 크기 2).
TEST(EnginePlume_SpawnEffectAttachedLocations) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle parent = SpawnParent(fixture, Uniform(ParentScale));
    const ObjectHandle parentOwner = OwnerOf(fixture, parent);
    const Transform offset(Quatd::Identity(), EffectOffset, Vec3d::One());
    auto spawn = [&](EffectAttachLocation location) noexcept {
        auto spawned = SpawnEffectAttached(*fixture.world, SystemRef(fixture), parent, MuzzleSocket,
                                           offset, location);
        Need(spawned.IsOk() && !spawned.Value().IsNull(), "attached effect was not spawned");
        return spawned.Value();
    };

    const ObjectHandle relative = spawn(EffectAttachLocation::KeepRelativeOffset);
    CHECK(OwnerOf(fixture, relative) == parentOwner);
    CHECK(SameTransform(RelativeOf(fixture, relative), offset));
    REQUIRE(fixture.world->With<SceneComponent>(relative, [&](SceneComponent& scene) noexcept {
        CHECK(scene.Parent() == parent);
        CHECK(scene.AttachSocketName() == StringView(MuzzleSocket));
    }));
    auto relativeWorld = WorldOf(fixture, relative);
    REQUIRE(relativeWorld);
    CHECK(relativeWorld.Value().translation.Equals(AttachedWorldLocation, TransformTolerance));
    // 생성 값과 활성(준비 뒤)은 SpawnEffectAt과 같다.
    REQUIRE(fixture.On(relative, [](EffectComponent& value) noexcept {
        CHECK(value.autoDestroy);
        CHECK(!value.autoActivate);
    }));
    REQUIRE(Ready(fixture, relative));
    REQUIRE(fixture.On(relative, [](EffectComponent& value) noexcept { CHECK(value.IsActive()); }));

    const ObjectHandle world = spawn(EffectAttachLocation::KeepWorldPosition);
    auto placed = WorldOf(fixture, world);
    REQUIRE(placed);
    CHECK(SameTransform(placed.Value(), offset));

    const ObjectHandle snapped = spawn(EffectAttachLocation::SnapToTarget);
    const Transform snappedRelative = RelativeOf(fixture, snapped);
    CHECK(snappedRelative.translation.Equals(EffectOffset, TransformTolerance));
    CHECK(snappedRelative.scale.Equals(Uniform(HalfScale), TransformTolerance));
    REQUIRE(fixture.world->With<SceneComponent>(snapped, [](SceneComponent& scene) noexcept {
        CHECK(scene.WorldScale3D().Equals(Vec3d::One(), TransformTolerance));
    }));

    const ObjectHandle scaled = spawn(EffectAttachLocation::SnapToTargetIncludingScale);
    CHECK(SameTransform(RelativeOf(fixture, scaled), offset));
    auto scaledWorld = WorldOf(fixture, scaled);
    REQUIRE(scaledWorld);
    CHECK(scaledWorld.Value().scale.Equals(Vec3d(ParentScale, ParentScale, ParentScale),
                                           TransformTolerance));
}

// SnapToTarget 크기는 축별 역수다: 반사 socket(y −1)에서도 월드 크기가 인자 크기이고, 비균일 인자
// 크기는 축마다 나뉜다(UE Scale × GetSafeScaleReciprocal — PUD193).
TEST(EnginePlume_SpawnEffectAttachedSnapScale) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle mirrored = SpawnParent(fixture, MirroredScale);
    auto flipped = SpawnEffectAttached(*fixture.world, SystemRef(fixture), mirrored, StringView(),
                                       Transform(), EffectAttachLocation::SnapToTarget);
    REQUIRE(flipped);
    REQUIRE(
        fixture.world->With<SceneComponent>(flipped.Value(), [](SceneComponent& scene) noexcept {
            CHECK(scene.RelativeTransform().scale.Equals(MirroredScale, TransformTolerance));
            CHECK(scene.WorldScale3D().Equals(Vec3d::One(), TransformTolerance));
        }));
    const ObjectHandle doubled = SpawnParent(fixture, Uniform(ParentScale));
    const Transform uneven(Quatd::Identity(), EffectOffset, UnevenScale);
    auto spread = SpawnEffectAttached(*fixture.world, SystemRef(fixture), doubled, StringView(),
                                      uneven, EffectAttachLocation::SnapToTarget);
    REQUIRE(spread);
    REQUIRE(fixture.world->With<SceneComponent>(spread.Value(), [](SceneComponent& scene) noexcept {
        CHECK(scene.RelativeTransform().scale.Equals(UnevenRelativeScale, TransformTolerance));
        CHECK(scene.WorldScale3D().Equals(UnevenScale, TransformTolerance));
    }));
}

// 잘못된 부착 대상은 InvalidArgument이고, 부착 실패는 더한 컴포넌트를 남기지 않는다.
TEST(EnginePlume_SpawnEffectAttachedErrors) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const Transform offset(Quatd::Identity(), EffectOffset, Vec3d::One());
    auto attach = [&](ObjectHandle target, EffectAttachLocation location) noexcept {
        return SpawnEffectAttached(*fixture.world, SystemRef(fixture), target, StringView(), offset,
                                   location);
    };

    CHECK(attach(ObjectHandle(), EffectAttachLocation::KeepRelativeOffset).Error() ==
          ErrorCode::InvalidArgument);
    const ObjectHandle parent = SpawnParent(fixture, Uniform(ParentScale));
    const ObjectHandle parentOwner = OwnerOf(fixture, parent);
    // Actor는 SceneComponent가 아니다.
    CHECK(attach(parentOwner, EffectAttachLocation::KeepRelativeOffset).Error() ==
          ErrorCode::InvalidArgument);
    // 다른 World의 컴포넌트다.
    EffectFixture other;
    REQUIRE(other.started);
    const ObjectHandle foreign = other.Spawn();
    CHECK(attach(foreign, EffectAttachLocation::KeepRelativeOffset).Error() ==
          ErrorCode::InvalidArgument);
    // 파괴 대기 대상이다(정리 뒤 효과가 원점 근처로 튀지 않게).
    const ObjectHandle dying = SpawnParent(fixture, Uniform(ParentScale));
    REQUIRE(fixture.world->DestroyComponent(dying));
    CHECK(attach(dying, EffectAttachLocation::KeepRelativeOffset).Error() ==
          ErrorCode::InvalidArgument);
    // 크기 0 부모에는 월드 위치를 유지하거나 월드 크기를 지켜 붙일 수 없다(PUD193).
    const ObjectHandle flat = SpawnParent(fixture, Uniform(ZeroScale));
    const ObjectHandle flatOwner = OwnerOf(fixture, flat);
    const Result<uint32> components = fixture.world->GetComponents(flatOwner, {});
    REQUIRE(components);
    CHECK(attach(flat, EffectAttachLocation::KeepWorldPosition).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(attach(flat, EffectAttachLocation::SnapToTarget).Error() == ErrorCode::InvalidArgument);
    REQUIRE(TickFrames(fixture, DestroyFrames));
    const Result<uint32> after = fixture.world->GetComponents(flatOwner, {});
    REQUIRE(after);
    CHECK(after.Value() == components.Value());
}

// AutoRelease는 None처럼 돌고 경고는 프로세스에 한 번이다. ManualRelease는 Unsupported이고 아무것도
// 만들지 않는다(PUD165).
TEST(EnginePlume_SpawnEffectPoolMethods) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    EffectSpawnOptions options;
    options.poolMethod = EffectPoolMethod::AutoRelease;
    auto first = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform(), options);
    REQUIRE(first);
    CHECK(!first.Value().IsNull());
    // AutoRelease를 쓰는 시험은 이것 하나라 이 프로세스의 첫 경고다(시험은 한 번씩 돈다).
    CHECK(logs.Count(AutoReleaseWarning) == 1);
    auto second = SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform(), options);
    REQUIRE(second);
    CHECK(logs.Count(AutoReleaseWarning) == 1);
    const usize actors = ActorCount(fixture);
    options.poolMethod = EffectPoolMethod::ManualRelease;
    CHECK(SpawnEffectAt(*fixture.world, SystemRef(fixture), SpawnTransform(), options).Error() ==
          ErrorCode::Unsupported);
    CHECK(ActorCount(fixture) == actors);
}

// 카탈로그: 효과 컴포넌트는 고를 수 있는 Component(범주 Effects)이고 효과 Actor는 배치할 수 없다.
TEST(EnginePlume_EffectCatalogTypes) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    auto component = fixture.types.Acquire(ObjectTypeIdOf<EffectComponent>());
    REQUIRE(component);
    CHECK(component.Value().Kind() == TypeKind::Class);
    CHECK(component.Value().IsA(ObjectTypeIdOf<Component>()));
    CHECK(!HasFlag(component.Value().Schema().flags, TypeFlags::Abstract));
    auto actor = fixture.types.Acquire(ObjectTypeIdOf<EffectActor>());
    REQUIRE(actor);
    CHECK(actor.Value().IsA(ObjectTypeIdOf<Actor>()));
#if ROCKS_WITH_EDITOR_DATA
    const TypeSchema& schema = component.Value().Schema();
    REQUIRE(schema.editor != nullptr);
    CHECK(StringView(schema.editor->category.Data(), schema.editor->category.Size()) ==
          StringView(EffectsCategory));
    CHECK(StringView(schema.editor->displayName.Data(), schema.editor->displayName.Size()) ==
          StringView(EffectDisplayName));
    CHECK(!HasFlag(schema.editor->flags, TypeEditFlags::NotPlaceable));
    CHECK(!HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker));
    const TypeSchema& actorSchema = actor.Value().Schema();
    REQUIRE(actorSchema.editor != nullptr);
    CHECK(HasFlag(actorSchema.editor->flags, TypeEditFlags::NotPlaceable));
#else
    (void)EffectsCategory;
    (void)EffectDisplayName;
#endif
}

} // namespace engine_plume_effect_spawn_tests_file
