#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Lights/LightingChannels.generated.h>
#include <World/Primitives/PrimitiveTypes.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/DrawSphereComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/SphereComponent.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/DrawSphereComponent.h>
#include <World/Primitives/TriggerBase.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/Primitives/TriggerSphere.generated.h>
#include <World/Primitives/TriggerCapsule.generated.h>
#include <World/Primitives/TriggerBase.h>
#include <World/Primitives/TriggerBox.h>
#include <World/Primitives/TriggerSphere.h>
#include <World/Primitives/TriggerCapsule.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <math.h>
#include <stdio.h>

// 컴포넌트 데이터 먼저 D2 시험이다(Docs/Design/EngineRuntime 24.3.9절): PrimitiveComponent·Shape
// 기본값, setter 검증(Mobility 무관), 충돌 profile, Shape 기하·bounds(UE TransformBy 대조), Trigger
// Actor, 리플렉션·저장 왕복.
using namespace rocks;
namespace world_primitive_component_tests_file {

namespace {

constexpr double Tolerance = 1.0e-4;

bool Near(double value, double expected) noexcept {
    const bool same = fabs(value - expected) <= Tolerance;
    if (!same) {
        printf("  value %.9g, expected %.9g\n", value, expected);
    }

    return same;
}

bool NearVector(const Vec3d& value, double x, double y, double z) noexcept {
    return Near(value.x, x) && Near(value.y, y) && Near(value.z, z);
}

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

template <class T>
T* Get(Borrow<T>& borrow) noexcept {
    auto pointer = borrow.Get();
    return pointer ? pointer.Value() : nullptr;
}

class EmptyActor final : public Actor {
    ROCKS_NATIVE_TYPE(EmptyActor, Actor, 0x2b7e91c4d05a3f68ull, 0x9c04f3a1e7b25d86ull)

public:
    explicit EmptyActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

struct Fixture {
    explicit Fixture(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<EmptyActor>();
        WorldDesc desc;
        desc.name = "Primitives";
        desc.context = {0x5052494dull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token || tokenCount == MaxTokens) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    // 빈 Actor(처음 부를 때 만든다)에 T를 붙인다.
    template <class T>
    ObjectHandle Add(ObjectHandle& actor) noexcept {
        if (actor.IsNull()) {
            auto spawned = world->SpawnActor<EmptyActor>();
            if (!spawned) {
                return {};
            }

            actor = spawned.Value();
        }

        auto added = world->AddComponent<T>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    static constexpr usize MaxTokens = 2;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    usize tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

// 24.3.6절: 보이기만 하는 구는 구의 크기·색을 그대로 받고, 충돌과 겹침 이벤트만 끈다(UE
// DrawSphereComponent.cpp:9–17). 구 자체의 기본값은 바뀌지 않는다.
TEST(Primitive_DrawSphereOnlyShows) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle drawn = fixture.Add<DrawSphereComponent>(actor);
    const ObjectHandle sphere = fixture.Add<SphereComponent>(actor);
    REQUIRE(!drawn.IsNull() && !sphere.IsNull());
    auto drawnChecked =
        world.With<DrawSphereComponent>(drawn, [](DrawSphereComponent& shape) noexcept {
            CHECK(shape.CollisionProfileName() == StringView("NoCollision"));
            CHECK(!shape.GeneratesOverlapEvents());
            CHECK(shape.IsHiddenInGame());
            CHECK(shape.UnscaledSphereRadius() == 32.0f);
            CHECK(shape.ShapeColor() == Color(255, 0, 0, 255));
            CHECK(shape.SetSphereRadius(500.0f));
            CHECK(shape.ScaledSphereRadius() == 500.0f);
        });
    CHECK(drawnChecked);
    auto sphereChecked = world.With<SphereComponent>(sphere, [](SphereComponent& shape) noexcept {
        CHECK(shape.CollisionProfileName() == StringView("OverlapAllDynamic"));
        CHECK(shape.GeneratesOverlapEvents());
    });
    CHECK(sphereChecked);
}

// 24.3.3·24.3.6절: Primitive·Shape 기본값(UE 생성자). 추상 타입은 만들 수 없다.
TEST(Primitive_DefaultsMatchUe) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle box = fixture.Add<BoxComponent>(actor);
    const ObjectHandle sphere = fixture.Add<SphereComponent>(actor);
    const ObjectHandle capsule = fixture.Add<CapsuleComponent>(actor);
    REQUIRE(!box.IsNull() && !sphere.IsNull() && !capsule.IsNull());

    auto boxChecked = world.With<BoxComponent>(box, [](BoxComponent& shape) noexcept {
        // PrimitiveComponent(UE PrimitiveComponent.cpp:331–439).
        CHECK(shape.MinDrawDistance() == 0.0f && shape.DesiredMaxDrawDistance() == 0.0f);
        CHECK(!shape.NeverDistanceCull() && shape.AllowsCullDistanceVolume());
        CHECK(!shape.CastsShadow());
        CHECK(shape.CastsStaticShadow() && shape.CastsContactShadow());
        CHECK(!shape.CastsFarShadow() && !shape.CastsInsetShadow() && !shape.CastsHiddenShadow());
        CHECK(!shape.CastsShadowAsTwoSided() && !shape.IsSelfShadowOnly());
        CHECK(!shape.CastsCinematicShadow());
        CHECK(!shape.CastsVolumetricTranslucentShadow());
        CHECK(shape.ReceivesMobileCsmShadows() &&
              !shape.UsesSingleSampleShadowFromStationaryLights());
        CHECK(shape.AffectsDynamicIndirectLighting() && shape.AffectsDistanceFieldLighting());
        CHECK(!shape.AffectsIndirectLightingWhileHidden() && !shape.IsEmissiveLightSource());
        CHECK(shape.ReceivesDecals() && shape.RendersInMainPass() && shape.RendersInDepthPass());
        CHECK(shape.IsVisibleInReflectionCaptures() && shape.IsVisibleInRealTimeSkyCaptures());
        CHECK(shape.IsVisibleInRayTracing());
        CHECK(!shape.IsVisibleInSceneCaptureOnly() && !shape.IsHiddenInSceneCapture());
        CHECK(!shape.IsOwnerNoSee() && !shape.IsOnlyOwnerSee() && !shape.IsHoldout());
        CHECK(!shape.TreatsAsBackgroundForOcclusion() && !shape.UsesAsOccluder());
        CHECK(!shape.RendersCustomDepth() && shape.CustomDepthStencilValue() == 0);
        CHECK(shape.CustomDepthStencilWriteMask() == RendererStencilMask::Default);
        CHECK(shape.TranslucencySortPriority() == 0 &&
              shape.TranslucencySortDistanceOffset() == 0.0f);
        CHECK(shape.LightingChannels() == LightingChannels{});
        CHECK(shape.BoundsScale() == 1.0f && shape.GeneratesOverlapEvents());
        CHECK(shape.CanCharacterStepUpOn() == CanBeCharacterBase::Yes);
        CHECK(shape.Mobility() == ComponentMobility::Movable);
        // ShapeComponent(UE ShapeComponent.cpp:45–67).
        CHECK(!shape.CastsDynamicShadow());
        CHECK(shape.IsHiddenInGame());
        CHECK(shape.CollisionProfileName() == StringView("OverlapAllDynamic"));
        CHECK(shape.ShapeColor() == Color(223, 149, 157, 255));
        CHECK(shape.LineThickness() == 0.0f && !shape.IsDynamicObstacle());
        CHECK(NearVector(shape.UnscaledBoxExtent(), 32.0, 32.0, 32.0));
    });
    CHECK(boxChecked);
    auto sphereChecked = world.With<SphereComponent>(sphere, [](SphereComponent& shape) noexcept {
        CHECK(shape.UnscaledSphereRadius() == 32.0f);
        CHECK(shape.ShapeColor() == Color(255, 0, 0, 255));
    });
    CHECK(sphereChecked);
    auto capsuleChecked =
        world.With<CapsuleComponent>(capsule, [](CapsuleComponent& shape) noexcept {
            CHECK(shape.UnscaledCapsuleRadius() == 22.0f);
            CHECK(shape.UnscaledCapsuleHalfHeight() == 44.0f);
            CHECK(shape.UnscaledCapsuleHalfHeightWithoutHemisphere() == 22.0f);
            CHECK(shape.ShapeColor() == Color(223, 149, 157, 255));
        });
    CHECK(capsuleChecked);

    CHECK(!world.AddComponent(actor, ObjectTypeIdOf<PrimitiveComponent>()));
    CHECK(!world.AddComponent(actor, ObjectTypeIdOf<ShapeComponent>()));
    CHECK(!world.SpawnActor(ObjectTypeIdOf<TriggerBase>()));
    REQUIRE(world.Shutdown());
}

// 24.3.5절: 값 검증과 값 유지, Mobility를 보지 않음(게임 World 초기화 뒤 Static에서도 된다).
TEST(Primitive_SettersValidateWithoutMobility) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle box = fixture.Add<BoxComponent>(actor);
    REQUIRE(!box.IsNull());
    const float nan = NAN;
    const float infinity = INFINITY;
    auto checked = world.With<BoxComponent>(box, [&](BoxComponent& shape) noexcept {
        shape.SetMobility(ComponentMobility::Static);
        // 게임 World 초기화 뒤 Static이다(이동은 거부된다 — 아래 setter는 그래도 된다).
        CHECK(ErrorOf(shape.SetRelativeLocation(Vec3d(1.0, 0.0, 0.0))) ==
              ErrorCode::InvalidArgument);
        // 거리.
        CHECK(ErrorOf(shape.SetMinDrawDistance(-1.0f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(shape.SetDesiredMaxDrawDistance(nan)) == ErrorCode::InvalidArgument);
        CHECK(shape.MinDrawDistance() == 0.0f && shape.DesiredMaxDrawDistance() == 0.0f);
        CHECK(shape.SetMinDrawDistance(100.0f) && shape.SetDesiredMaxDrawDistance(5000.0f));
        CHECK(shape.EffectiveMaxDrawDistance() == 5000.0f);
        shape.SetNeverDistanceCull(true);
        CHECK(shape.EffectiveMaxDrawDistance() == 0.0f);
        CHECK(shape.DesiredMaxDrawDistance() == 5000.0f);
        // stencil·enum.
        CHECK(ErrorOf(shape.SetCustomDepthStencilValue(256)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(shape.SetCustomDepthStencilValue(-1)) == ErrorCode::InvalidArgument);
        CHECK(shape.SetCustomDepthStencilValue(255) && shape.CustomDepthStencilValue() == 255);
        CHECK(ErrorOf(shape.SetCustomDepthStencilWriteMask(static_cast<RendererStencilMask>(10))) ==
              ErrorCode::InvalidArgument);
        CHECK(shape.SetCustomDepthStencilWriteMask(RendererStencilMask::Mask128));
        CHECK(ErrorOf(shape.SetCanCharacterStepUpOn(static_cast<CanBeCharacterBase>(3))) ==
              ErrorCode::InvalidArgument);
        CHECK(shape.CanCharacterStepUpOn() == CanBeCharacterBase::Yes);
        CHECK(shape.SetCanCharacterStepUpOn(CanBeCharacterBase::Owner));
        // 배율·정렬.
        CHECK(ErrorOf(shape.SetBoundsScale(0.0f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(shape.SetBoundsScale(-2.0f)) == ErrorCode::InvalidArgument);
        CHECK(shape.BoundsScale() == 1.0f);
        CHECK(shape.SetBoundsScale(2.5f) && shape.BoundsScale() == 2.5f);
        CHECK(ErrorOf(shape.SetTranslucencySortDistanceOffset(infinity)) ==
              ErrorCode::InvalidArgument);
        CHECK(shape.SetTranslucencySortDistanceOffset(-50.0f));
        CHECK(ErrorOf(shape.SetLineThickness(-1.0f)) == ErrorCode::InvalidArgument);
        CHECK(shape.SetLineThickness(2.0f) && shape.LineThickness() == 2.0f);
        // bool·채널 setter는 Static에서도 된다(UE는 Mobility를 보지 않는다).
        shape.SetCastShadow(true);
        shape.SetOwnerNoSee(true);
        shape.SetRenderCustomDepth(true);
        shape.SetGenerateOverlapEvents(false);
        LightingChannels channels;
        channels.channel1 = true;
        shape.SetLightingChannels(channels);
        CHECK(shape.CastsShadow() && shape.IsOwnerNoSee() && shape.RendersCustomDepth());
        CHECK(!shape.GeneratesOverlapEvents() && shape.LightingChannels() == channels);
        // Shape 크기도 Mobility를 보지 않는다.
        CHECK(shape.SetBoxExtent(Vec3d(10.0, 20.0, 30.0)));
        // 굽기 필드(Ignis 14.8.1절): lightmapType은 기본 Default, boost는 음수·비유한을 거부하고
        // 값을 그대로 둔다.
        CHECK(shape.LightmapType() == LightmapType::Default);
        shape.SetLightmapType(LightmapType::ForceVolumetric);
        CHECK(shape.LightmapType() == LightmapType::ForceVolumetric);
        CHECK(shape.ShadowCacheBehavior() == ShadowCacheBehavior::Auto);
        shape.SetShadowCacheBehavior(ShadowCacheBehavior::Rigid);
        CHECK(shape.ShadowCacheBehavior() == ShadowCacheBehavior::Rigid);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(shape.LightBakeSettings() == LightBakePrimitiveSettings{});
        LightBakePrimitiveSettings bake;
        bake.diffuseBoost = -0.5f;
        CHECK(ErrorOf(shape.SetLightBakeSettings(bake)) == ErrorCode::InvalidArgument);
        bake.diffuseBoost = 1.0f;
        bake.emissiveBoost = nan;
        CHECK(ErrorOf(shape.SetLightBakeSettings(bake)) == ErrorCode::InvalidArgument);
        bake.emissiveBoost = infinity;
        CHECK(ErrorOf(shape.SetLightBakeSettings(bake)) == ErrorCode::InvalidArgument);
        CHECK(shape.LightBakeSettings() == LightBakePrimitiveSettings{});
        bake.emissiveBoost = 0.0f;
        bake.diffuseBoost = 3.0f;
        bake.useTwoSidedLighting = true;
        CHECK(shape.SetLightBakeSettings(bake));
        CHECK(shape.LightBakeSettings() == bake);
#endif
    });
    CHECK(checked);
    REQUIRE(world.Shutdown());
}

// 24.3.11절: 머티리얼이 읽을 값 — 기본값과 실행 중 값, 상한과 비유한, 0으로 채움, 되돌리기.
TEST(Primitive_CustomPrimitiveData) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle box = fixture.Add<BoxComponent>(actor);
    REQUIRE(!box.IsNull());
    auto checked = world.With<BoxComponent>(box, [](BoxComponent& shape) noexcept {
        constexpr usize Limit = PrimitiveComponent::MaxCustomPrimitiveDataFloats;
        CHECK(shape.CustomPrimitiveData().IsEmpty() &&
              shape.DefaultCustomPrimitiveData().IsEmpty());
        // 앞의 빈 번호는 0이다.
        const float defaults[] = {1.0f, 2.0f};
        CHECK(shape.SetDefaultCustomPrimitiveData(2, Span<const float>(defaults, 2)));
        Span<const float> read = shape.CustomPrimitiveData();
        CHECK(read.Size() == 4 && read[0] == 0.0f && read[1] == 0.0f && read[2] == 1.0f &&
              read[3] == 2.0f);

        // 실행 중 값은 기본값에서 시작하고 기본값을 바꾸지 않는다.
        CHECK(shape.SetCustomPrimitiveDataFloat(3, 5.0f));
        read = shape.CustomPrimitiveData();
        CHECK(read.Size() == 4 && read[2] == 1.0f && read[3] == 5.0f);
        CHECK(shape.DefaultCustomPrimitiveData()[3] == 2.0f);
        shape.ResetCustomPrimitiveData();
        CHECK(shape.CustomPrimitiveData()[3] == 2.0f);

        // 상한과 비유한 값은 거부하고 값은 그대로다.
        const float two[] = {7.0f, 8.0f};
        const float bad[] = {7.0f, NAN};
        CHECK(ErrorOf(shape.SetCustomPrimitiveDataFloat(Limit, 1.0f)) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(shape.SetCustomPrimitiveData(Limit - 1, Span<const float>(two, 2))) ==
              ErrorCode::InvalidArgument);
        CHECK(ErrorOf(shape.SetCustomPrimitiveData(0, Span<const float>(bad, 2))) ==
              ErrorCode::InvalidArgument);
        CHECK(shape.CustomPrimitiveData().Size() == 4 && shape.CustomPrimitiveData()[0] == 0.0f);
        CHECK(shape.SetCustomPrimitiveData(Limit - 2, Span<const float>(two, 2)));
        CHECK(shape.CustomPrimitiveData().Size() == Limit &&
              shape.CustomPrimitiveData()[Limit - 1] == 8.0f);

        // 기본값을 고치면 실행 중 값을 버린다(UE와 같다). 빈 목록은 아무것도 하지 않는다.
        CHECK(shape.SetDefaultCustomPrimitiveData(0, Span<const float>(two, 1)));
        read = shape.CustomPrimitiveData();
        CHECK(read.Size() == 4 && read[0] == 7.0f && read[3] == 2.0f);
        CHECK(shape.SetCustomPrimitiveData(0, {}));
        CHECK(shape.CustomPrimitiveData().Size() == 4);

        // 같은 기본값을 다시 쓰면 실행 중 값은 그대로다.
        CHECK(shape.SetCustomPrimitiveDataFloat(1, 9.0f));
        CHECK(shape.SetDefaultCustomPrimitiveData(0, Span<const float>(two, 1)));
        CHECK(shape.CustomPrimitiveData()[1] == 9.0f);

        // 자기 값을 넘겨도 된다(배열이 자라며 옮겨 간다).
        CHECK(shape.SetDefaultCustomPrimitiveData(Limit - 4, shape.DefaultCustomPrimitiveData()));
        read = shape.CustomPrimitiveData();
        CHECK(read.Size() == Limit && read[0] == 7.0f && read[Limit - 4] == 7.0f &&
              read[Limit - 1] == 2.0f);
    });
    CHECK(checked);
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA

// 24.3.11절: 기본값은 Details의 길로 고친다. 편집과 실행 취소가 실행 중 값을 버리고 Render 다시
// 보내기를 미룬다.
TEST(Primitive_CustomPrimitiveDataEdit) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle box = fixture.Add<BoxComponent>(actor);
    REQUIRE(!box.IsNull());
    const auto prepare = [](BoxComponent& shape) noexcept {
        const float defaults[] = {1.0f, 2.0f};
        const auto set = shape.SetDefaultCustomPrimitiveData(0, Span<const float>(defaults, 2));
        return set ? shape.SetCustomPrimitiveDataFloat(0, 9.0f)
                   : Result<void>::Failure(set.Error());
    };
    REQUIRE(world.With<BoxComponent>(box, prepare));
    world.FlushDeferredEditEffects();
    const auto check = [&](float first, float second) noexcept {
        CHECK(world.With<BoxComponent>(box, [&](BoxComponent& shape) noexcept {
            const Span<const float> read = shape.CustomPrimitiveData();
            CHECK(read.Size() == 2 && read[0] == first && read[1] == second);
        }));
    };
    check(9.0f, 2.0f);

    auto type = fixture.types.Acquire(ObjectTypeIdOf<BoxComponent>());
    PropertyPathBuffer path;
    REQUIRE(type);
    REQUIRE(ParsePropertyPath(type.Value(), StringView("customPrimitiveData[1]"), path));
    const Guid field = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), box, field, before));
    FieldValue written(fixture.allocator);
    written.kind = ValueKind::Float32;
    written.float32 = 4.0f;
    const ObjectHandle objects[] = {box};
    REQUIRE(EditField(world.Objects(), world.Access(), objects, path.View(), written,
                      EditChangeKind::Committed, EditOrigin::User));
    CHECK(world.DeferredEditEffectCount() == 1);
    check(1.0f, 4.0f);
    world.FlushDeferredEditEffects();
    CHECK(world.DeferredEditEffectCount() == 0);

    REQUIRE(world.With<BoxComponent>(box, [](BoxComponent& shape) noexcept {
        return shape.SetCustomPrimitiveDataFloat(0, 9.0f);
    }));
    const Guid fields[] = {field};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget targets[] = {
        {box, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets, 1)));
    CHECK(world.DeferredEditEffectCount() == 1);
    check(1.0f, 2.0f);
    world.FlushDeferredEditEffects();
    REQUIRE(world.Shutdown());
}

#endif

// 24.3.4절: 충돌 profile 이름 — 클래스 기본, override, 기본과 같은 이름은 빈 값.
TEST(Primitive_CollisionProfileName) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle sphere = fixture.Add<SphereComponent>(actor);
    REQUIRE(!sphere.IsNull());
    auto checked = world.With<SphereComponent>(sphere, [](SphereComponent& shape) noexcept {
        CHECK(shape.DefaultCollisionProfileName() == StringView("OverlapAllDynamic"));
        CHECK(shape.CollisionProfileName() == StringView("OverlapAllDynamic"));
        CHECK(shape.SetCollisionProfileName(StringView("BlockAllDynamic")));
        CHECK(shape.CollisionProfileName() == StringView("BlockAllDynamic"));
        CHECK(shape.SetCollisionProfileName(StringView("BlockAllDynamic")));
        CHECK(shape.SetCollisionProfileName(StringView("OverlapAllDynamic")));
        CHECK(shape.CollisionProfileName() == StringView("OverlapAllDynamic"));
        // 클래스 기본과의 비교는 ASCII 대소문자를 무시한다(UE FName).
        CHECK(shape.SetCollisionProfileName(StringView("Custom")));
        CHECK(shape.SetCollisionProfileName(StringView("overlapalldynamic")));
        CHECK(shape.CollisionProfileName() == StringView("OverlapAllDynamic"));
        // 다른 이름은 철자 그대로 둔다.
        CHECK(shape.SetCollisionProfileName(StringView("blockall")));
        CHECK(shape.CollisionProfileName() == StringView("blockall"));
        // 빈 이름도 기본으로 돌아간다.
        CHECK(shape.SetCollisionProfileName(StringView("Custom")));
        CHECK(shape.SetCollisionProfileName(StringView()));
        CHECK(shape.CollisionProfileName() == StringView("OverlapAllDynamic"));
    });
    CHECK(checked);
    REQUIRE(world.Shutdown());
}

// 24.3.6절: Shape 크기 검증, scaled 값, bounds(UE TransformBy — 회전·비균일 scale 손계산).
TEST(Primitive_ShapeGeometryAndBounds) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle box = fixture.Add<BoxComponent>(actor);
    const ObjectHandle sphere = fixture.Add<SphereComponent>(actor);
    const ObjectHandle capsule = fixture.Add<CapsuleComponent>(actor);
    REQUIRE(!box.IsNull() && !sphere.IsNull() && !capsule.IsNull());
    const double sqrt3 = sqrt(3.0);

    auto boxChecked = world.With<BoxComponent>(box, [&](BoxComponent& shape) noexcept {
        CHECK(ErrorOf(shape.SetBoxExtent(Vec3d(-1.0, 1.0, 1.0))) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(shape.SetBoxExtent(Vec3d(1.0, NAN, 1.0))) == ErrorCode::InvalidArgument);
        CHECK(NearVector(shape.UnscaledBoxExtent(), 32.0, 32.0, 32.0));
        // 위치만: (100, 0, 0) 중심, extent 32, 반지름 32√3.
        CHECK(shape.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0)));
        ComponentBounds bounds = shape.Bounds();
        CHECK(NearVector(bounds.origin, 100.0, 0.0, 0.0));
        CHECK(NearVector(bounds.boxExtent, 32.0, 32.0, 32.0));
        CHECK(Near(bounds.sphereRadius, 32.0 * sqrt3));
        // yaw 45° + scale (2, 1, 1): 행0 = 2(cos45, sin45, 0), 행1 = (−sin45, cos45, 0), 행2 = +Z.
        // extent = 32(√2 + √½, √2 + √½, 1). 열 길이² = (2.5, 2.5, 1) → 반지름 = min(32√3·√2.5,
        // |extent|) = 32√3·√2.5(행 길이 최대 2를 쓰면 |extent|가 된다 — UE는 열 길이다).
        CHECK(shape.SetRelativeRotation(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion()));
        CHECK(shape.SetRelativeScale(Vec3d(2.0, 1.0, 1.0)));
        bounds = shape.Bounds();
        const double spread = 32.0 * (sqrt(2.0) + sqrt(0.5));
        CHECK(NearVector(bounds.origin, 100.0, 0.0, 0.0));
        CHECK(NearVector(bounds.boxExtent, spread, spread, 32.0));
        CHECK(Near(bounds.sphereRadius, 32.0 * sqrt3 * sqrt(2.5)));
        CHECK(NearVector(shape.ScaledBoxExtent(), 64.0, 32.0, 32.0));
        // 0 scale 축 + 회전(TRS로 분해되지 않는다): 월드 행렬로 계산해 회전을 잃지 않는다.
        // scale (1, 1, 0), yaw 45° → 행0 = (√½, √½, 0), 행1 = (−√½, √½, 0), 행2 = 0.
        CHECK(shape.SetRelativeScale(Vec3d(1.0, 1.0, 0.0)));
        bounds = shape.Bounds();
        CHECK(NearVector(bounds.boxExtent, 64.0 * sqrt(0.5), 64.0 * sqrt(0.5), 0.0));
        // 음수 scale은 그 축에 부호가 남는다(UE GetScale3D — 행렬 분해는 X에 둔다).
        CHECK(shape.SetRelativeRotation(Quatd::Identity()));
        CHECK(shape.SetRelativeScale(Vec3d(1.0, 1.0, -1.0)));
        CHECK(NearVector(shape.ScaledBoxExtent(), 32.0, 32.0, -32.0));
        // 크기만 바꿔도 bounds를 다시 계산한다(Transform 변경 없이).
        CHECK(shape.SetRelativeScale(Vec3d::One()));
        CHECK(NearVector(shape.Bounds().boxExtent, 32.0, 32.0, 32.0));
        CHECK(shape.SetBoxExtent(Vec3d(1.0, 2.0, 3.0)));
        bounds = shape.Bounds();
        CHECK(NearVector(bounds.boxExtent, 1.0, 2.0, 3.0));
        CHECK(Near(bounds.sphereRadius, sqrt(14.0)));
        // Shape는 boundsScale을 곱하지 않는다(UE와 같다).
        CHECK(shape.SetBoundsScale(3.0f));
        CHECK(NearVector(shape.Bounds().boxExtent, 1.0, 2.0, 3.0));
    });
    CHECK(boxChecked);

    auto sphereChecked = world.With<SphereComponent>(sphere, [&](SphereComponent& shape) noexcept {
        CHECK(ErrorOf(shape.SetSphereRadius(-1.0f)) == ErrorCode::InvalidArgument);
        CHECK(shape.UnscaledSphereRadius() == 32.0f);
        // 최소 축 scale(절댓값): (2, −3, 4) → 2.
        CHECK(shape.SetRelativeScale(Vec3d(2.0, -3.0, 4.0)));
        CHECK(Near(shape.ScaledSphereRadius(), 64.0));
        CHECK(shape.SetRelativeScale(Vec3d::One()));
        CHECK(Near(shape.Bounds().sphereRadius, 32.0));
        CHECK(shape.SetSphereRadius(10.0f));
        const ComponentBounds bounds = shape.Bounds();
        CHECK(NearVector(bounds.boxExtent, 10.0, 10.0, 10.0));
        CHECK(Near(bounds.sphereRadius, 10.0));
    });
    CHECK(sphereChecked);

    auto capsuleChecked =
        world.With<CapsuleComponent>(capsule, [&](CapsuleComponent& shape) noexcept {
            // 반 높이는 반지름 이상으로 올린다(UE SetCapsuleSize).
            CHECK(shape.SetCapsuleSize(30.0f, 10.0f));
            CHECK(shape.UnscaledCapsuleRadius() == 30.0f &&
                  shape.UnscaledCapsuleHalfHeight() == 30.0f);
            CHECK(shape.SetCapsuleHalfHeight(50.0f) && shape.UnscaledCapsuleHalfHeight() == 50.0f);
            CHECK(shape.SetCapsuleRadius(60.0f) && shape.UnscaledCapsuleHalfHeight() == 60.0f);
            CHECK(ErrorOf(shape.SetCapsuleSize(-1.0f, 10.0f)) == ErrorCode::InvalidArgument);
            CHECK(ErrorOf(shape.SetCapsuleSize(10.0f, INFINITY)) == ErrorCode::InvalidArgument);
            CHECK(shape.UnscaledCapsuleRadius() == 60.0f);
            CHECK(shape.SetCapsuleSize(22.0f, 44.0f));
            // scaled: 반지름 × min(x, y), 반 높이 × z.
            CHECK(shape.SetRelativeScale(Vec3d(2.0, 3.0, 4.0)));
            CHECK(Near(shape.ScaledCapsuleRadius(), 44.0));
            CHECK(Near(shape.ScaledCapsuleHalfHeight(), 176.0));
            CHECK(Near(shape.ScaledCapsuleHalfHeightWithoutHemisphere(), 132.0));
            // 음수 scale은 그 축에 남는다(UE: 반지름 min(x, y) 부호 그대로, 반 높이 × z).
            CHECK(shape.SetRelativeScale(Vec3d(1.0, 1.0, -1.0)));
            CHECK(Near(shape.ScaledCapsuleRadius(), 22.0));
            CHECK(Near(shape.ScaledCapsuleHalfHeight(), -44.0));
            // pitch 90°: 지역 Z가 월드 X 쪽으로 눕는다 → extent (44, 22, 22), 반지름 44.
            CHECK(shape.SetRelativeScale(Vec3d::One()));
            CHECK(shape.SetRelativeRotation(Rotator<double>(90.0, 0.0, 0.0).ToQuaternion()));
            ComponentBounds bounds = shape.Bounds();
            CHECK(NearVector(bounds.boxExtent, 44.0, 22.0, 22.0));
            CHECK(Near(bounds.sphereRadius, 44.0));
            CHECK(shape.SetRelativeRotation(Quatd::Identity()));
            CHECK(NearVector(shape.Bounds().boxExtent, 22.0, 22.0, 44.0));
            // 크기만 바꿔도 다시 계산한다.
            CHECK(shape.SetCapsuleSize(10.0f, 30.0f));
            bounds = shape.Bounds();
            CHECK(NearVector(bounds.boxExtent, 10.0, 10.0, 30.0));
            CHECK(Near(bounds.sphereRadius, 30.0));
        });
    CHECK(capsuleChecked);
    REQUIRE(world.Shutdown());
}

// TransformComponentBounds는 shear 행렬에도 UE 식 그대로다(행 벡터 규약).
TEST(Primitive_TransformComponentBoundsMatchesUeFormula) {
    ComponentBounds local;
    local.origin = Vec3d(1.0, 2.0, 3.0);
    local.boxExtent = Vec3d(1.0, 1.0, 1.0);
    local.sphereRadius = 2.0;
    const Mat4d matrix = Mat4d::FromRows(Vec4d(1.0, 1.0, 0.0, 0.0), Vec4d(0.0, 2.0, 0.0, 0.0),
                                         Vec4d(0.0, 0.0, 3.0, 0.0), Vec4d(10.0, 0.0, 0.0, 1.0));
    const ComponentBounds world = TransformComponentBounds(local, matrix);
    // 중심 = 1·행0 + 2·행1 + 3·행2 + 행3 = (11, 5, 9).
    CHECK(NearVector(world.origin, 11.0, 5.0, 9.0));
    // extent = |행0| + |행1| + |행2| = (1, 3, 3).
    CHECK(NearVector(world.boxExtent, 1.0, 3.0, 3.0));
    // 열 길이² = (1, 5, 9) → 3 × 2 = 6, |extent| = √19 → √19(여기서는 |extent| 쪽이 작다 — 열·행
    // 구분은 Primitive_ShapeGeometryAndBounds의 yaw 45° 경우가 본다).
    CHECK(Near(world.sphereRadius, sqrt(19.0)));
}

// 24.3.7절: Trigger Actor root·크기·색·profile, 가시성·Mobility, root 재사용·거부.
TEST(Primitive_TriggerActors) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto box = world.SpawnActor<TriggerBox>();
    auto sphere = world.SpawnActor<TriggerSphere>();
    auto capsule = world.SpawnActor<TriggerCapsule>();
    REQUIRE(box && sphere && capsule);
    for (ObjectHandle actor : {box.Value(), sphere.Value(), capsule.Value()}) {
        auto checked =
            world.With<ShapeComponent>(fixture.RootOf(actor), [](ShapeComponent& shape) noexcept {
                CHECK(shape.ShapeColor() == TriggerBase::TriggerShapeColor);
                CHECK(shape.CollisionProfileName() == StringView("Trigger"));
                CHECK(shape.IsHiddenInGame());
                CHECK(shape.Mobility() == ComponentMobility::Movable);
            });
        CHECK(checked);
        auto handle = world.With<TriggerBase>(actor, [](TriggerBase& trigger) noexcept {
            return trigger.CollisionComponentHandle() == trigger.RootComponent();
        });
        CHECK(handle && handle.Value());
    }

    CHECK(world.With<BoxComponent>(fixture.RootOf(box.Value()), [](BoxComponent& shape) noexcept {
        CHECK(NearVector(shape.UnscaledBoxExtent(), 40.0, 40.0, 40.0));
    }));
    CHECK(world.With<SphereComponent>(
        fixture.RootOf(sphere.Value()),
        [](SphereComponent& shape) noexcept { CHECK(shape.UnscaledSphereRadius() == 40.0f); }));
    CHECK(world.With<CapsuleComponent>(fixture.RootOf(capsule.Value()),
                                       [](CapsuleComponent& shape) noexcept {
                                           CHECK(shape.UnscaledCapsuleRadius() == 40.0f);
                                           CHECK(shape.UnscaledCapsuleHalfHeight() == 80.0f);
                                       }));

    // 선언 root(Docs/Design/Prefab 10.7절)는 SpawnActorDeferred부터 기본 크기로 있다. root를 다른
    // 컴포넌트로 바꿔도 shape 컴포넌트는 선언 필드 그대로다.
    auto deferred = world.SpawnActorDeferred<TriggerBox>();
    REQUIRE(deferred);
    const ObjectHandle declared = fixture.RootOf(deferred.Value());
    CHECK(world.With<BoxComponent>(declared, [](BoxComponent& shape) noexcept {
        CHECK(shape.UnscaledBoxExtent().x == 40.0);
    }));
    auto other = world.AddComponent<SphereComponent>(deferred.Value());
    REQUIRE(other);
    REQUIRE(world.With<Actor>(deferred.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(other.Value());
    }));
    REQUIRE(world.FinishSpawning(deferred.Value()));
    CHECK(fixture.RootOf(deferred.Value()) == other.Value());
    auto shapeHandle = world.With<TriggerBase>(deferred.Value(), [](TriggerBase& value) noexcept {
        return value.CollisionComponentHandle();
    });
    CHECK(shapeHandle && shapeHandle.Value() == declared);
    REQUIRE(world.Shutdown());
}

// Docs/Design/VirtualTexture 8.1절: 가상 텍스처 필드의 기본값, 범위 검사, 목록의 복사와 상한.
TEST(Primitive_VirtualTextureSettings) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle box = fixture.Add<BoxComponent>(actor);
    REQUIRE(!box.IsNull());
    SystemAllocator allocator;
    Array<SoftObjectRef<Object>> textures(allocator);
    for (uint64 index = 0; index <= PrimitiveComponent::MaxVirtualTextures; ++index) {
        SoftObjectRef<Object> texture(allocator);
        REQUIRE(texture.TryAssign(AssetId{Guid{0x5654, index}}, StringView()));
        REQUIRE(textures.TryPushBack(Move(texture)));
    }

    auto checked = world.With<BoxComponent>(box, [&](BoxComponent& shape) noexcept {
        CHECK(shape.VirtualTextures().IsEmpty());
        CHECK(shape.VirtualTextureLodBias() == 0 && shape.VirtualTextureCullMips() == 0 &&
              shape.VirtualTextureMinCoverage() == 0);
        CHECK(shape.VirtualTextureMainPass() == VirtualTextureMainPass::FromVirtualTexture);

        // 상한을 넘으면 그대로다.
        CHECK(shape.SetVirtualTextures(textures.View().Left(2)));
        CHECK(ErrorOf(shape.SetVirtualTextures(textures.View())) == ErrorCode::InvalidArgument);
        REQUIRE(shape.VirtualTextures().Size() == 2);
        CHECK(shape.VirtualTextures()[1] == textures[1]);
        CHECK(
            shape.SetVirtualTextures(textures.View().Left(PrimitiveComponent::MaxVirtualTextures)));
        CHECK(shape.VirtualTextures().Size() == PrimitiveComponent::MaxVirtualTextures);
        CHECK(shape.SetVirtualTextures(Span<const SoftObjectRef<Object>>()));
        CHECK(shape.VirtualTextures().IsEmpty());

        CHECK(ErrorOf(shape.SetVirtualTextureLodBias(-8)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(shape.SetVirtualTextureLodBias(9)) == ErrorCode::InvalidArgument);
        CHECK(shape.SetVirtualTextureLodBias(-7) && shape.VirtualTextureLodBias() == -7);
        CHECK(shape.SetVirtualTextureLodBias(8) && shape.VirtualTextureLodBias() == 8);
        CHECK(ErrorOf(shape.SetVirtualTextureCullMips(-1)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(shape.SetVirtualTextureCullMips(8)) == ErrorCode::InvalidArgument);
        CHECK(shape.SetVirtualTextureCullMips(7) && shape.VirtualTextureCullMips() == 7);
        CHECK(ErrorOf(shape.SetVirtualTextureMinCoverage(-1)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(shape.SetVirtualTextureMinCoverage(8)) == ErrorCode::InvalidArgument);
        CHECK(shape.SetVirtualTextureMinCoverage(7) && shape.VirtualTextureMinCoverage() == 7);
        CHECK(ErrorOf(shape.SetVirtualTextureMainPass(static_cast<VirtualTextureMainPass>(3))) ==
              ErrorCode::InvalidArgument);
        CHECK(shape.SetVirtualTextureMainPass(VirtualTextureMainPass::Always));
        CHECK(shape.VirtualTextureMainPass() == VirtualTextureMainPass::Always);
    });
    CHECK(checked);
}

// 24.3.9절 6: 리플렉션 형태와 Level 그래프 저장 왕복(profile 문자열·enum·Vec3d·Color).
TEST(Primitive_ReflectionAndSaveRoundTrip) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered);
    struct Expected {
        TypeId id;
        TypeId base;
        usize fields;
        bool abstract;
    };

    // 필드 수는 상속분을 포함한다(SceneComponent 17 — 물리 볼륨 35.14절·transformUpdated 사건
    // CM16a2a 포함, Actor 14 — 막힌 자리의 Spawn 충돌 PH16·Actor 표지 셋 WorldSettings 3.4.1절·영속
    // Entity ID·태그 ER 31.4절·물리 이벤트 PH4e 포함). Primitive가 53(bodySettings 포함 — CD2, 물리
    // 이벤트 PH4e·PH5d, returnMaterialOnMove PH7b3, traceComplexOnMove, multiBodyOverlap PH9c),
    // 68(내비 관여 canEverAffectNavigation — Navigation 4.6절 NV2a 포함),
    // 69(alwaysCreatePhysicsState — PhysicsModule 9.9.10절), 71(접촉 쌍 시작·끝 —
    // PhysicsModule 5.4.1절 PH10), 간접광 플래그
    // 둘(affectIndirectLightingWhileHidden·emissiveLightSource), 복제 마커
    // 둘(replicated·replicateTransform), customPrimitiveData(24.3.11절),
    // selectable·fillCollisionUnderneathForNavigation·visibleInRayTracing·navigationGeometryExport
    // 넷, 가상 텍스처 다섯(Docs/Design/VirtualTexture 8.1절), shadowCacheBehavior(VirtualShadows
    // VS8b), Shape가 4(동적 장애물 area — Navigation NV3c 포함), Box·Sphere 가 1, Capsule이 2를
    // 더한다. Trigger Actor는 선언 root 1이다(Prefab 10.7절). 에디터 데이터 빌드는 Actor에 편집
    // 전용 필드가 일곱 더 있다(label — LevelPackage 6.1절, runtimeGrid·spatiallyLoaded·worldLayers
    // — WorldStreaming 2.3절). HLOD 값 둘(includeInHlod·hlodLayer — Hlod 2.3절)도 편집 전용이다.
    constexpr usize ActorEditorFields = ROCKS_WITH_EDITOR_DATA ? 7 : 0;
    // Primitive 굽기 필드(Docs/Design/Ignis 14.8.1절 IG3a): lightmapType 하나와 에디터 데이터
    // 빌드의 EditorOnly lightBakeSettings.
    // 에디터 데이터 빌드의 HLOD 값 둘(includeInHlod·hlodBatching — Hlod 2.3절)도 여기서 센다.
    constexpr usize PrimitiveBakeFields = 1 + (ROCKS_WITH_EDITOR_DATA ? 3 : 0);
    // Component는 에디터 데이터 빌드에 편집 전용 componentLabel 필드가 하나 더 있다
    // (Docs/Design/RocksStrata/47-ComponentTree.ko.md).
    constexpr usize ComponentEditorFields = ROCKS_WITH_EDITOR_DATA ? 1 : 0;
    const Expected expected[] = {
        {ObjectTypeIdOf<PrimitiveComponent>(), ObjectTypeIdOf<SceneComponent>(),
         91 + PrimitiveBakeFields + ComponentEditorFields, true},
        {ObjectTypeIdOf<ShapeComponent>(), ObjectTypeIdOf<PrimitiveComponent>(),
         95 + PrimitiveBakeFields + ComponentEditorFields, true},
        {ObjectTypeIdOf<BoxComponent>(), ObjectTypeIdOf<ShapeComponent>(),
         96 + PrimitiveBakeFields + ComponentEditorFields, false},
        {ObjectTypeIdOf<SphereComponent>(), ObjectTypeIdOf<ShapeComponent>(),
         96 + PrimitiveBakeFields + ComponentEditorFields, false},
        {ObjectTypeIdOf<DrawSphereComponent>(), ObjectTypeIdOf<SphereComponent>(),
         96 + PrimitiveBakeFields + ComponentEditorFields, false},
        {ObjectTypeIdOf<CapsuleComponent>(), ObjectTypeIdOf<ShapeComponent>(),
         97 + PrimitiveBakeFields + ComponentEditorFields, false},
        {ObjectTypeIdOf<TriggerBase>(), ObjectTypeIdOf<Actor>(), 21 + ActorEditorFields, true},
        {ObjectTypeIdOf<TriggerBox>(), ObjectTypeIdOf<TriggerBase>(), 22 + ActorEditorFields,
         false},
        {ObjectTypeIdOf<TriggerSphere>(), ObjectTypeIdOf<TriggerBase>(), 22 + ActorEditorFields,
         false},
        {ObjectTypeIdOf<TriggerCapsule>(), ObjectTypeIdOf<TriggerBase>(), 22 + ActorEditorFields,
         false},
    };
    for (const Expected& entry : expected) {
        auto lease = fixture.types.Acquire(entry.id);
        REQUIRE(lease);
        const TypeSchema& schema = lease.Value().Schema();
        CHECK(HasFlag(schema.flags, TypeFlags::WorldOnly));
        CHECK(HasFlag(schema.flags, TypeFlags::Abstract) == entry.abstract);
        CHECK(schema.baseType == entry.base);
        CHECK(schema.fields.Size() == entry.fields);
    }

    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto level = world.CreateLevel("Zones");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    auto zone = world.SpawnActor<TriggerBox>(params);
    REQUIRE(zone);
    auto edited =
        world.With<BoxComponent>(fixture.RootOf(zone.Value()), [](BoxComponent& shape) noexcept {
            shape.SetCastShadow(true);
            shape.SetShapeColor(Color(1, 2, 3, 4));
            if (auto set = shape.SetCustomDepthStencilWriteMask(RendererStencilMask::Mask8); !set) {
                return set;
            }

            if (auto set = shape.SetCanCharacterStepUpOn(CanBeCharacterBase::No); !set) {
                return set;
            }

            if (auto set = shape.SetDesiredMaxDrawDistance(1234.0f); !set) {
                return set;
            }

            // 저장하는 것은 기본값이고, 실행 중 값은 저장하지 않는다(24.3.11절).
            const float defaults[] = {0.25f, 0.5f};
            if (auto set = shape.SetDefaultCustomPrimitiveData(1, Span<const float>(defaults, 2));
                !set) {
                return set;
            }

            if (auto set = shape.SetCustomPrimitiveDataFloat(0, 9.0f); !set) {
                return set;
            }

            // 굽기 필드 저장 왕복(Ignis 14.8.1절).
            shape.SetLightmapType(LightmapType::ForceSurface);
            shape.SetShadowCacheBehavior(ShadowCacheBehavior::Static);
#if ROCKS_WITH_EDITOR_DATA
            LightBakePrimitiveSettings bake;
            bake.shadowIndirectOnly = true;
            bake.useEmissiveForStaticLighting = true;
            bake.emissiveBoost = 2.5f;
            if (auto set = shape.SetLightBakeSettings(bake); !set) {
                return set;
            }
#endif

            return shape.SetBoxExtent(Vec3d(5.0, 6.0, 7.0));
        });
    REQUIRE(edited);
    // 기본 profile(빈 이름)을 따르는 Shape도 저장한다.
    auto defaulted = world.SpawnActor<Actor>(params);
    REQUIRE(defaulted);
    auto defaultSphere = world.AddComponent<SphereComponent>(defaulted.Value());
    REQUIRE(defaultSphere);
    REQUIRE(world.With<Actor>(defaulted.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(defaultSphere.Value());
    }));
    // 사용자 지정 충돌 값을 가진 Shape도 저장한다(저장하려면 리플렉션 Actor여야 한다).
    auto plain = world.SpawnActor<Actor>(params);
    REQUIRE(plain);
    auto plainSphere = world.AddComponent<SphereComponent>(plain.Value());
    REQUIRE(plainSphere);
    REQUIRE(world.With<Actor>(plain.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(plainSphere.Value());
    }));
    // bodySettings 저장 왕복(CD2): "Custom"으로 바꾸는 setter로 사용자 지정 칸을 채운다.
    REQUIRE(world.With<SphereComponent>(plainSphere.Value(), [](SphereComponent& shape) noexcept {
        if (auto set = shape.SetCollisionObjectType(CollisionChannel::Pawn); !set) {
            return set;
        }

        if (auto set = shape.SetCollisionEnabled(CollisionEnabled::QueryOnly); !set) {
            return set;
        }

        return shape.SetCollisionResponseToChannel(CollisionChannel::Camera,
                                                   CollisionResponse::Ignore);
    }));

    Array<uint8> saved(fixture.allocator);
    {
        auto bytes =
            SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), level.Value());
        REQUIRE(bytes);
        saved = Move(bytes.Value());
    }

    {
        ObjectRegistry loaded(fixture.allocator, fixture.types, {0x5a4f4e45ull, 2});
        const auto access = loaded.OwnerAccess();
        auto root = LoadObjectGraph(fixture.allocator, loaded, fixture.types, access, saved.View());
        REQUIRE(root);
        ObjectHandle loadedZone;
        ObjectHandle loadedPlain;
        ObjectHandle loadedDefault;
        {
            auto borrowed = loaded.Resolve<Level>(access, root.Value().Handle());
            REQUIRE(borrowed);
            Level* pointer = Get(borrowed.Value());
            // 편집 World Level이라 WorldSettings가 함께 온다.
            REQUIRE(pointer != nullptr && pointer->Actors().Size() == 4);
            // Level actors 순서는 보장하지 않는다(7.2절) — 타입과 profile 이름으로 고른다.
            for (usize index = 0; index < 4; ++index) {
                const ObjectHandle candidate = pointer->Actors()[index];
                if (loaded.Resolve<WorldSettings>(access, candidate)) {
                    continue;
                }

                if (loaded.Resolve<TriggerBox>(access, candidate)) {
                    loadedZone = candidate;
                    continue;
                }

                auto actor = loaded.Resolve<Actor>(access, candidate);
                Actor* actorPointer = actor ? Get(actor.Value()) : nullptr;
                REQUIRE(actorPointer != nullptr);
                auto sphereBorrow =
                    loaded.Resolve<SphereComponent>(access, actorPointer->RootComponent());
                REQUIRE(sphereBorrow);
                SphereComponent* sphereShape = Get(sphereBorrow.Value());
                REQUIRE(sphereShape != nullptr);
                if (sphereShape->CollisionProfileName() == CustomCollisionProfileName) {
                    loadedPlain = candidate;
                } else {
                    loadedDefault = candidate;
                    CHECK(sphereShape->CollisionProfileName() == StringView("OverlapAllDynamic"));
                }
            }
        }

        REQUIRE(!loadedZone.IsNull() && !loadedPlain.IsNull() && !loadedDefault.IsNull());
        {
            auto actor = loaded.Resolve<Actor>(access, loadedPlain);
            REQUIRE(actor);
            Actor* pointer = Get(actor.Value());
            REQUIRE(pointer != nullptr);
            auto sphereBorrow = loaded.Resolve<SphereComponent>(access, pointer->RootComponent());
            REQUIRE(sphereBorrow);
            SphereComponent* sphereShape = Get(sphereBorrow.Value());
            REQUIRE(sphereShape != nullptr);
            CHECK(sphereShape->CollisionProfileName() == CustomCollisionProfileName);
            const BodySettings& body = sphereShape->GetBodySettings();
            CHECK(body.objectType == CollisionChannel::Pawn);
            CHECK(body.collisionEnabled == CollisionEnabled::QueryOnly);
            REQUIRE(body.customResponses.Size() == 1);
            CHECK(body.customResponses[0].channel.View() == StringView("Camera"));
            CHECK(body.customResponses[0].response == CollisionResponse::Ignore);
            CHECK(!body.simulatePhysics && body.enableGravity);
            // 그래프로 로드한 객체는 World 장부 밖이다: 해석·Custom setter는 InvalidArgument, 이름
            // setter는 이름만 바꾸고 body는 그대로다.
            CHECK(sphereShape->TryResolveCollision().Error() == ErrorCode::InvalidArgument);
            CHECK(sphereShape->SetCollisionObjectType(CollisionChannel::Vehicle).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(sphereShape->SetCollisionProfileName("BlockAll"));
            CHECK(sphereShape->CollisionProfileName() == StringView("BlockAll"));
            CHECK(body.objectType == CollisionChannel::Pawn);
        }

        ObjectHandle loadedShape;
        {
            auto borrowed = loaded.Resolve<TriggerBox>(access, loadedZone);
            REQUIRE(borrowed);
            TriggerBox* pointer = Get(borrowed.Value());
            REQUIRE(pointer != nullptr && pointer->Components().Size() == 1);
            loadedShape = pointer->RootComponent();
        }

        auto borrowed = loaded.Resolve<BoxComponent>(access, loadedShape);
        REQUIRE(borrowed);
        BoxComponent* shape = Get(borrowed.Value());
        REQUIRE(shape != nullptr);
        CHECK(shape->CastsShadow());
        CHECK(shape->ShapeColor() == Color(1, 2, 3, 4));
        CHECK(shape->CustomDepthStencilWriteMask() == RendererStencilMask::Mask8);
        CHECK(shape->CanCharacterStepUpOn() == CanBeCharacterBase::No);
        CHECK(shape->DesiredMaxDrawDistance() == 1234.0f);
        // 실행 중에 정한 0번의 값은 저장되지 않는다.
        const Span<const float> data = shape->DefaultCustomPrimitiveData();
        CHECK(data.Size() == 3 && data[0] == 0.0f && data[1] == 0.25f && data[2] == 0.5f);
        CHECK(shape->CustomPrimitiveData().Size() == 3 && shape->CustomPrimitiveData()[0] == 0.0f);
        CHECK(shape->LightmapType() == LightmapType::ForceSurface);
        CHECK(shape->ShadowCacheBehavior() == ShadowCacheBehavior::Static);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(shape->LightBakeSettings().shadowIndirectOnly);
        CHECK(shape->LightBakeSettings().useEmissiveForStaticLighting);
        CHECK(shape->LightBakeSettings().emissiveBoost == 2.5f);
        CHECK(!shape->LightBakeSettings().useTwoSidedLighting);
#endif
        CHECK(NearVector(shape->UnscaledBoxExtent(), 5.0, 6.0, 7.0));
        CHECK(shape->CollisionProfileName() == StringView("Trigger"));
        CHECK(shape->IsHiddenInGame());
    }

    REQUIRE(world.Shutdown());
}

} // namespace world_primitive_component_tests_file
