#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <AssetRuntime/AssetBoundsExtension.h>
#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <HlodBuild/StaticMeshSourceConverter.h>
#include <LevelMeshBatchingTestFixtures/DerivedMeshComponent.generated.h>
#include <LevelMeshBatchingTestFixtures/LevelMeshBatchingTestFixtures.module.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

// 메시 Component를 HLOD 소스로 바꾸는 시험이다(Docs/Design/Hlod 4.1절). 메시 에셋은 슬롯 둘과
// 시험용 크기를 가진다.
namespace rocks::mesh_batch_test::static_mesh_source_file {

namespace {

using mesh_batch_fixture::DerivedMeshComponent;

constexpr uint64 AuthorSalt = 95;
constexpr uint64 SlotMaterial = 5821;
constexpr uint64 OverrideMaterial = 5822;
constexpr uint64 MissingMesh = 5823;
constexpr Vec3d MeshMin{-10.0, -20.0, 0.0};
constexpr Vec3d MeshMax{10.0, 20.0, 40.0};
constexpr double BoxTolerance = 1.0e-6;

Result<bool> ReadMeshBox(Allocator&, ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                         Box<double>& box) noexcept {
    box = Box<double>(MeshMin, MeshMax);
    return Result<bool>::Success(true);
}

constexpr AssetBoundsHook MeshBoundsHook{&ReadMeshBox};

struct SourceScene : MeshBatchScene {
    explicit SourceScene(const char* name) noexcept
        : MeshBatchScene(name), author(scene, LevelId, LevelPath, AuthorSalt) {
        AssetTypeHooks hooks;
        hooks.extension = &MeshBoundsHook;
        hooks.extensionKind = AssetBoundsExtension;
        auto registered = scene.hooks.Register(GeneratedType<StaticMesh>::Id(), hooks);
        if (registered) {
            bounds = Move(registered.Value());
        }

        ready = ready && author.ready && bounds.IsActive() &&
                generated::LevelMeshBatchingTestFixtures::RegisterModuleTypes(scene.env.modules)
                    .IsOk() &&
                Create("/Game/Meshes/Paint", GeneratedType<MaterialInstance>::Id(), SlotMaterial) &&
                Create("/Game/Meshes/Chair", GeneratedType<StaticMesh>::Id(), ChairMesh) &&
                AddSlots();
    }

    bool Create(StringView path, TypeId type, uint64 id) noexcept {
        auto logical = ParseLogicalPath(scene.env.allocator, path);
        return logical && scene.set->Create(logical.Value(), type, FixedId(id)).IsOk();
    }

    ObjectHandle Representative(uint64 id) noexcept {
        const EditorPackageInfo* info = scene.set->Find(FixedId(id));
        if (info == nullptr) {
            return ObjectHandle{};
        }

        auto found = scene.set->Registry().FindChild(scene.set->Access(), info->package, "");
        return found ? found.Value() : ObjectHandle{};
    }

    // 첫 슬롯은 머티리얼이 있고 둘째는 비었다.
    bool AddSlots() noexcept {
        ObjectRegistry& registry = scene.set->Registry();
        const ObjectAccessContext access = scene.set->Access();
        const ObjectHandle object = Representative(ChairMesh);
        auto mesh = registry.Resolve<StaticMesh>(access, object);
        if (!mesh || !mesh.Value().Get()) {
            return false;
        }

        auto& slots = mesh.Value().Get().Value()->materialSlots;
        return registry.AddElement(access, object, slots) &&
               registry.AddElement(access, object, slots) &&
               registry
                   .SetElementReference(access, object, slots, 0, slots[0].material,
                                        Representative(SlotMaterial))
                   .IsOk();
    }

    Result<bool> Convert(HlodSourceConverter& converter, ObjectHandle component,
                         HlodSource& out) noexcept {
        return converter.Convert(Context(), component, out);
    }

    HlodSourceContext Context() noexcept {
        return HlodSourceContext{scene.env.allocator, author.GetWorld(), *scene.set};
    }

    LevelAuthor author;
    AssetTypeHookRegistration bounds;
};

bool IsNearBox(const Box<double>& box, const Vec3d& min, const Vec3d& max) noexcept {
    return (box.min - min).MaxAbsComponent() <= BoxTolerance &&
           (box.max - max).MaxAbsComponent() <= BoxTolerance;
}

} // namespace

TEST(HlodMeshSource_ReadsMeshMaterialsAndBounds) {
    SourceScene scene("hlod-source-mesh");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    const ObjectHandle plain = scene.author.Mesh(ChairMesh, At(100.0, 0.0, 0.0));
    const ObjectHandle painted = scene.author.Mesh(ChairMesh, At(0.0, 0.0, 0.0));
    CHECK(scene.author.Edit<StaticMeshComponent>(
        painted, [&](StaticMeshComponent& value) noexcept -> Result<void> {
            SoftObjectRef<MaterialBase> material(allocator);
            if (auto set = material.TryAssign(FixedId(OverrideMaterial), StringView()); !set) {
                return set;
            }

            return value.SetMaterial(1, material);
        }));
    const ObjectHandle empty = scene.author.Mesh(ChairMesh, At(0.0, 0.0, 0.0));
    CHECK(scene.author.Edit<StaticMeshComponent>(empty, [&](StaticMeshComponent& value) noexcept {
        return value.SetStaticMesh(SoftObjectRef<StaticMesh>(allocator));
    }));

    StaticMeshSourceConverter converter(GeneratedType<StaticMeshComponent>::Id());
    const HlodSourceContext context = scene.Context();
    REQUIRE(converter.Begin(context));
    HlodSource first(allocator);
    auto converted = converter.Convert(context, plain, first);
    REQUIRE((converted && converted.Value()));
    CHECK(first.mesh == FixedId(ChairMesh));
    CHECK((first.instances.Size() == 1 && first.canInstance && !first.instanced));
    CHECK((first.drawnInMainPass && !first.standsAlone && first.randomSeed == 0));
    REQUIRE(first.materials.Size() == 2);
    CHECK((first.materials[0] == FixedId(SlotMaterial) && first.materials[1].IsNull()));
    CHECK(IsNearBox(first.bounds, MeshMin + Vec3d(100.0, 0.0, 0.0),
                    MeshMax + Vec3d(100.0, 0.0, 0.0)));

    HlodSource second(allocator);
    converted = converter.Convert(context, painted, second);
    REQUIRE((converted && converted.Value()));
    REQUIRE(second.materials.Size() == 2);
    CHECK((second.materials[0] == FixedId(SlotMaterial) &&
           second.materials[1] == FixedId(OverrideMaterial)));

    // 메시가 없으면 소스가 아니다.
    HlodSource third(allocator);
    converted = converter.Convert(context, empty, third);
    CHECK((converted && !converted.Value()));
    converter.End();
}

// 대신에 뜻이 없는 설정은 설정을 나누지 않고, 그리는 설정은 나눈다.
TEST(HlodMeshSource_SettingsIgnoreWhatStandInsDoNotHave) {
    SourceScene scene("hlod-source-settings");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    const ObjectHandle plain = scene.author.Mesh(ChairMesh, At(0.0, 0.0, 0.0));
    const ObjectHandle other = scene.author.Mesh(ChairMesh, At(50.0, 0.0, 0.0));
    CHECK(scene.author.Edit<StaticMeshComponent>(
        other, [](StaticMeshComponent& value) noexcept -> Result<void> {
            value.SetCastHiddenShadow(true);
            value.SetGenerateOverlapEvents(true);
            return value.SetCollisionProfileName("NoCollision");
        }));
    StaticMeshSourceConverter converter(GeneratedType<StaticMeshComponent>::Id());
    const HlodSourceContext context = scene.Context();
    REQUIRE(converter.Begin(context));
    HlodSource first(allocator);
    HlodSource second(allocator);
    auto converted = converter.Convert(context, plain, first);
    REQUIRE((converted && converted.Value()));
    converted = converter.Convert(context, other, second);
    REQUIRE((converted && converted.Value()));
    CHECK((!first.settings.IsEmpty() && first.settings == second.settings));

    CHECK(scene.author.Edit<StaticMeshComponent>(other, [](StaticMeshComponent& value) noexcept {
        value.SetCastShadow(false);
        value.SetRenderInMainPass(false);
    }));
    HlodSource third(allocator);
    converted = converter.Convert(context, other, third);
    REQUIRE((converted && converted.Value()));
    CHECK(!(first.settings == third.settings));
    CHECK(!third.drawnInMainPass);
    converter.End();
}

// 인스턴스는 차례를 지키고, 그려지지 않는 것은 값과 함께 빠진다.
TEST(HlodMeshSource_ReadsInstances) {
    SourceScene scene("hlod-source-instances");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    Transform flat = At(20.0, 0.0, 0.0);
    flat.scale = Vec3d(1.0, 0.0, 1.0);
    const Transform places[] = {At(10.0, 0.0, 0.0), flat, At(30.0, 0.0, 0.0)};
    const ObjectHandle component = scene.author.Instanced(ChairMesh, At(0.0, 100.0, 0.0), places);
    CHECK(scene.author.Edit<InstancedStaticMeshComponent>(
        component, [](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
            if (auto sized = value.SetNumCustomDataFloats(1); !sized) {
                return sized;
            }

            for (const int32 index : {0, 1, 2}) {
                if (auto set = value.SetCustomDataValue(index, 0, float(index + 1)); !set) {
                    return set;
                }
            }

            return Result<void>::Success();
        }));
    StaticMeshSourceConverter converter(GeneratedType<StaticMeshComponent>::Id());
    const HlodSourceContext context = scene.Context();
    REQUIRE(converter.Begin(context));
    HlodSource source(allocator);
    auto converted = converter.Convert(context, component, source);
    REQUIRE((converted && converted.Value()));
    CHECK((source.instanced && source.canInstance && source.randomSeed != 0));
    REQUIRE((source.instances.Size() == 2 && source.customFloats == 1));
    CHECK((source.instances[0].m[12] == 10.0 && source.instances[0].m[13] == 100.0));
    CHECK(source.instances[1].m[12] == 30.0);
    REQUIRE(source.customData.Size() == 2);
    CHECK((source.customData[0] == 1.0f && source.customData[1] == 3.0f));
    converter.End();
}

// shear가 있거나 휘는 메시는 다른 것과 묶을 수 없다.
TEST(HlodMeshSource_ShearAndSplinesCannotShareInstances) {
    SourceScene scene("hlod-source-shear");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    Transform stretched;
    stretched.scale = Vec3d(3.0, 1.0, 1.0);
    Transform turned;
    turned.rotation = Rotator<double>(0.0, 45.0, 0.0).ToQuaternion();
    const ObjectHandle host = scene.author.Host(stretched);
    const ObjectHandle sheared =
        scene.author.AttachMesh<StaticMeshComponent>(host, ChairMesh, turned);
    const ObjectHandle derived =
        scene.author.AttachMesh<DerivedMeshComponent>(host, ChairMesh, Transform{});
    const ObjectHandle spline =
        scene.author.AttachMesh<SplineMeshComponent>(host, ChairMesh, Transform{});
    const HlodSourceContext context = scene.Context();
    StaticMeshSourceConverter meshes(GeneratedType<StaticMeshComponent>::Id());
    StaticMeshSourceConverter splines(GeneratedType<SplineMeshComponent>::Id());
    REQUIRE(meshes.Begin(context));
    REQUIRE(splines.Begin(context));
    HlodSource first(allocator);
    auto converted = meshes.Convert(context, sheared, first);
    REQUIRE((converted && converted.Value()));
    CHECK((!first.canInstance && first.instances.Size() == 1));
    HlodSource second(allocator);
    converted = meshes.Convert(context, derived, second);
    REQUIRE((converted && converted.Value()));
    CHECK((second.canInstance && second.settings == first.settings));
    HlodSource third(allocator);
    converted = splines.Convert(context, spline, third);
    REQUIRE((converted && converted.Value()));
    CHECK((!third.canInstance && !(third.settings == second.settings)));
    splines.End();
    meshes.End();
}

TEST(HlodMeshSource_MissingMeshesFail) {
    SourceScene scene("hlod-source-missing");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    const ObjectHandle component = scene.author.Mesh(MissingMesh, Transform{});
    StaticMeshSourceConverter converter(GeneratedType<StaticMeshComponent>::Id());
    const HlodSourceContext context = scene.Context();
    REQUIRE(converter.Begin(context));
    HlodSource source(allocator);
    auto converted = converter.Convert(context, component, source);
    CHECK((!converted && converted.Error() == ErrorCode::NotFound));
    converter.End();
}

} // namespace rocks::mesh_batch_test::static_mesh_source_file
