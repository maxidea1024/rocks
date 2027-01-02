#include "PlantBarkProject.h"

#include <AssetRuntime/FilePackageBulkStore.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.generated.h>
#include <Texture/Texture.generated.h>

#include <string.h>

namespace rocks::test::plant_export {

using namespace plant;
using namespace plant_graph_tools;

PlantBarkProject::PlantBarkProject(const char* tag, EngineVersion version) noexcept
    : PlantExportProject(tag, version) {
    AddImage(ColorPath, BarkColor, true);
    AddImage(NormalPath, Color{128, 128, 255, 255}, false);
    constexpr StringView Parameters[] = {"Albedo", "Normal Map"};
    AddMaterial(SheetMaterialPath, Parameters);
    Reopen();
}

void PlantBarkProject::AddSource(StringView path, Span<const uint8> texels, uint32 size,
                                 TextureSourceFormat format, bool isSrgb) noexcept {
    (void)Create(path, GeneratedType<Texture2D>::Id());
    Array<uint8> bytes(env.allocator);
    CHECK(bytes.TryAppend(texels));
    auto staged = service->Packages().StageBulk(Id(path), Move(bytes));
    REQUIRE(staged);
    Edit<Texture2D>(path, [&](Texture2D& texture) noexcept {
        texture.srgb = isSrgb ? 1 : 0;
        texture.source.format = format;
        texture.source.sizeX = size;
        texture.source.sizeY = size;
        texture.source.numSlices = 1;
        texture.source.bulk = staged.Value();
    });
}

void PlantBarkProject::AddImage(StringView path, Color color, bool isSrgb) noexcept {
    Array<uint8> texels(env.allocator);
    for (uint32 texel = 0; texel < 16; ++texel) {
        for (const uint8 value : {color.r, color.g, color.b, color.a}) {
            CHECK(texels.TryPushBack(value));
        }
    }

    AddSource(path, texels.View(), 4, TextureSourceFormat::RGBA8, isSrgb);
}

void PlantBarkProject::AddDeepImage(StringView path, uint16 value) noexcept {
    uint16 texels[16];
    for (uint16& texel : texels) {
        texel = value;
    }

    AddSource(path, AsBytes(Span<const uint16>(texels)), 2, TextureSourceFormat::RGBA16, false);
}

void PlantBarkProject::AddMaterial(StringView path, Span<const StringView> parameters) noexcept {
    String parent(env.allocator);
    REQUIRE(parent.TryAssign(path) && parent.TryAppend("_Parent"));
    (void)Create(parent.View(), GeneratedType<Material>::Id());
    Edit<Material>(parent.View(), [&](Material& material) noexcept {
        ObjectRegistry& registry = service->Packages().Registry();
        Allocator& allocator = registry.ObjectAllocator();
        material.graph.domain = env.Intern("Material");
        material.graph.mainGraph = Guid{1, 1};
        nodegraph::Graph main(allocator);
        main.id = material.graph.mainGraph;
        nodegraph::GraphNode output(allocator);
        output.id = Guid{2, 1};
        output.type = env.Intern("Material.Output");
        output.typeSchemaVersion = 1;
        CHECK(main.nodes.TryPushBack(Move(output)));
        for (usize index = 0; index < parameters.Size(); ++index) {
            material::TextureSampleParameter2DProperties sample(allocator);
            sample.parameterName = env.Intern(parameters[index]);
            sample.parameterId = Guid{3, index + 1};
            auto lease = env.types.AcquireValueType(
                GeneratedType<material::TextureSampleParameter2DProperties>::Id(),
                TypeKind::Struct);
            REQUIRE(lease);
            auto saved = SaveStructRecord(env.allocator, registry, service->Packages().Access(),
                                          lease.Value(), &sample);
            nodegraph::GraphNode node(allocator);
            node.id = Guid{4, index + 1};
            node.type = env.Intern("Material.TextureSampleParameter2D");
            node.typeSchemaVersion = 1;
            CHECK(saved && node.properties.bytes.TryAppend(saved.Value().View()));
            CHECK(main.nodes.TryPushBack(Move(node)));
        }

        CHECK(material.graph.graphs.TryPushBack(Move(main)));
    });

    const ObjectHandle instance = Create(path, GeneratedType<MaterialInstance>::Id());
    const ObjectHandle base = Open(parent.View());
    Edit<MaterialInstance>(path, [&](MaterialInstance& value) noexcept {
        EditorPackageSet& packages = service->Packages();
        CHECK(packages.Registry().SetReference(packages.Access(), instance, value.parent, base));
    });
}

void PlantBarkProject::AddTexture(PlantBarkStrip& strip, PlantBarkChannel channel,
                                  StringView path) noexcept {
    PlantBarkTexture texture(strip.textures.GetAllocator());
    texture.channel = channel;
    CHECK(texture.texture.TryAssign(Id(path), StringView()));
    CHECK(strip.textures.TryPushBack(Move(texture)));
}

void PlantBarkProject::FillSheet(PlantBarkSheetSettings& settings) noexcept {
    settings.resolution = PlantBarkResolution::Size512;
    CHECK(settings.material.TryAssign(Id(SheetMaterialPath), StringView()));
    PlantBarkStrip strip(settings.strips.GetAllocator());
    AddTexture(strip, PlantBarkChannel::BaseColor, ColorPath);
    AddTexture(strip, PlantBarkChannel::Normal, NormalPath);
    CHECK(settings.strips.TryPushBack(Move(strip)));
}

Guid PlantBarkProject::AddSheet(PlantTree& tree) noexcept {
    const Guid sheet = tree.document.Add("Plant.BarkSheet");
    tree.document.Connect(sheet, "Out", tree.builder, "BarkSheet");
    EditSheet(tree, sheet, [](PlantBarkSheetSettings&) noexcept {});
    SetPlantSettings<PlantMeshBuilderSettings>(
        tree.document, tree.builder, [&](PlantMeshBuilderSettings& settings) noexcept {
            REQUIRE(!settings.materials.layers.IsEmpty());
            settings.materials.layers[0].usesBarkSheet = true;
            CHECK(settings.materials.layers[0].material.TryAssign(Id(BarkPath), StringView()));
        });
    return sheet;
}

Color PlantBarkProject::Texel(StringView path, uint32 x, uint32 y) noexcept {
    Color color{};
    EditorPackageSet& packages = service->Packages();
    Read<Texture2D>(path, [&](const Texture2D& texture) noexcept {
        REQUIRE(texture.source.format == TextureSourceFormat::RGBA8 && x < texture.source.sizeX &&
                y < texture.source.sizeY);
        auto bytes = packages.Find(Id(path))->store->Read(texture.source.bulk);
        REQUIRE(bytes);
        const usize at = (static_cast<usize>(y) * texture.source.sizeX + x) * 4;
        REQUIRE(at + 4 <= bytes.Value().Size());
        color = Color{bytes.Value()[at], bytes.Value()[at + 1], bytes.Value()[at + 2],
                      bytes.Value()[at + 3]};
    });
    return color;
}

bool PlantBarkProject::Shows(StringView material, StringView texture) noexcept {
    const ObjectHandle shown = Open(texture);
    bool isShown = false;
    Read<MaterialInstance>(material, [&](const MaterialInstance& instance) noexcept {
        for (usize index = 0; index < instance.textureOverrides.Size(); ++index) {
            isShown = isShown || instance.textureOverrides[index].value.Handle() == shown;
        }
    });
    return isShown;
}

} // namespace rocks::test::plant_export
