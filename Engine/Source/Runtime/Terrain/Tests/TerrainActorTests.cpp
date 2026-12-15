// 지형 Actor·component 시험이다(Docs/Design/Terrain 2.2절 TN2b 세부·10장 TN2b1): 클래스 계층과 필드
// 기본값(UE 대조), component 등록 순서와 거부(주인이 아님·크기 다름), 상대 위치 맞춤과 Warning,
// 주인 렌더 값 → component(등록 때·편집 뒤·undo 뒤), 저장 왕복, 편집 원천 수명.
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainModule.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

namespace rocks::test::terrain_actor_tests_file {

namespace {

constexpr uint64 TerrainActorContextHigh = 0x5445524143544f52ull;
constexpr uint64 TerrainActorLoadedContextHigh = 0x544552414c4f4144ull;
// 지형 quad 하나(component 크기 63)다.
constexpr int32 TerrainActorComponentQuads = 63;

// 지형 로그(category "Terrain")의 Warning·Error 수를 센다.
class TerrainActorLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != StringView("Terrain")) {
            return Result<void>::Success();
        }

        if (event.level == LogLevel::Warning) {
            ++warnings;
        } else if (event.level == LogLevel::Error) {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 errors = 0;
};

// 시험 동안 Manual LogSystem에 counter를 붙여 전역 대상으로 설치한다.
struct TerrainActorLogs {
    TerrainActorLogs() noexcept
        : logs(allocator, MakeConfig()), installed(StartedLogs(logs, counter)) {
    }

    static LogSystem& StartedLogs(LogSystem& system, TerrainActorLogCounter& sink) noexcept {
        if (!system.Start() || !system.AddSink(sink)) {
            platform::Fatal("Manual log system did not start");
        }

        return system;
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return counter.errors;
    }

    SystemAllocator allocator;
    TerrainActorLogCounter counter;
    LogSystem logs;
    LogInstallScope installed;
};

// World·Terrain 타입과 이름 pool을 갖춘 편집 World다.
struct TerrainActorWorld {
    TerrainActorWorld() noexcept : types(allocator), modules(types, allocator), names(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterTerrainTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "TerrainActors";
        desc.context = {TerrainActorContextHigh, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~TerrainActorWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    bool Ready() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    Name Intern(const char* text) noexcept {
        auto made = names.TryIntern(text);
        return made ? made.Value() : Name{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    bool registered = false;
    UniquePtr<World> world;
};

ObjectHandle TerrainActorRoot(World& world, ObjectHandle proxy) noexcept {
    auto root = world.With<TerrainProxy>(
        proxy, [](TerrainProxy& value) noexcept { return value.SceneRootHandle(); });
    return root ? root.Value() : ObjectHandle{};
}

// component의 sectionBase와 상대 transform을 정하고 주인 root에 붙인다(등록 전 설정).
Result<void> TerrainActorPlace(World& world, ObjectHandle component, ObjectHandle root,
                               IntVec2 sectionBase, const Transform& relative) noexcept {
    return world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        value.sectionBase = sectionBase;
        if (auto moved = value.SetRelativeTransform(relative); !moved) {
            return moved;
        }

        return value.AttachTo(root);
    });
}

Transform TerrainActorAt(double x, double y) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, 0.0), Vec3d::One());
}

bool TerrainActorRegistered(World& world, ObjectHandle component) noexcept {
    auto registered = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.IsRegistered(); });
    return registered && registered.Value();
}

Result<Transform> TerrainActorRelative(World& world, ObjectHandle component) noexcept {
    return world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.RelativeTransform(); });
}

bool TerrainActorSameTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

Result<Array<ObjectHandle>> TerrainActorComponents(World& world, ObjectHandle proxy) noexcept {
    Array<ObjectHandle> out(TerrainAllocator());
    auto collected = world.With<TerrainProxy>(
        proxy, [&](TerrainProxy& value) noexcept { return value.TerrainComponents(out); });
    if (!collected) {
        return Result<Array<ObjectHandle>>::Failure(collected.Error());
    }

    return Result<Array<ObjectHandle>>::Success(Move(out));
}

// 파괴 요청한 객체를 회수할 때까지 수집한다(진행 중 표시는 취소하고 남은 단계를 끝낸 뒤 돈다).
bool TerrainActorCollect(World& world) noexcept {
    ObjectRegistry& objects = world.Objects();
    if (objects.CollectionPhase() == GcPhase::Marking &&
        !objects.CancelCollection(world.Access())) {
        return false;
    }

    for (uint32 attempt = 0; attempt < 64 && objects.CollectionPhase() != GcPhase::Idle;
         ++attempt) {
        if (!objects.StepCollection(world.Access(), GcBudget{1u << 20, 0})) {
            return false;
        }
    }

    for (uint32 attempt = 0; attempt < 8; ++attempt) {
        auto collected = objects.Collect(world.Access());
        if (!collected) {
            return false;
        }

        if (collected.Value().reclaimed == 0) {
            return true;
        }
    }

    return false;
}

template <class T>
T* TerrainActorGet(Borrow<T>& borrow) noexcept {
    auto pointer = borrow.Get();
    return pointer ? pointer.Value() : nullptr;
}

#if ROCKS_WITH_EDITOR_DATA
// 주인 렌더 값과 component의 같은 값이 모두 같은지다.
bool TerrainActorRenderMatches(const TerrainSharedRenderSettings& settings,
                               const TerrainComponent& component) noexcept {
    return component.CastsShadow() == settings.castShadow &&
           component.CastsDynamicShadow() == settings.castDynamicShadow &&
           component.CastsContactShadow() == settings.castContactShadow &&
           component.CastsFarShadow() == settings.castFarShadow &&
           component.CastsHiddenShadow() == settings.castHiddenShadow &&
           component.CastsShadowAsTwoSided() == settings.castShadowAsTwoSided &&
           component.LightingChannels() == settings.lightingChannels &&
           component.RendersCustomDepth() == settings.renderCustomDepth &&
           component.CustomDepthStencilWriteMask() == settings.customDepthStencilWriteMask &&
           component.CustomDepthStencilValue() == settings.customDepthStencilValue &&
           component.DesiredMaxDrawDistance() == settings.maxDrawDistance;
}

Result<bool> TerrainActorComponentMatchesOwner(World& world, ObjectHandle proxy,
                                               ObjectHandle component) noexcept {
    auto settings = world.With<TerrainProxy>(
        proxy, [](TerrainProxy& value) noexcept { return value.SharedRenderSettings(); });
    if (!settings) {
        return Result<bool>::Failure(settings.Error());
    }

    return world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        return TerrainActorRenderMatches(settings.Value(), value);
    });
}
#endif

} // namespace

// 클래스 계층(TerrainProxy 추상 Actor, Terrain·TerrainRegion 파생, TerrainComponent는 Primitive)과
// 필드 기본값이 UE와 같다(LandscapeProxy.cpp 생성자·LandscapeComponent.cpp 생성자 — 2.5절 표).
// 선언 root는 Actor root다.
TEST(Terrain_ActorClassesAndDefaultsMatchUe) {
    TerrainActorWorld fixture;
    REQUIRE(fixture.Ready());
    struct Expected {
        TypeId id;
        TypeId base;
        bool abstract;
    };

    const Expected expected[] = {
        {ObjectTypeIdOf<TerrainProxy>(), ObjectTypeIdOf<Actor>(), true},
        {ObjectTypeIdOf<Terrain>(), ObjectTypeIdOf<TerrainProxy>(), false},
        {ObjectTypeIdOf<TerrainRegion>(), ObjectTypeIdOf<TerrainProxy>(), false},
        {ObjectTypeIdOf<TerrainComponent>(), ObjectTypeIdOf<PrimitiveComponent>(), false},
    };
    for (const Expected& entry : expected) {
        auto lease = fixture.types.Acquire(entry.id);
        REQUIRE(lease);
        const TypeSchema& schema = lease.Value().Schema();
        CHECK(HasFlag(schema.flags, TypeFlags::WorldOnly));
        CHECK(HasFlag(schema.flags, TypeFlags::Abstract) == entry.abstract);
        CHECK(schema.baseType == entry.base);
    }

    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    CHECK(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        CHECK(proxy.terrainGuid == Guid{});
        CHECK(proxy.sectionBase == IntVec2{});
        CHECK(proxy.componentSizeQuads == 63 && proxy.subsectionSizeQuads == 63 &&
              proxy.numSubsections == 1);
        CHECK(proxy.maxLodLevel == -1);
        CHECK(proxy.lod0ScreenSize == 0.5f);
        CHECK(proxy.lod0DistributionSetting == 1.25f);
        CHECK(proxy.lodDistributionSetting == 3.0f);
        CHECK(proxy.lodGroupKey == 0u);
        CHECK(proxy.lodBlendRange == 0.1f);
        CHECK(proxy.targetLayers.IsEmpty());
        CHECK(proxy.castShadow && proxy.castDynamicShadow && proxy.castContactShadow &&
              proxy.castFarShadow);
        CHECK(!proxy.castHiddenShadow && !proxy.castShadowAsTwoSided);
        CHECK(proxy.lightingChannels == LightingChannels{});
        CHECK(!proxy.renderCustomDepth);
        CHECK(proxy.customDepthStencilWriteMask == RendererStencilMask::Default);
        CHECK(proxy.customDepthStencilValue == 0);
        CHECK(proxy.maxDrawDistance == 0.0f);
        CHECK(proxy.negativeZBoundsExtension == 0.0f && proxy.positiveZBoundsExtension == 0.0f);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(proxy.maxPaintedLayersPerComponent == 0);
#endif
        CHECK(!proxy.SceneRootHandle().IsNull());
    }));
    auto actorRoot = world.With<Actor>(terrain.Value(),
                                       [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(actorRoot);
    CHECK(actorRoot.Value() == TerrainActorRoot(world, terrain.Value()));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(world.With<Terrain>(terrain.Value(),
                              [](Terrain& value) noexcept { CHECK(value.editLayers.IsEmpty()); }));
#endif

    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(component);
    CHECK(world.With<TerrainComponent>(component.Value(), [](TerrainComponent& value) noexcept {
        CHECK(value.sectionBase == IntVec2{});
        CHECK(value.componentSizeQuads == 63 && value.subsectionSizeQuads == 63 &&
              value.numSubsections == 1);
        CHECK(value.weightmapLayerAllocations.IsEmpty());
        CHECK(value.mipToMipMaxDeltas.IsEmpty());
        CHECK(value.forcedLod == -1 && value.lodBias == 0);
        CHECK(value.negativeZBoundsExtension == 0.0f && value.positiveZBoundsExtension == 0.0f);
#if ROCKS_WITH_EDITOR_DATA
        CHECK(value.EditData() == nullptr);
#endif
    }));

    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(region);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.terrain.IsNull());
        CHECK(value.overriddenSharedProperties.IsEmpty());
    }));
    CHECK(TerrainComponent::ExpectedRelativeLocation({126, 63}, {63, 0}) == Vec3d(63.0, 63.0, 0.0));
    REQUIRE(world.Shutdown());
}

// 지연 spawn에서는 FinishSpawning이 component를 추가한 순서로 등록하고, 초기화된 주인에 추가하면
// 즉시 등록한다. TerrainComponents는 Actor 소유 목록 순서다. 자리가 맞으면 로그가 없다.
TEST(Terrain_ComponentsRegisterInOrderUnderTheirProxy) {
    TerrainActorLogs logs;
    TerrainActorWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActorDeferred<Terrain>();
    REQUIRE(terrain);
    const ObjectHandle root = TerrainActorRoot(world, terrain.Value());
    REQUIRE(!root.IsNull());
    auto first = world.AddComponent<TerrainComponent>(terrain.Value());
    auto second = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(first && second);
    REQUIRE(TerrainActorPlace(world, first.Value(), root, {0, 0}, TerrainActorAt(0.0, 0.0)));
    REQUIRE(TerrainActorPlace(world, second.Value(), root, {TerrainActorComponentQuads, 0},
                              TerrainActorAt(TerrainActorComponentQuads, 0.0)));
    CHECK(!TerrainActorRegistered(world, first.Value()));
    CHECK(!TerrainActorRegistered(world, second.Value()));

    REQUIRE(world.FinishSpawning(terrain.Value()));
    CHECK(TerrainActorRegistered(world, first.Value()));
    CHECK(TerrainActorRegistered(world, second.Value()));

    auto third = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(third);
    CHECK(TerrainActorRegistered(world, third.Value()));

    auto listed = TerrainActorComponents(world, terrain.Value());
    REQUIRE(listed);
    REQUIRE(listed.Value().Size() == 3);
    CHECK(listed.Value()[0] == first.Value());
    CHECK(listed.Value()[1] == second.Value());
    CHECK(listed.Value()[2] == third.Value());
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 주인이 TerrainProxy가 아니거나 크기 셋이 잘못됐거나 주인과 다르면 InvalidArgument와 Error 로그로
// 등록을 거부한다(2.2절 등록 규칙 1·2).
TEST(Terrain_ComponentRegisterRejectsForeignOwnerAndSize) {
    TerrainActorLogs logs;
    TerrainActorWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;

    // 주인이 지형이 아니다(지형 region도 아닌 평범한 Actor).
    auto plain = world.SpawnActor<Actor>();
    REQUIRE(plain);
    CHECK(world.AddComponent<TerrainComponent>(plain.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 1);

    // 주인과 크기가 다르다(주인 127/127/1, component 기본 63/63/1).
    auto larger = world.SpawnActor<Terrain>();
    REQUIRE(larger);
    REQUIRE(world.With<TerrainProxy>(larger.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.componentSizeQuads = 127;
        proxy.subsectionSizeQuads = 127;
    }));
    CHECK(world.AddComponent<TerrainComponent>(larger.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 2);
    auto none = TerrainActorComponents(world, larger.Value());
    REQUIRE(none);
    CHECK(none.Value().IsEmpty());

    // 크기 셋 자체가 잘못됐다(subsection 64는 2ⁿ − 1이 아니다). 주인도 같은 값이어도 거부한다.
    auto invalid = world.SpawnActorDeferred<Terrain>();
    REQUIRE(invalid);
    REQUIRE(world.With<TerrainProxy>(invalid.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.componentSizeQuads = 64;
        proxy.subsectionSizeQuads = 64;
    }));
    auto odd = world.AddComponent<TerrainComponent>(invalid.Value());
    REQUIRE(odd);
    REQUIRE(world.With<TerrainComponent>(odd.Value(), [](TerrainComponent& value) noexcept {
        value.componentSizeQuads = 64;
        value.subsectionSizeQuads = 64;
    }));
    // FinishSpawning은 등록에 실패한 component만 파괴 대기로 두고 Actor는 끝낸다(World 규칙).
    REQUIRE(world.FinishSpawning(invalid.Value()));
    CHECK(!TerrainActorRegistered(world, odd.Value()));
    CHECK(world.GetComponentState(odd.Value()).Value() == ComponentState::PendingDestroy);
    auto dropped = TerrainActorComponents(world, invalid.Value());
    REQUIRE(dropped);
    CHECK(dropped.Value().IsEmpty());
    CHECK(logs.Errors() == 3);

    // subsection 둘(31 × 2 = 62)은 유효한 크기다.
    auto split = world.SpawnActorDeferred<Terrain>();
    REQUIRE(split);
    REQUIRE(world.With<TerrainProxy>(split.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.componentSizeQuads = 62;
        proxy.subsectionSizeQuads = 31;
        proxy.numSubsections = 2;
    }));
    auto halves = world.AddComponent<TerrainComponent>(split.Value());
    REQUIRE(halves);
    REQUIRE(world.With<TerrainComponent>(halves.Value(), [](TerrainComponent& value) noexcept {
        value.componentSizeQuads = 62;
        value.subsectionSizeQuads = 31;
        value.numSubsections = 2;
    }));
    REQUIRE(world.FinishSpawning(split.Value()));
    CHECK(TerrainActorRegistered(world, halves.Value()));
    CHECK(logs.Errors() == 3);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 상대 transform이 (sectionBase − 주인 sectionBase, 0)·회전 0·scale 1이 아니면 고치고 Warning을
// 남긴다(2.2절 등록 규칙 3 — UE Landscape.cpp:1383–1395). 맞으면 로그가 없다.
TEST(Terrain_ComponentRelativeLocationIsAlignedWithWarning) {
    TerrainActorLogs logs;
    TerrainActorWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto region = world.SpawnActorDeferred<TerrainRegion>();
    REQUIRE(region);
    REQUIRE(world.With<TerrainProxy>(region.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.sectionBase = IntVec2{126, 63};
    }));
    const ObjectHandle root = TerrainActorRoot(world, region.Value());
    auto moved = world.AddComponent<TerrainComponent>(region.Value());
    auto placed = world.AddComponent<TerrainComponent>(region.Value());
    REQUIRE(moved && placed);
    const Transform wrong(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(5.0, 6.0, 7.0),
                          Vec3d(2.0, 2.0, 2.0));
    REQUIRE(TerrainActorPlace(world, moved.Value(), root, {189, 63}, wrong));
    REQUIRE(TerrainActorPlace(world, placed.Value(), root, {126, 126},
                              TerrainActorAt(0.0, TerrainActorComponentQuads)));
    REQUIRE(world.FinishSpawning(region.Value()));

    auto fixed = TerrainActorRelative(world, moved.Value());
    REQUIRE(fixed);
    CHECK(TerrainActorSameTransform(fixed.Value(), TerrainActorAt(63.0, 0.0)));
    auto kept = TerrainActorRelative(world, placed.Value());
    REQUIRE(kept);
    CHECK(TerrainActorSameTransform(kept.Value(), TerrainActorAt(0.0, 63.0)));
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 에디터 데이터 빌드: 등록 때 주인 렌더 값이 component에 들어가고(UE
// UpdatedSharedPropertiesFromActor), 주인 필드 편집 뒤·undo 뒤 모든 component에 다시 들어간다(UE
// PostEditChangeProperty — LandscapeEdit.cpp:6132–6160). 넣을 수 없는 값(stencil 255 초과)은 등록을
// 거부하고 PushSharedRenderSettings가 오류를 돌려준다.
TEST(Terrain_OwnerRenderSettingsReachComponents) {
    TerrainActorLogs logs;
    TerrainActorWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActorDeferred<Terrain>();
    REQUIRE(terrain);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.castContactShadow = false;
        proxy.castHiddenShadow = true;
        proxy.lightingChannels.channel1 = true;
        proxy.renderCustomDepth = true;
        proxy.customDepthStencilValue = 7;
        proxy.maxDrawDistance = 5000.0f;
    }));
    auto first = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(first);
    REQUIRE(world.FinishSpawning(terrain.Value()));
    auto second = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(second);
    for (const ObjectHandle component : {first.Value(), second.Value()}) {
        auto matches = TerrainActorComponentMatchesOwner(world, terrain.Value(), component);
        REQUIRE(matches);
        CHECK(matches.Value());
        // PrimitiveComponent 기본값(castShadow 거짓)과 다른 주인 값이 들어갔다.
        CHECK(world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
            CHECK(value.CastsShadow());
            CHECK(value.CustomDepthStencilValue() == 7);
        }));
    }

    auto terrainType = fixture.types.Acquire(ObjectTypeIdOf<Terrain>());
    REQUIRE(terrainType);
    PropertyPathBuffer path;
    const ObjectHandle targets[] = {terrain.Value()};
    auto edit = [&](const FieldValue& value) noexcept {
        return EditField(world.Objects(), world.Access(), targets, path.View(), value,
                         EditChangeKind::Committed, EditOrigin::User);
    };

    // 편집 뒤(AfterEdit) 모든 component에 넣는다.
    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("castShadow"), path));
    const Guid castShadowField = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), terrain.Value(), castShadowField,
                             before));
    FieldValue off(fixture.allocator);
    off.kind = ValueKind::Bool;
    off.boolean = false;
    auto edited = edit(off);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    for (const ObjectHandle component : {first.Value(), second.Value()}) {
        CHECK(world.With<TerrainComponent>(
            component, [](TerrainComponent& value) noexcept { CHECK(!value.CastsShadow()); }));
    }

    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("customDepthStencilValue"), path));
    FieldValue stencil(fixture.allocator);
    stencil.kind = ValueKind::Int32;
    stencil.signedInteger = 9;
    REQUIRE(edit(stencil));
    for (const ObjectHandle component : {first.Value(), second.Value()}) {
        auto matches = TerrainActorComponentMatchesOwner(world, terrain.Value(), component);
        REQUIRE(matches);
        CHECK(matches.Value());
    }

    // undo 뒤(AfterUndo) 되쓴 값을 다시 넣는다(component 값은 Transaction에 기록되지 않는다).
    const Guid fields[] = {castShadowField};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {terrain.Value(), Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    for (const ObjectHandle component : {first.Value(), second.Value()}) {
        CHECK(world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
            CHECK(value.CastsShadow());
            CHECK(value.CustomDepthStencilValue() == 9);
        }));
    }

    CHECK(logs.Errors() == 0);

    // 넣을 수 없는 값: push는 그 오류를 돌려주고 새 component 등록은 거부한다.
    auto pushed = world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.customDepthStencilValue = 300;
        return proxy.PushSharedRenderSettings();
    });
    CHECK(pushed.Error() == ErrorCode::InvalidArgument);
    CHECK(world.AddComponent<TerrainComponent>(terrain.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 1);
    auto listed = TerrainActorComponents(world, terrain.Value());
    REQUIRE(listed);
    CHECK(listed.Value().Size() == 2);
    REQUIRE(world.Shutdown());
}

// 편집 원천은 component가 소유한다: 크기가 다르면 InvalidArgument, 넣으면 읽을 수 있고, component가
// 없어지면 할당이 모두 돌아간다(2.3절).
TEST(Terrain_ComponentEditDataLivesWithComponent) {
    TerrainActorWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(component);

    auto mismatched = TerrainComponentEditData::TryCreate(127);
    REQUIRE(mismatched);
    CHECK(world
              .With<TerrainComponent>(component.Value(),
                                      [&](TerrainComponent& value) noexcept {
                                          return value.SetEditData(Move(mismatched.Value()));
                                      })
              .Error() == ErrorCode::InvalidArgument);

    const uint64 baseline = TerrainAllocatorStats().liveAllocations;
    {
        auto created = TerrainComponentEditData::TryCreate(TerrainActorComponentQuads);
        REQUIRE(created);
        REQUIRE(
            world.With<TerrainComponent>(component.Value(), [&](TerrainComponent& value) noexcept {
                return value.SetEditData(Move(created.Value()));
            }));
    }

    CHECK(TerrainAllocatorStats().liveAllocations > baseline);
    CHECK(world.With<TerrainComponent>(component.Value(), [](TerrainComponent& value) noexcept {
        const TerrainComponentEditData* data = value.EditData();
        REQUIRE(data != nullptr);
        CHECK(data->componentSizeQuads == TerrainActorComponentQuads);
    }));

    // ResetEditData는 바로 해제한다.
    REQUIRE(world.With<TerrainComponent>(component.Value(), [](TerrainComponent& value) noexcept {
        value.ResetEditData();
        CHECK(value.EditData() == nullptr);
    }));
    CHECK(TerrainAllocatorStats().liveAllocations == baseline);

    // component 파괴·회수가 소유한 편집 원천을 해제한다.
    {
        auto created = TerrainComponentEditData::TryCreate(TerrainActorComponentQuads);
        REQUIRE(created);
        REQUIRE(
            world.With<TerrainComponent>(component.Value(), [&](TerrainComponent& value) noexcept {
                return value.SetEditData(Move(created.Value()));
            }));
    }

    CHECK(TerrainAllocatorStats().liveAllocations > baseline);
    REQUIRE(world.DestroyComponent(component.Value()));
    // 파괴 큐는 프레임 끝에 정리되고(World 규칙) 회수는 수집이 한다.
    REQUIRE(world.Tick(1.0 / 60.0));
    REQUIRE(TerrainActorCollect(world));
    CHECK(world.Resolve<TerrainComponent>(component.Value()).Error() == ErrorCode::StaleHandle);
    CHECK(TerrainAllocatorStats().liveAllocations == baseline);
    REQUIRE(world.Shutdown());
}
#else
// 게임 빌드: component는 저장된 자기 값을 그대로 쓴다(주인 값을 넣지 않는다 — UE WITH_EDITOR).
TEST(Terrain_GameBuildKeepsComponentRenderValues) {
    TerrainActorWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    REQUIRE(world.With<TerrainProxy>(
        terrain.Value(), [](TerrainProxy& proxy) noexcept { proxy.customDepthStencilValue = 7; }));
    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(component);
    CHECK(world.With<TerrainComponent>(component.Value(), [](TerrainComponent& value) noexcept {
        CHECK(!value.CastsShadow());
        CHECK(value.CustomDepthStencilValue() == 0);
    }));
    REQUIRE(world.Shutdown());
}
#endif

// 저장 왕복: 지형·region·component의 리플렉션 필드(이름 키 지도·이름 목록·soft 참조·상자·배열
// 포함)가 그래프 저장 뒤 다시 읽은 Registry에서 같다.
TEST(Terrain_ActorsSaveRoundTrip) {
    TerrainActorWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const Name grass = fixture.Intern("Grass");
    const Name castShadowName = fixture.Intern("castShadow");
    REQUIRE(grass != Name{} && castShadowName != Name{});
    Guid terrainGuid;
    terrainGuid.high = 0x1234;
    terrainGuid.low = 0x5678;
    AssetId grassInfo;
    grassInfo.value.high = 0x9abc;
    grassInfo.value.low = 0xdef0;

    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = terrainGuid;
        proxy.maxLodLevel = 4;
        proxy.lodGroupKey = 3;
        proxy.lodBlendRange = 0.25f;
        proxy.castFarShadow = false;
        proxy.customDepthStencilValue = 12;
        proxy.positiveZBoundsExtension = 100.0f;
        TerrainTargetLayerSettings layer(fixture.allocator);
        if (auto assigned = layer.layerInfo.TryAssign(grassInfo, StringView()); !assigned) {
            return assigned;
        }

        auto inserted = proxy.targetLayers.Insert(Name(grass), Move(layer));
        return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
    }));
    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(component);
    REQUIRE(world.With<TerrainComponent>(component.Value(), [&](TerrainComponent& value) noexcept {
        value.forcedLod = 2;
        value.lodBias = 1;
        value.cachedLocalBox = Box<double>(Vec3d(0.0, 0.0, -10.0), Vec3d(63.0, 63.0, 20.0));
        TerrainWeightmapAllocation allocation(fixture.allocator);
        allocation.textureIndex = 1;
        allocation.channel = 2;
        if (auto assigned = allocation.layerInfo.TryAssign(grassInfo, StringView()); !assigned) {
            return assigned;
        }

        if (auto pushed = value.weightmapLayerAllocations.TryPushBack(Move(allocation)); !pushed) {
            return pushed;
        }

        if (auto pushed = value.mipToMipMaxDeltas.TryPushBack(0.5); !pushed) {
            return pushed;
        }

        return value.mipToMipMaxDeltas.TryPushBack(1.5);
    }));
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(region);
    REQUIRE(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        value.sectionBase = IntVec2{63, 0};
        return value.overriddenSharedProperties.TryPushBack(castShadowName);
    }));

    Array<uint8> saved(fixture.allocator);
    {
        auto bytes = SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(),
                                     world.PersistentLevel());
        REQUIRE(bytes);
        saved = Move(bytes.Value());
    }

    NamePool loadedNames(fixture.allocator);
    REQUIRE(loadedNames.Initialize());
    {
        RegistryOptions options;
        options.names = &loadedNames;
        ObjectRegistry loaded(fixture.allocator, fixture.types, {TerrainActorLoadedContextHigh, 1},
                              options);
        const auto access = loaded.OwnerAccess();
        auto root = LoadObjectGraph(fixture.allocator, loaded, fixture.types, access, saved.View());
        REQUIRE(root);
        auto loadedGrass = loadedNames.TryFind("Grass");
        auto loadedCastShadow = loadedNames.TryFind("castShadow");
        REQUIRE(loadedGrass && loadedCastShadow);
        bool checkedTerrain = false;
        bool checkedComponent = false;
        bool checkedRegion = false;
        {
            auto level = loaded.Resolve<Level>(access, root.Value().Handle());
            REQUIRE(level);
            Level* levelPointer = TerrainActorGet(level.Value());
            REQUIRE(levelPointer != nullptr);
            for (const ObjectHandle handle : levelPointer->Actors()) {
                if (auto borrowed = loaded.Resolve<Terrain>(access, handle)) {
                    Terrain* value = TerrainActorGet(borrowed.Value());
                    REQUIRE(value != nullptr);
                    CHECK(value->terrainGuid == terrainGuid);
                    CHECK(value->maxLodLevel == 4 && value->lodGroupKey == 3u);
                    CHECK(value->lodBlendRange == 0.25f);
                    CHECK(!value->castFarShadow && value->castShadow);
                    CHECK(value->customDepthStencilValue == 12);
                    CHECK(value->positiveZBoundsExtension == 100.0f);
                    const TerrainTargetLayerSettings* layer =
                        value->targetLayers.Find(loadedGrass.Value());
                    REQUIRE(layer != nullptr);
                    CHECK(layer->layerInfo.asset == grassInfo);
                    CHECK(!value->SceneRootHandle().IsNull());
                    checkedTerrain = true;
                    for (const ObjectHandle part : value->Components()) {
                        auto piece = loaded.Resolve<TerrainComponent>(access, part);
                        if (!piece) {
                            continue;
                        }

                        TerrainComponent* loadedComponent = TerrainActorGet(piece.Value());
                        REQUIRE(loadedComponent != nullptr);
                        CHECK(loadedComponent->forcedLod == 2 && loadedComponent->lodBias == 1);
                        CHECK(loadedComponent->cachedLocalBox.min == Vec3d(0.0, 0.0, -10.0));
                        CHECK(loadedComponent->cachedLocalBox.max == Vec3d(63.0, 63.0, 20.0));
                        REQUIRE(loadedComponent->weightmapLayerAllocations.Size() == 1);
                        const TerrainWeightmapAllocation& allocation =
                            loadedComponent->weightmapLayerAllocations[0];
                        CHECK(allocation.layerInfo.asset == grassInfo);
                        CHECK(allocation.textureIndex == 1 && allocation.channel == 2);
                        REQUIRE(loadedComponent->mipToMipMaxDeltas.Size() == 2);
                        CHECK(loadedComponent->mipToMipMaxDeltas[0] == 0.5);
                        CHECK(loadedComponent->mipToMipMaxDeltas[1] == 1.5);
                        checkedComponent = true;
                    }
                } else if (auto other = loaded.Resolve<TerrainRegion>(access, handle)) {
                    TerrainRegion* value = TerrainActorGet(other.Value());
                    REQUIRE(value != nullptr);
                    CHECK(value->sectionBase == (IntVec2{63, 0}));
                    REQUIRE(value->overriddenSharedProperties.Size() == 1);
                    CHECK(value->overriddenSharedProperties[0] == loadedCastShadow.Value());
                    checkedRegion = true;
                }
            }
        }

        CHECK(checkedTerrain && checkedComponent && checkedRegion);
        root.Value() = {};
        CHECK(loaded.Collect(access));
        CHECK(loaded.Shutdown(access));
    }

    CHECK(loadedNames.Shutdown());
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::terrain_actor_tests_file
