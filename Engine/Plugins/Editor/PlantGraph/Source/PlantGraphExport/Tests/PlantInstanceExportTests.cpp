// 식물 그래프의 인스턴스를 내보내는 시험이다(Docs/Design/Foliage 21.9절).
#include "PlantBarkProject.h"

#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Material/MaterialInstance.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraphInstance.generated.h>

namespace rocks::test::plant_instance_export {

using namespace plant;
using namespace plant_export;

namespace {

constexpr StringView TallPath = "/Game/Trees/Tall";
constexpr StringView TallMesh = "/Game/Trees/Tall_Mesh";
constexpr StringView OakMesh = "/Game/Trees/Oak_Mesh";
constexpr StringView TallMaterial = "/Game/Trees/Sheet_Tall";
constexpr StringView TallColor = "/Game/Trees/Tall_Bark_BaseColor";
constexpr Guid LeavesId{1, 2};
constexpr Guid WidthId{1, 3};

template <class T>
Guid FieldOf(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

// path의 그래프가 node의 필드를 밖으로 내게 한다.
void AddParameter(PlantExportProject& project, Guid id, PlantParameterType type, Guid node,
                  Guid field, double number) noexcept {
    project.Edit<PlantGraph>(OakPath, [&](PlantGraph& graph) noexcept {
        Allocator& allocator = graph.parameters.GetAllocator();
        PlantGraphParameter added(allocator);
        added.id = id;
        added.type = type;
        added.number = number;
        added.maximum = 4096;
        PlantParameterTarget target(allocator);
        target.node = node;
        PropertyBindingSegment segment;
        segment.field = field;
        CHECK(target.path.TryPushBack(segment) && added.targets.TryPushBack(Move(target)) &&
              graph.parameters.TryPushBack(Move(added)));
    });
    project.Reopen();
}

template <class Fill>
void PutInstance(PlantExportProject& project, StringView path, Fill&& fill) noexcept {
    const AssetId graph = project.Id(OakPath);
    project.Make(path, GeneratedType<PlantGraphInstance>::Id());
    project.Edit<PlantGraphInstance>(path, [&](PlantGraphInstance& instance) noexcept {
        CHECK(instance.graph.TryAssign(graph, StringView()));
        fill(instance);
    });
    project.Reopen();
}

void Override(PlantGraphInstance& instance, Guid id, PlantParameterType type,
              double number) noexcept {
    PlantParameterOverride value(instance.overrides.GetAllocator());
    value.id = id;
    value.type = type;
    value.number = number;
    CHECK(instance.overrides.TryPushBack(Move(value)));
}

bool Tells(const PlantExportItem& item, StringView text) noexcept {
    for (const String& warning : item.warnings) {
        if (warning.View().Contains(text)) {
            return true;
        }
    }

    return false;
}

AssetId ParentOf(PlantExportProject& project, StringView path) noexcept {
    AssetId found;
    const ObjectHandle object = project.Open(path);
    EditorPackageSet& packages = project.service->Packages();
    ObjectHandle parent{};
    project.Read<MaterialInstance>(
        path, [&](const MaterialInstance& value) noexcept { parent = value.parent.Handle(); });
    (void)object;
    auto package = packages.Registry().GetOutermost(packages.Access(), parent);
    if (package && packages.FindByPackage(package.Value()) != nullptr) {
        found = packages.FindByPackage(package.Value())->id;
    }

    return found;
}

// 색과 노멀의 시트를 쓰고, 잎을 켜는 값과 시트의 칸 사이의 값을 낸 나무다.
struct InstanceScene {
    explicit InstanceScene(const char* tag) noexcept : project(tag), tree(project.Tree()) {
        sheet = project.AddSheet(tree);
        exported = tree.AddExport([](PlantExportSettings&) noexcept {});
        project.Put(OakPath, tree);
        AddParameter(project, LeavesId, PlantParameterType::Toggle, exported,
                     FieldOf<PlantExportSettings>("exportFoliage"), 1);
    }

    PlantBarkProject project;
    PlantTree tree;
    Guid sheet;
    Guid exported;
};

} // namespace

// 인스턴스는 제 값으로 다른 메시를 만들고 기록도 따로 남긴다. 그래프의 것은 그대로다.
TEST(PlantInstanceExport_MakesItsOwnMesh) {
    PlantExportProject project("plant-instance");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid exported = tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    AddParameter(project, LeavesId, PlantParameterType::Toggle, exported,
                 FieldOf<PlantExportSettings>("exportFoliage"), 1);
    project.Export(OakPath);
    CHECK(project.Item().attachments > 0);
    const AssetId oak = project.Id(OakMesh);

    PutInstance(project, TallPath, [](PlantGraphInstance& instance) noexcept {
        Override(instance, LeavesId, PlantParameterType::Toggle, 0);
        // 그래프에 없는 값은 쓰이지 않고 남는다.
        Override(instance, Guid{9, 9}, PlantParameterType::Number, 5);
    });
    project.Export(TallPath);
    CHECK(project.Item().state == PlantExportState::Written && project.Item().attachments == 0);
    CHECK(project.Item().graph == project.Id(TallPath) && project.Has(TallMesh));
    CHECK(project.Id(OakMesh) == oak && project.Id(TallMesh) != oak);
    const AssetId tall = project.Id(TallPath);
    project.Read<PlantGraphInstance>(TallPath, [&](const PlantGraphInstance& value) noexcept {
        REQUIRE(value.exports.Size() == 1);
        CHECK(value.exports[0].graph == tall.value && value.overrides.Size() == 2);
    });
    project.Read<PlantGraph>(OakPath, [&](const PlantGraph& graph) noexcept {
        REQUIRE(graph.exports.Size() == 1);
        CHECK(graph.exports[0].mesh.asset == oak);
    });
    project.Export(TallPath);
    CHECK(project.Item().state == PlantExportState::Unchanged);
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Unchanged);
}

// 폴더와 접미사를 적으면 그것을 쓴다. 이름이 있는 노드에도 붙는다.
TEST(PlantInstanceExport_NamesWhatItMakes) {
    PlantExportProject project("plant-instance-name");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Far") && settings.folder.TryAssign("/Game/Leaves"));
    });
    project.Put(OakPath, tree);
    PutInstance(project, TallPath, [](PlantGraphInstance& instance) noexcept {
        CHECK(instance.outputFolder.TryAssign("/Game/Materials") &&
              instance.outputSuffix.TryAssign("Big"));
    });
    project.Export(TallPath, {.isCheck = true});
    CHECK(project.items.Size() == 2);
    CHECK(project.Item(0).meshPath.View() == "/Game/Materials/Oak_Big_Mesh");
    CHECK(project.Item(1).meshPath.View() == "/Game/Materials/Far_Big");
}

// 범위를 벗어난 값과 형식이 바뀐 값은 알리고 내보낸다.
TEST(PlantInstanceExport_TellsAboutItsValues) {
    PlantExportProject project("plant-instance-values");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid exported = tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    AddParameter(project, LeavesId, PlantParameterType::Toggle, exported,
                 FieldOf<PlantExportSettings>("exportFoliage"), 1);
    PutInstance(project, TallPath, [](PlantGraphInstance& instance) noexcept {
        Override(instance, LeavesId, PlantParameterType::Number, 0);
    });
    project.Export(TallPath);
    CHECK(project.Item().state == PlantExportState::Written && project.Item().attachments > 0);
    CHECK(Tells(project.Item(), "The type of a parameter changed"));

    // 그래프를 정하지 않았다.
    project.Edit<PlantGraphInstance>(TallPath, [](PlantGraphInstance& instance) noexcept {
        CHECK(instance.graph.TryAssign(AssetId{}, StringView()));
    });
    project.Reopen();
    const uint32 writes = project.files.WriteCalls();
    project.Export(TallPath);
    CHECK(project.Item().state == PlantExportState::Failed &&
          project.Item().problem.View().Contains("no plant graph"));
    CHECK(project.files.WriteCalls() == writes);
}

// 다른 그래프나 인스턴스가 만든 메시는 덮지 않는다.
TEST(PlantInstanceExport_RefusesTheMeshOfAnother) {
    PlantExportProject project("plant-instance-owner");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Tree_Tall"));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Written);

    PlantTree named = project.Tree();
    (void)named.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Tree_Tall"));
    });
    project.Put("/Game/Trees/Other", named);
    project.Export("/Game/Trees/Other");
    CHECK(project.Item().issue == PlantExportIssue::UsedByAnother);

    // 만든 노드를 지우면 막지 않는다.
    PlantTree bare = project.Tree();
    project.Put(OakPath, bare);
    project.Export("/Game/Trees/Other");
    CHECK(project.Item().state == PlantExportState::Written);
}

// 시트가 그래프와 같으면 그래프의 머티리얼을 함께 쓴다.
TEST(PlantInstanceExport_SharesTheSameBark) {
    InstanceScene scene("plant-instance-shared");
    PlantBarkProject& project = scene.project;
    REQUIRE(project.ready);
    PutInstance(project, TallPath, [](PlantGraphInstance& instance) noexcept {
        Override(instance, LeavesId, PlantParameterType::Toggle, 0);
    });
    project.Export(TallPath);
    CHECK(project.items.Size() == 1 && project.Item().state == PlantExportState::Written);
    CHECK(Tells(project.Item(), "has not baked it yet"));
    CHECK(!project.Has(TallMaterial) && !project.Has(TallColor));
    project.Export(OakPath);
    project.Export(TallPath);
    CHECK(project.Item().state == PlantExportState::Unchanged && project.Item().warnings.IsEmpty());
}

// 시트가 다르면 그래프의 머티리얼을 부모로 하는 제 머티리얼에 굽는다.
TEST(PlantInstanceExport_BakesItsOwnBark) {
    InstanceScene scene("plant-instance-bark");
    PlantBarkProject& project = scene.project;
    REQUIRE(project.ready);
    AddParameter(project, WidthId, PlantParameterType::Material, scene.sheet,
                 FieldOf<PlantBarkSheetSettings>("material"), 0);
    const AssetId sheetMaterial = project.Id(SheetMaterialPath);
    project.Edit<PlantGraph>(OakPath, [&](PlantGraph& graph) noexcept {
        CHECK(graph.parameters[1].object.TryAssign(sheetMaterial, StringView()));
    });
    const StringView names[] = {"Albedo", "Normal Map"};
    project.AddMaterial("/Game/Materials/Birch", names);
    project.Reopen();
    project.Export(OakPath);
    CHECK(project.Shows(SheetMaterialPath, BakedColorPath));
    const AssetId birch = project.Id("/Game/Materials/Birch");
    constexpr StringView Own = "/Game/Trees/Birch_Tall";
    PutInstance(project, TallPath, [&](PlantGraphInstance& instance) noexcept {
        PlantParameterOverride value(instance.overrides.GetAllocator());
        value.id = WidthId;
        value.type = PlantParameterType::Material;
        CHECK(value.object.TryAssign(birch, StringView()) &&
              instance.overrides.TryPushBack(Move(value)));
    });

    const uint32 writes = project.files.WriteCalls();
    project.Export(TallPath, {.isCheck = true});
    CHECK(project.Item(0).state == PlantExportState::Planned &&
          project.Item(1).state == PlantExportState::Planned);
    CHECK(project.files.WriteCalls() == writes && !project.Has(Own));

    project.Export(TallPath);
    CHECK(project.items.Size() == 2 && project.Item(0).state == PlantExportState::Written &&
          project.Item(1).state == PlantExportState::Written);
    REQUIRE(project.Has(Own) && project.Has(TallColor));
    const AssetId own = project.Id(Own);
    CHECK(ParentOf(project, Own) == birch);
    CHECK(project.Shows(Own, TallColor) && project.Shows(SheetMaterialPath, BakedColorPath));
    CHECK(!project.Shows("/Game/Materials/Birch", TallColor));
    project.Read<SkeletalMesh>(TallMesh, [&](const SkeletalMesh&) noexcept {});
    bool isUsed = false;
    auto entry = project.service->Index().FindById(project.Id(TallMesh));
    REQUIRE(entry);
    for (const PackageDependencyEntry& used : entry.Value()->dependencies) {
        isUsed = isUsed || used.asset == own;
        CHECK(used.asset != birch);
    }

    CHECK(isUsed);
    project.Export(TallPath);
    CHECK(project.Item(0).state == PlantExportState::Unchanged &&
          project.Item(1).state == PlantExportState::Unchanged);

    // 지운 머티리얼은 같은 번호로 다시 만든다.
    project.Delete(Own);
    project.Export(TallPath);
    CHECK(project.Item(0).state == PlantExportState::Written && project.Id(Own) == own);

    // 다른 머티리얼을 고르면 부모가 바뀐다.
    project.AddMaterial("/Game/Materials/Pine", names);
    project.Reopen();
    const AssetId pine = project.Id("/Game/Materials/Pine");
    project.Edit<PlantGraphInstance>(TallPath, [&](PlantGraphInstance& instance) noexcept {
        CHECK(instance.overrides[0].object.TryAssign(pine, StringView()));
    });
    project.Reopen();
    project.Export(TallPath);
    CHECK(project.Item(0).state == PlantExportState::Written && project.Id(Own) == own);
    CHECK(ParentOf(project, Own) == pine && project.Shows(Own, TallColor));
}

// 그 이름의 다른 머티리얼은 덮지 않는다.
TEST(PlantInstanceExport_NeverReplacesAMaterial) {
    InstanceScene scene("plant-instance-material");
    PlantBarkProject& project = scene.project;
    REQUIRE(project.ready);
    AddParameter(project, WidthId, PlantParameterType::Material, scene.sheet,
                 FieldOf<PlantBarkSheetSettings>("material"), 0);
    const StringView names[] = {"Albedo"};
    project.AddMaterial("/Game/Materials/Birch", names);
    project.AddMaterial("/Game/Trees/Birch_Tall", names);
    project.Reopen();
    const AssetId birch = project.Id("/Game/Materials/Birch");
    PutInstance(project, TallPath, [&](PlantGraphInstance& instance) noexcept {
        PlantParameterOverride value(instance.overrides.GetAllocator());
        value.id = WidthId;
        value.type = PlantParameterType::Material;
        CHECK(value.object.TryAssign(birch, StringView()) &&
              instance.overrides.TryPushBack(Move(value)));
    });
    const uint32 writes = project.files.WriteCalls();
    project.Export(TallPath);
    CHECK(project.Item(0).issue == PlantExportIssue::NotOurs &&
          project.Item(1).state == PlantExportState::Failed);
    CHECK(project.files.WriteCalls() == writes);
}

} // namespace rocks::test::plant_instance_export
