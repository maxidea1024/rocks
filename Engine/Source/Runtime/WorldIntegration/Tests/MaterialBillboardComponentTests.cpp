#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <AssetRuntime/Tests/ManifestTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Material/MaterialBase.generated.h>
#include <Meta/TypeSchema.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettingsValues.h>
#include <WorldIntegration/Components/MaterialBillboardComponent.generated.h>
#include <WorldIntegration/Components/MaterialBillboardComponent.h>
#include <WorldIntegration/Components/MaterialBillboardElement.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>

// 머티리얼 빌보드의 데이터, 커브 로드, 경계 시험이다(Docs/Design/EngineRuntime 48장).
using namespace rocks;
using asset_test::FixedId;
namespace material_billboard_component_tests_file {

namespace {

constexpr uint64 GrowingCurveId = 801;
constexpr uint64 EndlessCurveId = 802;
constexpr uint64 MissingCurveId = 899;
constexpr AssetId GlowMaterial{Guid{0x4d424c42ull, 1}};
constexpr AssetId OtherMaterial{Guid{0x4d424c42ull, 2}};
constexpr double Tolerance = 1.0e-3;

// 쿠킹한 커브 둘과 그것을 읽는 AssetManager, World 하나다. 순서는 모두 시험이 정한다.
class Rig {
public:
    Rig() noexcept
        : manifest(env.allocator), files(env.allocator), paths(env.allocator), io(env.allocator),
          worker(env.allocator), subsystem(ComponentAssetLoader::Type()) {
    }

    ~Rig() noexcept {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }
    }

    bool Start() noexcept {
        if (!env.Ready() || !RegisterWorldIntegrationTypes(env.modules)) {
            return false;
        }

        // 거리 1000에서 네 배가 되고, 그 뒤는 같다.
        const bool cooked = AddCurve(GrowingCurveId, 4.0f, CurveExtrapolation::Constant) &&
                            // 마지막 키 뒤에도 계속 커진다.
                            AddCurve(EndlessCurveId, 2.0f, CurveExtrapolation::Linear);
        if (!cooked) {
            return false;
        }

        asset_test::FillManifestHeader(manifest);
        return ValidateCookedManifest(manifest, env.allocator) && StartAssets() && StartWorld();
    }

    // 읽기를 끝내고 준비 통지까지 보낸다(횟수 상한).
    bool Settle() noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(env.allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    ObjectHandle AddBillboard(ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<Actor>(params);
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<MaterialBillboardComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    template <class Fn>
    bool With(ObjectHandle billboard, Fn&& fn) noexcept {
        return world->With<MaterialBillboardComponent>(billboard, fn).IsOk();
    }

    ComponentAssetLoaderStats Loads() const noexcept {
        return world->GetSubsystem<ComponentAssetLoader>()->Stats();
    }

    MaterialBillboardElement ElementOf(float halfHeight, float halfWidth, uint64 sizeCurve = 0,
                                       uint64 opacityCurve = 0) noexcept {
        MaterialBillboardElement element(env.allocator);
        CHECK(element.material.TryAssign(GlowMaterial, {}));
        element.halfHeight = halfHeight;
        element.halfWidth = halfWidth;
        if (sizeCurve != 0) {
            CHECK(element.distanceToSizeCurve.TryAssign(FixedId(sizeCurve), {}));
        }

        if (opacityCurve != 0) {
            CHECK(element.distanceToOpacityCurve.TryAssign(FixedId(opacityCurve), {}));
        }

        return element;
    }

    asset_test::AssetEnv env;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    WorldSubsystemType subsystem;
    UniquePtr<AssetManager> manager;
    UniquePtr<World> world;

private:
    static constexpr const char* CookedRoot = "cooked";

    bool AddCurve(uint64 id, float end, CurveExtrapolation after) noexcept {
        ObjectRegistry& registry = *env.source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle object = asset_test::Make<FloatCurveAsset>(
            registry, GeneratedType<FloatCurveAsset>::Id(), package.Value().Handle(), "");
        const bool filled = asset_test::WithBorrow<FloatCurveAsset>(
            registry, object, [&](FloatCurveAsset& value) noexcept {
                value.curve.postExtrapolation = after;
                return value.curve.TryAddKey(0.0f, 1.0f) && value.curve.TryAddKey(1000.0f, end);
            });
        if (!filled) {
            return false;
        }

        Array<uint8> file = asset_test::Write(env.allocator, registry, package.Value().Handle(),
                                              asset_test::CookedOptions());
        auto added = manifest.entries.TryEmplaceBack(env.allocator);
        if (file.IsEmpty() || !added ||
            !asset_test::FillLoaderEntry(env.allocator, *added.Value(), file, id)) {
            return false;
        }

        StringBuilder<128> path(env.allocator);
        String copy(env.allocator);
        return asset_test::LoaderPackagePath(path, CookedRoot, id, added.Value()->packageHash) &&
               copy.TryAssign(path.View()) && paths.TryPushBack(Move(copy)) &&
               files.TryPushBack(Move(file));
    }

    bool StartAssets() noexcept {
        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View())) {
                return false;
            }
        }

        AssetManagerConfig config;
        config.loader.allocator = &env.allocator;
        config.loader.types = &env.types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = CookedRoot;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{0x4d424c4152000000ull, 1};
        config.registryOptions.names = &env.names;
        auto made = UniquePtr<AssetManager>::TryMake(env.allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    bool StartWorld() noexcept {
        WorldDesc desc;
        desc.name = "Billboards";
        desc.context = ContextId{0x4d424c4257000000ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        desc.objects.names = &env.names;
        desc.subsystems = Span<const WorldSubsystemType>(&subsystem, 1);
        auto created = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!created) {
            return false;
        }

        world = Move(created.Value());
        return world->Initialize() &&
               world->GetSubsystem<ComponentAssetLoader>()->BindManager(*manager);
    }
};

bool IsNear(double left, double right) noexcept {
    return math::Abs(left - right) <= Tolerance;
}

} // namespace

// 기본값(UE 생성자)과 요소 쓰기, 잘못된 값의 거부. 실패하면 값은 그대로다.
TEST(MaterialBillboard_ElementsAndErrors) {
    Rig rig;
    REQUIRE(rig.Start());
    const ObjectHandle billboard = rig.AddBillboard();
    REQUIRE(!billboard.IsNull());
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        CHECK(value.CollisionProfileName() == StringView("NoCollision"));
        CHECK(!value.GeneratesOverlapEvents());
        CHECK(value.Elements().IsEmpty() && value.ElementMaterial(0) == nullptr);
        const MaterialBillboardElement plain(rig.env.allocator);
        CHECK(plain.halfHeight == 32.0f && plain.halfWidth == 32.0f && !plain.sizeIsInScreenSpace);

        CHECK(value.AddElement(rig.ElementOf(10.0f, 20.0f)));
        // 자기 요소를 다시 더해도 된다.
        CHECK(value.AddElement(value.Elements()[0]));
        REQUIRE(value.Elements().Size() == 2);
        CHECK(value.Elements()[1].halfHeight == 10.0f && value.Elements()[1].halfWidth == 20.0f);
        CHECK(value.Elements()[1].material.asset == GlowMaterial);

        for (const float size : {-1.0f, NAN, INFINITY}) {
            CHECK(value.AddElement(rig.ElementOf(size, 1.0f)).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(value.AddElement(rig.ElementOf(1.0f, size)).Error() ==
                  ErrorCode::InvalidArgument);
        }

        SoftObjectRef<MaterialBase> other(rig.env.allocator);
        REQUIRE(other.TryAssign(OtherMaterial, {}));
        CHECK(value.SetElementMaterial(1, other));
        CHECK(value.ElementMaterial(1) != nullptr &&
              value.ElementMaterial(1)->asset == OtherMaterial);
        CHECK(value.ElementMaterial(0)->asset == GlowMaterial);
        CHECK(value.SetElementMaterial(2, other).Error() == ErrorCode::InvalidArgument);
        CHECK(value.Elements().Size() == 2);

        while (value.Elements().Size() < MaterialBillboardComponent::MaxElementCount) {
            REQUIRE(value.AddElement(rig.ElementOf(1.0f, 1.0f)));
        }

        CHECK(value.AddElement(rig.ElementOf(1.0f, 1.0f)).Error() == ErrorCode::CapacityExceeded);
        CHECK(value.Elements().Size() == MaterialBillboardComponent::MaxElementCount);
        CHECK(value.SetElements({}));
        CHECK(value.Elements().IsEmpty());
    }));
}

// 경계는 모서리까지 덮고, 회전과 scale을 곱하지 않는다. 머티리얼이 없는 요소는 세지 않는다.
TEST(MaterialBillboard_BoundsCoverCorners) {
    Rig rig;
    REQUIRE(rig.Start());
    const ObjectHandle billboard = rig.AddBillboard();
    REQUIRE(!billboard.IsNull());
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        CHECK(value.Bounds().sphereRadius == 0.0);
        MaterialBillboardElement hidden = rig.ElementOf(500.0f, 500.0f);
        REQUIRE(hidden.material.TryAssign(AssetId{}, StringView()));
        REQUIRE(value.AddElement(rig.ElementOf(30.0f, 40.0f)) && value.AddElement(hidden));
        REQUIRE(value.SetRelativeLocation(Vec3d(100.0, 200.0, 300.0)));
        REQUIRE(value.SetRelativeScale(Vec3d(0.1, 5.0, -2.0)));
        const ComponentBounds bounds = value.Bounds();
        CHECK(IsNear(bounds.sphereRadius, 50.0));
        CHECK(IsNear(bounds.boxExtent.x, 50.0) && IsNear(bounds.boxExtent.y, 50.0) &&
              IsNear(bounds.boxExtent.z, 50.0));
        CHECK((bounds.origin - Vec3d(100.0, 200.0, 300.0)).Length() <= Tolerance);
    }));
}

// 화면 기준 크기는 경계를 정할 수 없다. 월드의 끝까지이고, 월드를 벗어난 물체로 치지 않는다.
TEST(MaterialBillboard_ScreenSizeIsUnbounded) {
    Rig rig;
    REQUIRE(rig.Start());
    const ObjectHandle billboard = rig.AddBillboard();
    REQUIRE(!billboard.IsNull());
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        REQUIRE(value.SetRelativeLocation(Vec3d(-12345.678, 0.3, 9.0e6)));
        MaterialBillboardElement element = rig.ElementOf(0.1f, 0.1f);
        element.sizeIsInScreenSpace = true;
        REQUIRE(value.AddElement(element));
        CHECK(value.IsUnbounded());
        const ComponentBounds bounds = value.Bounds();
        CHECK(!IsOutsideWorldBounds(bounds));
        CHECK(bounds.boxExtent.x > HalfWorldMax * 0.99);

        // 그리지 않는 요소면 상관없다.
        REQUIRE(value.SetElementMaterial(0, SoftObjectRef<MaterialBase>(rig.env.allocator)));
        CHECK(!value.IsUnbounded() && value.Bounds().sphereRadius == 0.0);
    }));
}

// 커브를 읽으면 경계가 커진다. 읽기 전에는 배율 1이다. 끝없이 변하는 외삽이면 경계가 없다. 같은
// 커브를 둔 편집은 다시 읽지 않고, 커브를 지우거나 요소를 빼면 놓는다.
TEST(MaterialBillboard_LoadsCurves) {
    Rig rig;
    REQUIRE(rig.Start());
    const ObjectHandle billboard = rig.AddBillboard();
    REQUIRE(!billboard.IsNull());
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        REQUIRE(value.AddElement(rig.ElementOf(30.0f, 40.0f, GrowingCurveId, EndlessCurveId)));
        CHECK(value.LoadedSizeCurve(0) == nullptr && value.LoadedOpacityCurve(0) == nullptr);
        CHECK(IsNear(value.Bounds().sphereRadius, 50.0));
    }));
    REQUIRE(rig.Settle());
    CHECK(rig.Loads().held == 2 && rig.Loads().requests == 2);
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        REQUIRE(value.LoadedSizeCurve(0) != nullptr && value.LoadedOpacityCurve(0) != nullptr);
        CHECK(value.LoadedSizeCurve(0)->Evaluate(1000.0f) == 4.0f);
        // 불투명도 커브의 외삽은 크기와 상관없다.
        CHECK(!value.IsUnbounded());
        CHECK(IsNear(value.Bounds().sphereRadius, 200.0));

        // 다른 값을 바꿔도 커브는 그대로다.
        REQUIRE(value.AddElement(rig.ElementOf(1.0f, 1.0f, EndlessCurveId)));
        CHECK(value.LoadedSizeCurve(0) != nullptr && value.LoadedSizeCurve(1) == nullptr);
        CHECK(!value.IsUnbounded());
    }));
    CHECK(rig.Loads().requests == 3);
    REQUIRE(rig.Settle());
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        CHECK(value.IsUnbounded());
        const MaterialBillboardElement only = rig.ElementOf(30.0f, 40.0f);
        REQUIRE(value.SetElements(Span<const MaterialBillboardElement>(&only, 1)));
        CHECK(!value.IsUnbounded() && value.LoadedSizeCurve(0) == nullptr);
        CHECK(IsNear(value.Bounds().sphereRadius, 50.0));
    }));
    CHECK(rig.Loads().held == 0 && rig.Loads().pending == 0);
}

// 늦게 온 옛 커브는 쓰지 않는다. 없는 커브는 배율 1로 남는다.
TEST(MaterialBillboard_ReplacedAndMissingCurves) {
    Rig rig;
    REQUIRE(rig.Start());
    const ObjectHandle billboard = rig.AddBillboard();
    REQUIRE(!billboard.IsNull());
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        REQUIRE(value.AddElement(rig.ElementOf(30.0f, 40.0f, EndlessCurveId)));
        // 읽기가 끝나기 전에 바꾼다.
        const MaterialBillboardElement next = rig.ElementOf(30.0f, 40.0f, GrowingCurveId);
        REQUIRE(value.SetElements(Span<const MaterialBillboardElement>(&next, 1)));
    }));
    REQUIRE(rig.Settle());
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        CHECK(!value.IsUnbounded());
        CHECK(IsNear(value.Bounds().sphereRadius, 200.0));
        const MaterialBillboardElement missing = rig.ElementOf(30.0f, 40.0f, MissingCurveId);
        REQUIRE(value.SetElements(Span<const MaterialBillboardElement>(&missing, 1)));
    }));
    REQUIRE(rig.Settle());
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        CHECK(value.LoadedSizeCurve(0) == nullptr);
        CHECK(IsNear(value.Bounds().sphereRadius, 50.0));
    }));
    CHECK(rig.Loads().held == 0);
}

// 저장 왕복: 요소의 값과 순서가 남고, 읽은 커브는 저장하지 않는다. 더하기 목록에서는 숨는다.
TEST(MaterialBillboard_ReflectionAndSaveRoundTrip) {
    Rig rig;
    REQUIRE(rig.Start());
    {
        auto lease = rig.env.types.Acquire(ObjectTypeIdOf<MaterialBillboardComponent>());
        REQUIRE(lease);
        CHECK(HasFlag(lease.Value().Schema().flags, TypeFlags::WorldOnly));
        CHECK(lease.Value().Schema().baseType == ObjectTypeIdOf<PrimitiveComponent>());
    }

    World& world = *rig.world;
    auto level = world.CreateLevel("Billboards");
    REQUIRE(level);
    const ObjectHandle billboard = rig.AddBillboard(level.Value());
    REQUIRE(!billboard.IsNull());
    CHECK(rig.With(billboard, [&](MaterialBillboardComponent& value) noexcept {
        MaterialBillboardElement screen = rig.ElementOf(0.25f, 0.5f);
        screen.sizeIsInScreenSpace = true;
        REQUIRE(value.AddElement(rig.ElementOf(30.0f, 40.0f, GrowingCurveId, EndlessCurveId)) &&
                value.AddElement(screen));
    }));
    REQUIRE(rig.Settle());
    Array<uint8> saved(rig.env.allocator);
    {
        auto bytes =
            SaveObjectGraph(rig.env.allocator, world.Objects(), world.Access(), level.Value());
        REQUIRE(bytes);
        saved = Move(bytes.Value());
    }

    RegistryOptions options;
    options.names = &rig.env.names;
    ObjectRegistry restored(rig.env.allocator, rig.env.types, {0x4d425253ull, 2}, options);
    const auto access = restored.OwnerAccess();
    auto root = LoadObjectGraph(rig.env.allocator, restored, rig.env.types, access, saved.View());
    REQUIRE(root);
    usize found = 0;
    const bool read =
        asset_test::WithBorrow<Level>(restored, root.Value().Handle(), [&](Level& loaded) noexcept {
            for (const ObjectHandle actor : loaded.Actors()) {
                (void)asset_test::WithBorrow<Actor>(restored, actor, [&](Actor& owner) noexcept {
                    for (const ObjectHandle component : owner.Components()) {
                        auto borrowed =
                            restored.Resolve<MaterialBillboardComponent>(access, component);
                        auto value =
                            borrowed
                                ? borrowed.Value().Get()
                                : Result<MaterialBillboardComponent*>::Failure(borrowed.Error());
                        if (!value) {
                            continue;
                        }

                        ++found;
                        const Span<const MaterialBillboardElement> elements =
                            value.Value()->Elements();
                        CHECK(elements.Size() == 2);
                        if (elements.Size() != 2) {
                            return false;
                        }

                        CHECK(elements[0].material.asset == GlowMaterial);
                        CHECK(elements[0].halfHeight == 30.0f && elements[0].halfWidth == 40.0f);
                        CHECK(elements[0].distanceToSizeCurve.asset == FixedId(GrowingCurveId));
                        CHECK(elements[0].distanceToOpacityCurve.asset == FixedId(EndlessCurveId));
                        CHECK(!elements[0].sizeIsInScreenSpace && elements[1].sizeIsInScreenSpace);
                        CHECK(elements[1].halfHeight == 0.25f && elements[1].halfWidth == 0.5f);
                        CHECK(value.Value()->LoadedSizeCurve(0) == nullptr);
                    }

                    return true;
                });
            }

            return true;
        });
    CHECK(read && found == 1);
}

} // namespace material_billboard_component_tests_file
