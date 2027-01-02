#include "PlantExportProject.h"

#include "../../../../../../Source/Runtime/MeshSource/Tests/MeshSourceTestSupport.h"
#include "../Private/PlantExportContext.h"

#include <Animation/Skeleton.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/MaterialModule.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshTools/StaticMeshImport.h>
#include <NodeGraph/GraphClone.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <PlantGraph/Nodes/PlantFoliagePaletteSettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.generated.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantProfile.generated.h>
#include <Texture/Texture.generated.h>

namespace rocks::test::plant_export {

using namespace plant;
using namespace plant_graph_tools;

namespace {

constexpr uint64 RegistryNumber = 0x504c4558;
constexpr uint64 AssetNumber = 0x504c41535345;

} // namespace

PlantTree::PlantTree(PlantToolsEnv& env, AssetId bark, AssetId leaf) noexcept : document(env) {
    const Guid grower = document.Add("Plant.Grower");
    SetPlantSettings<PlantGrowerNodeSettings>(
        document, grower,
        [](PlantGrowerNodeSettings& settings) noexcept { settings.grower.growthCycles = 5; });
    builder = document.AddAfter(grower, "Plant.MeshBuilder");
    palette = document.Add("Plant.FoliagePalette");
    distributor = document.AddAfter(builder, "Plant.FoliageDistributor", "Mesh");
    document.Connect(palette, "Out", distributor, "FoliagePalette");
    SetBark(bark);
    SetLeaf(leaf);
}

void PlantTree::SetBark(AssetId bark) noexcept {
    SetPlantSettings<PlantMeshBuilderSettings>(
        document, builder, [&](PlantMeshBuilderSettings& settings) noexcept {
            REQUIRE(!settings.materials.layers.IsEmpty());
            CHECK(settings.materials.layers[0].material.TryAssign(bark, StringView()));
        });
}

void PlantTree::SetLeaf(AssetId leaf) noexcept {
    SetPlantSettings<PlantFoliagePaletteSettings>(
        document, palette, [&](PlantFoliagePaletteSettings& settings) noexcept {
            PlantPaletteEntry entry(settings.entries.GetAllocator());
            CHECK(entry.mesh.TryAssign(leaf, StringView()));
            CHECK(settings.entries.TryPushBack(Move(entry)));
        });
}

void PlantTree::RemoveNode(Guid node) noexcept {
    nodegraph::Graph& graph = document.Main();
    for (usize index = graph.edges.Size(); index > 0; --index) {
        const nodegraph::GraphEdge& edge = graph.edges[index - 1];
        if (edge.fromNode == node || edge.toNode == node) {
            CHECK(graph.edges.TryRemoveAt(index - 1));
        }
    }

    for (usize index = graph.nodes.Size(); index > 0; --index) {
        if (graph.nodes[index - 1].id == node) {
            CHECK(graph.nodes.TryRemoveAt(index - 1));
        }
    }
}

PlantExportProject::PlantExportProject(const char* tag, EngineVersion version) noexcept
    : root(tag), engineRoot(env.allocator), layout(env.allocator),
      // 파일 시스템은 배치가 정한 폴더의 철자를 쓴다.
      isPlaced(engineRoot.TryAssign(root.Root()).IsOk() && engineRoot.TryAppend("/Engine").IsOk() &&
               layout.Initialize(root.Root(), engineRoot.View()).IsOk()),
      files(env.allocator, layout.Root()), hooks(env.allocator, env.types), clock(0),
      items(env.allocator), version_(version), missing_(env.allocator) {
    ready = env.isReady && root.made && isPlaced && files.Ready() &&
            lock.Acquire(layout, 0).IsOk() && RegisterAnimationTypes(env.registration).IsOk() &&
            RegisterMaterialTypes(env.registration).IsOk() &&
            RegisterPhysicsAssetsTypes(env.registration).IsOk();
    for (const StringView folder : {"Content", "Config", "Content/Materials", "Content/Leaves",
                                    "Content/Trees", "Engine", "Engine/Content", "Engine/Config"}) {
        ready = ready && files.AddDirectory(folder);
    }

    Reopen();
    for (const StringView path : {BarkPath, OtherPath}) {
        Create(path, GeneratedType<Material>::Id());
        Save(path);
    }

    AddLeaf();
    Reopen();
}

void PlantExportProject::Reopen() noexcept {
    service.Reset();
    AssetServiceConfig config;
    config.packages.types = &env.types;
    config.packages.files = &files;
    config.packages.hooks = &hooks;
    config.packages.read.engineVersion = version_;
    config.packages.writeEngineVersion = version_;
    config.packages.registryContext = ContextId{RegistryNumber, ++openCount_};
    config.packages.registryOptions.names = &env.names;
    config.clock = &clock;
    if (!ready) {
        return;
    }

    auto made = UniquePtr<AssetService>::TryMake(env.allocator, env.allocator, layout, config);
    ready = made.IsOk();
    if (ready) {
        service = Move(made.Value());
        ready = service->Initialize().IsOk();
    }
}

ObjectHandle PlantExportProject::Create(StringView path, TypeId type) noexcept {
    if (!ready) {
        return ObjectHandle{};
    }

    EditorPackageSet& packages = service->Packages();
    auto parsed = layout.ParsePath(path);
    auto package =
        parsed ? packages.Create(parsed.Value(), type, AssetId{Guid{AssetNumber, ++madeCount_}})
               : Result<ObjectHandle>::Failure(parsed.Error());
    auto asset = package ? packages.Registry().FindChild(packages.Access(), package.Value(), "")
                         : Result<ObjectHandle>::Failure(package.Error());
    ready = asset.IsOk();
    return ready ? asset.Value() : ObjectHandle{};
}

void PlantExportProject::AddLeaf() noexcept {
    const ObjectHandle mesh = Create(LeafPath, GeneratedType<StaticMesh>::Id());
    MeshSource source(env.allocator);
    ready = ready && mesh_source_test::BuildQuad(source);
    if (!ready) {
        return;
    }

    PlantExportContext context(service->Packages(), env.allocator);
    StaticMeshImportSlot slot;
    slot.slotName = "Leaf";
    slot.importedSlotName = "Leaf";
    slot.material = Id(OtherPath);
    StaticMeshImportLod lod;
    lod.source = &source;
    StaticMeshImportSpec spec;
    spec.lods = {&lod, 1};
    spec.slots = {&slot, 1};
    ready = context
                .AddOutput(AssetId{Guid{AssetNumber, madeCount_}}, GeneratedType<StaticMesh>::Id(),
                           true)
                .IsOk() &&
            ImportStaticMesh(context, mesh, spec).IsOk();
    Save(LeafPath);
}

void PlantExportProject::AddProfile(StringView path, Span<const float> radii) noexcept {
    (void)Create(path, GeneratedType<PlantProfile>::Id());
    Edit<PlantProfile>(path, [&](PlantProfile& profile) noexcept {
        profile.radii.Clear();
        CHECK(profile.radii.TryAppend(radii));
    });
}

void PlantExportProject::AddHeights(StringView path, Span<const uint8> heights,
                                    bool isSrgb) noexcept {
    (void)Create(path, GeneratedType<Texture2D>::Id());
    Array<uint8> bytes(env.allocator);
    CHECK(bytes.TryAppend(heights));
    auto staged = service->Packages().StageBulk(Id(path), Move(bytes));
    REQUIRE(staged);
    Edit<Texture2D>(path, [&](Texture2D& texture) noexcept {
        texture.srgb = isSrgb;
        texture.source.format = TextureSourceFormat::G8;
        texture.source.sizeX = static_cast<uint32>(heights.Size());
        texture.source.sizeY = 1;
        texture.source.numSlices = 1;
        texture.source.bulk = staged.Value();
    });
}

void PlantExportProject::Put(StringView path, const PlantTree& tree) noexcept {
    ready = ready && tree.document.isReady;
    if (!Has(path)) {
        (void)Create(path, GeneratedType<PlantGraph>::Id());
    }

    if (!ready) {
        return;
    }

    Edit<PlantGraph>(path, [&](PlantGraph& graph) noexcept {
        nodegraph::GraphDocument copy(graph.document.graphs.GetAllocator());
        CHECK(nodegraph::CloneGraphDocument(tree.document.document, copy));
        graph.document = Move(copy);
    });
    Reopen();
}

void PlantExportProject::Export(StringView path, const PlantExportOptions& options) noexcept {
    items.Clear();
    const AssetId id = Id(path);
    CHECK(ExportPlantGraphs(*service, &lock, {&id, 1}, options, items));
    for (const PlantExportItem& item : items) {
        if (!item.problem.IsEmpty()) {
            printf("  %.*s\n", static_cast<int>(item.problem.ByteCount()), item.problem.Data());
        }

        for (const String& warning : item.warnings) {
            printf("  %.*s\n", static_cast<int>(warning.ByteCount()), warning.Data());
        }
    }

    Reopen();
}

const PlantExportItem& PlantExportProject::Item(usize index) noexcept {
    CHECK(index < items.Size());
    return index < items.Size() ? items[index] : missing_;
}

AssetId PlantExportProject::Id(StringView path) noexcept {
    EditorPackageSet& packages = service->Packages();
    auto parsed = layout.ParsePath(path);
    if (!parsed) {
        return AssetId{};
    }

    // 만들고 아직 저장하지 않은 것도 찾는다.
    auto owner = packages.FindPathOwner(parsed.Value(), AssetId{});
    if (owner && !owner.Value().IsNull()) {
        return owner.Value();
    }

    auto entry = service->Index().FindByPath(parsed.Value());
    return entry ? entry.Value()->id : AssetId{};
}

bool PlantExportProject::Has(StringView path) noexcept {
    return ready && !Id(path).IsNull();
}

Span<const uint8> PlantExportProject::Bytes(StringView path) noexcept {
    auto entry = service->Index().FindById(Id(path));
    return entry ? files.Bytes(entry.Value()->fileName.View()) : Span<const uint8>();
}

usize PlantExportProject::AssetCount() const noexcept {
    usize count = 0;
    for (usize index = 0; index < files.NodeCount(); ++index) {
        count += files.NodeName(index).EndsWith(".rasset") ? 1 : 0;
    }

    return count;
}

ObjectHandle PlantExportProject::Open(StringView path) noexcept {
    EditorPackageSet& packages = service->Packages();
    auto package = packages.Open(Id(path));
    auto asset = package ? packages.Registry().FindChild(packages.Access(), package.Value(), "")
                         : Result<ObjectHandle>::Failure(package.Error());
    CHECK(asset);
    return asset ? asset.Value() : ObjectHandle{};
}

void PlantExportProject::Save(StringView path) noexcept {
    if (!ready) {
        return;
    }

    EditorPackageSet& packages = service->Packages();
    const AssetId id = Id(path);
    AssetDiagnostic diagnostic;
    auto saved = packages.MarkDirty(id);
    if (saved) {
        saved = packages.Save(id, lock, EditorSaveOptions{}, nullptr, &diagnostic);
    }

    if (!saved) {
        const StringView code = AssetDiagnosticName(diagnostic.code);
        printf("  save failed: %.*s, error %d\n", static_cast<int>(code.ByteCount()), code.Data(),
               static_cast<int>(saved.Error()));
    }

    ready = saved.IsOk();
    CHECK(ready);
}

void PlantExportProject::Delete(StringView path) noexcept {
    auto entry = service->Index().FindById(Id(path));
    REQUIRE(entry);
    String file(env.allocator);
    REQUIRE(file.TryAssign("Content/") && file.TryAppend(entry.Value()->fileName.View()));
    REQUIRE(files.Has(file.View()));
    files.Remove(file.View());
    Reopen();
}

} // namespace rocks::test::plant_export
