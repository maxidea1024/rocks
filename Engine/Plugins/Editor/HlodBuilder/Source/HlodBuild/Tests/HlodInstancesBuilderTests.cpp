#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Hlod/HlodInstancesSettings.generated.h>
#include <Hlod/HlodInstancesSettings.h>
#include <Hlod/HlodModule.h>
#include <HlodBuild/HlodInstancesBuilder.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 인스턴스 빌더의 시험이다(Docs/Design/Hlod 4.2절). World 없이 값으로만 돈다.
using namespace rocks;
namespace hlod_instances_builder_tests_file {

namespace {

constexpr AssetId Chair{Guid{1, 1}};
constexpr AssetId Table{Guid{1, 2}};
constexpr AssetId Red{Guid{2, 1}};
constexpr AssetId Blue{Guid{2, 2}};
constexpr uint8 PlainRecord = 7;
constexpr uint8 OtherRecord = 8;
constexpr double HalfExtent = 50.0;

// 소스와 설정을 쥔 입력이다.
struct Scene {
    Scene() noexcept
        : types(allocator), modules(types, allocator), sources(allocator), meshes(allocator),
          out(allocator) {
        ready = RegisterWorldTypes(modules) && RegisterWorldIntegrationTypes(modules) &&
                RegisterHlodTypes(modules) &&
                settings.Emplace<HlodInstancesSettings>(types, allocator) && AddMesh(Chair) &&
                AddMesh(Table);
    }

    ~Scene() {
        settings.Reset();
        CHECK(modules.Unregister());
    }

    bool AddMesh(const AssetId& mesh) noexcept {
        HlodMeshFacts facts(allocator);
        facts.mesh = mesh;
        facts.bounds.boxExtent = Vec3d(HalfExtent, HalfExtent, HalfExtent);
        facts.bounds.sphereRadius = facts.bounds.boxExtent.Length();
        return facts.lodScreenSizes.TryPushBack(1.0f) && facts.lodScreenSizes.TryPushBack(0.5f) &&
               facts.lodScreenSizes.TryPushBack(0.1f) && meshes.TryPushBack(Move(facts));
    }

    // actor 차례로 부른다.
    HlodSource* Add(uint64 actor, const AssetId& mesh, const AssetId& material, double x,
                    uint8 record = PlainRecord, double scale = 1.0) noexcept {
        HlodSource source(allocator);
        source.actor = Guid{9, actor};
        source.mesh = mesh;
        source.canInstance = true;
        const Vec3d extent(HalfExtent * scale, HalfExtent * scale, HalfExtent * scale);
        const Vec3d at(x, 0.0, 0.0);
        source.bounds = Box<double>(at - extent, at + extent);
        if (!source.component.TryAssign("Mesh") || !source.materials.TryPushBack(material) ||
            !source.settings.TryPushBack(record) || !AddInstance(source, x, scale) ||
            !sources.TryPushBack(Move(source))) {
            return nullptr;
        }

        return &sources[sources.Size() - 1];
    }

    static bool AddInstance(HlodSource& source, double x, double scale = 1.0) noexcept {
        Transform transform;
        transform.translation = Vec3d(x, 0.0, 0.0);
        transform.scale = Vec3d(scale, scale, scale);
        return source.instances.TryPushBack(transform.ToMatrix()).IsOk();
    }

    HlodInstancesSettings& Settings() noexcept {
        return *settings.Get<HlodInstancesSettings>();
    }

    Result<void> Build() noexcept {
        HlodBuildInput input;
        input.sources = sources.View();
        input.meshes = meshes.View();
        input.settings = &settings;
        input.visibleDistance = visibleDistance;
        out.components.Clear();
        out.filteredInstances = 0;
        return HlodInstancesBuilder().Build(allocator, input, out);
    }

    // material을 쓰는 결과다. 하나가 아니면 null이다.
    const HlodOutputComponent* Find(const AssetId& mesh, const AssetId& material) noexcept {
        const HlodOutputComponent* found = nullptr;
        for (const HlodOutputComponent& component : out.components) {
            if (component.mesh == mesh && component.materials[0] == material) {
                if (found != nullptr) {
                    return nullptr;
                }

                found = &component;
            }
        }

        return found;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    Array<HlodSource> sources;
    Array<HlodMeshFacts> meshes;
    HlodBuildOutput out;
    InstancedStruct<> settings;
    double visibleDistance = 25600.0;
    bool ready = false;
};

double PlaceOf(const Mat4d& world) noexcept {
    return world.Row(3).x;
}

} // namespace

TEST(HlodInstancesBuilder_GroupsEqualMeshes) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(1, Chair, Red, 100.0) && scene.Add(2, Chair, Blue, 200.0) &&
            scene.Add(3, Chair, Red, 300.0) && scene.Add(4, Table, Red, 400.0));
    REQUIRE(scene.Build());
    CHECK(scene.out.components.Size() == 3);

    const HlodOutputComponent* chairs = scene.Find(Chair, Red);
    REQUIRE(chairs != nullptr);
    CHECK(chairs->shape == HlodOutputShape::Instances);
    REQUIRE(chairs->instances.Size() == 2);
    CHECK(PlaceOf(chairs->instances[0]) == 100.0 && PlaceOf(chairs->instances[1]) == 300.0);
    CHECK((chairs->settings.Size() == 1 && chairs->settings[0] == PlainRecord));
    CHECK(chairs->randomSeed != 0);

    // 혼자인 정적 메시는 정적 메시로 남는다.
    const HlodOutputComponent* table = scene.Find(Table, Red);
    REQUIRE(table != nullptr);
    CHECK(table->shape == HlodOutputShape::StaticMesh && table->instances.Size() == 1);
    // 기본은 마지막 LOD다.
    CHECK(table->forcedLodModel == static_cast<int32>(StaticMeshMaxLods));
}

TEST(HlodInstancesBuilder_KeepsDifferentSettingsApart) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(1, Chair, Red, 1.0) && scene.Add(2, Chair, Red, 2.0, OtherRecord));
    HlodSource* batched = scene.Add(3, Chair, Red, 3.0);
    REQUIRE(batched != nullptr);
    batched->batching = HlodBatching::Instances;
    HlodSource* alone = scene.Add(4, Chair, Red, 4.0);
    REQUIRE(alone != nullptr);
    alone->standsAlone = true;
    REQUIRE(scene.Build());
    REQUIRE(scene.out.components.Size() == 4);
    uint32 kept = 0;
    for (const HlodOutputComponent& component : scene.out.components) {
        CHECK(component.instances.Size() == 1);
        kept += component.batching == HlodBatching::Instances ? 1 : 0;
    }

    CHECK(kept == 1);
}

TEST(HlodInstancesBuilder_KeepsInstanceValues) {
    Scene scene;
    REQUIRE(scene.ready);
    HlodSource* source = scene.Add(1, Chair, Red, 10.0);
    REQUIRE(source != nullptr);
    source->instanced = true;
    source->randomSeed = 77;
    source->customFloats = 2;
    REQUIRE(Scene::AddInstance(*source, 5.0));
    for (const float value : {1.0f, 2.0f, 3.0f, 4.0f}) {
        REQUIRE(source->customData.TryPushBack(value));
    }

    REQUIRE(scene.Build());
    REQUIRE(scene.out.components.Size() == 1);
    const HlodOutputComponent& component = scene.out.components[0];
    CHECK(component.shape == HlodOutputShape::Instances && component.randomSeed == 77);
    // PerInstanceRandom이 번호에서 나오므로 차례를 지킨다.
    REQUIRE(component.instances.Size() == 2);
    CHECK(PlaceOf(component.instances[0]) == 10.0 && PlaceOf(component.instances[1]) == 5.0);
    CHECK(component.customFloats == 2);
    REQUIRE(component.customData.Size() == 4);
    CHECK(component.customData[1] == 2.0f && component.customData[2] == 3.0f);
}

TEST(HlodInstancesBuilder_CopiesWhatCannotInstance) {
    Scene scene;
    REQUIRE(scene.ready);
    for (uint64 actor = 1; actor <= 2; ++actor) {
        HlodSource* source = scene.Add(actor, Chair, Red, 10.0);
        REQUIRE(source != nullptr);
        source->canInstance = false;
        source->type = TypeId{3, 4};
        source->instances[0].m[1] = 0.25;
    }

    REQUIRE(scene.Build());
    REQUIRE(scene.out.components.Size() == 2);
    for (const HlodOutputComponent& component : scene.out.components) {
        CHECK(component.shape == HlodOutputShape::Copy);
        CHECK((component.type == TypeId{3, 4}));
        REQUIRE(component.instances.Size() == 1);
        CHECK(component.instances[0].m[1] == 0.25);
    }
}

TEST(HlodInstancesBuilder_FiltersSmallInstances) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(1, Chair, Red, 1.0) && scene.Add(2, Chair, Red, 2.0, PlainRecord, 0.1));
    // 크기 1은 반 대각선 86.6 cm, 겉넓이 60000 cm², 부피 1000000 cm³다.
    struct Row {
        HlodInstanceFilter filter;
        float keeps;
        float drops;
    };

    for (const Row& row : {Row{HlodInstanceFilter::MinExtent, 86.0f, 87.0f},
                           Row{HlodInstanceFilter::MinArea, 59999.0f, 60001.0f},
                           Row{HlodInstanceFilter::MinVolume, 999999.0f, 1000001.0f}}) {
        scene.Settings().filter = row.filter;
        scene.Settings().filterValue = row.keeps;
        REQUIRE(scene.Build());
        CHECK(scene.out.filteredInstances == 1);
        REQUIRE(scene.out.components.Size() == 1);
        CHECK(scene.out.components[0].instances.Size() == 1);

        scene.Settings().filterValue = row.drops;
        REQUIRE(scene.Build());
        CHECK(scene.out.filteredInstances == 2 && scene.out.components.IsEmpty());
    }
}

TEST(HlodInstancesBuilder_ChoosesTheLod) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(1, Chair, Red, 1.0));
    scene.Settings().lod = HlodInstanceLod::ByDistance;
    // 반지름 86.6 cm의 화면 크기는 16/9 · 86.6 / 거리다. LOD 1은 0.5, LOD 2는 0.1보다 작을 때다.
    struct Row {
        double distance;
        int32 model;
    };

    for (const Row& row : {Row{200.0, 1}, Row{400.0, 2}, Row{1400.0, 2}, Row{1600.0, 3}}) {
        scene.visibleDistance = row.distance;
        REQUIRE(scene.Build());
        REQUIRE(scene.out.components.Size() == 1);
        CHECK(scene.out.components[0].forcedLodModel == row.model);
    }

    // Polyte 메시는 스스로 고른다. 끄면 대체 메시의 LOD를 고른다.
    scene.meshes[0].hasPolyte = true;
    REQUIRE(scene.Build());
    CHECK(scene.out.components[0].forcedLodModel == 0 && !scene.out.components[0].disallowPolyte);
    scene.Settings().allowPolyte = false;
    REQUIRE(scene.Build());
    CHECK(scene.out.components[0].forcedLodModel == 3 && scene.out.components[0].disallowPolyte);
}

TEST(HlodInstancesBuilder_RefusesBadInput) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(1, AssetId{Guid{1, 3}}, Red, 1.0));
    auto unknown = scene.Build();
    CHECK((!unknown && unknown.Error() == ErrorCode::InvalidArgument));
    scene.sources.Clear();
    REQUIRE(scene.Build());
    CHECK(scene.out.components.IsEmpty());

    HlodBuildInput input;
    auto bare = HlodInstancesBuilder().Build(scene.allocator, input, scene.out);
    CHECK((!bare && bare.Error() == ErrorCode::InvalidArgument));
}

} // namespace hlod_instances_builder_tests_file
