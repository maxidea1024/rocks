#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialGraphSchema.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <MaterialSchema/MaterialTraitEnums.generated.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <MaterialSchema/Nodes/Constants/ConstantsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Constants/ConstantsNodeEnums.h>
#include <MaterialSchema/Nodes/Coordinates/CoordinatesNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Coordinates/CoordinatesNodeEnums.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <MaterialSchema/Nodes/Noise/NoiseNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Noise/NoiseNodeEnums.h>
#include <MaterialSchema/Nodes/Outputs/OutputsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Outputs/OutputsNodeEnums.h>
#include <MaterialSchema/Nodes/Parameters/ParametersNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Parameters/ParametersNodeEnums.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Vectors/VectorsNodeEnums.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 머티리얼 노드 제목 시험이다(Docs/Design/MaterialEditor 13.6절 MED76–MED77): 표의 줄마다 이름과
// 설명 줄, 이름이 빈 노드, 읽지 못하는 속성, 다른 노드의 이름을 보이는 노드.
using namespace rocks;
using namespace rocks::material;
namespace material_node_title_tests_file {

namespace {

using nodegraph::GraphNodeTitle;
using nodegraph::NodePropertyWriter;

using WriteFunction = bool (*)(NodePropertyWriter& writer);

constexpr Guid DeclarationNode{0x71, 1};
constexpr Guid TitledNode{0x71, 2};
constexpr Guid SomeAsset{0x72, 1};

struct TitleBench {
    explicit TitleBench(MaterialGraphKind kind = MaterialGraphKind::Material) noexcept
        : names(allocator), ready(static_cast<bool>(names.Initialize())),
          registry(allocator, names), catalog(allocator), schema(kind, catalog, names, allocator),
          document(allocator), view(document, registry), title(allocator) {
        ready = ready && registry.Initialize() && schema.Ready() &&
                registry.RegisterSchema(schema, ModuleLease()) &&
                catalog.RegisterGroups(registry, schema, BuiltinMaterialNodeGroups(), ModuleLease())
                    .IsOk();
        document.domain = schema.Domain();
        nodegraph::Graph main(allocator);
        main.id = Guid{1, 1};
        document.mainGraph = main.id;
        ready = ready && document.graphs.TryPushBack(Move(main));
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    // write가 적은 속성의 type 노드다. 적지 않은 필드는 기록에 없다(노드가 기본값을 읽는다).
    bool Add(Guid id, StringView type, WriteFunction write) noexcept {
        const MaterialNodeDefinition* definition = catalog.Find(Intern(type));
        if (definition == nullptr) {
            return false;
        }

        if (definition->propertiesSchema == nullptr) {
            return write == nullptr && AddRaw(id, type, {});
        }

        NodePropertyWriter writer(allocator, definition->propertiesSchema());
        if (write != nullptr && !write(writer)) {
            return false;
        }

        auto bytes = writer.Finish();
        return bytes && AddRaw(id, type, bytes.Value().View());
    }

    bool AddRaw(Guid id, StringView type, Span<const uint8> bytes) noexcept {
        nodegraph::GraphNode node(allocator);
        node.id = id;
        node.type = Intern(type);
        node.typeSchemaVersion = 1;
        // 문서의 노드는 id 오름차순이다(GraphReadView::FindNode가 이분 탐색한다).
        Array<nodegraph::GraphNode>& nodes = document.graphs[0].nodes;
        usize at = 0;
        while (at < nodes.Size() && nodegraph::CompareGuid(nodes[at].id, id) < 0) {
            ++at;
        }

        return node.properties.bytes.TryAppend(bytes) && nodes.TryInsert(Move(node), at);
    }

    // id 노드의 제목을 title에 읽는다.
    bool Read(Guid id) noexcept {
        const nodegraph::GraphNode* node = view.FindNode(document.graphs[0], id);
        return node != nullptr && ReadGraphNodeTitle(view, *node, allocator, title).IsOk();
    }

    bool Is(StringView name, StringView details) const noexcept {
        return title.name.View() == name && title.details.View() == details;
    }

    // 노드 하나를 더해 제목을 읽고 지운다.
    bool Shows(StringView type, WriteFunction write, StringView name, StringView details) noexcept {
        const bool read = Add(TitledNode, type, write) && Read(TitledNode);
        document.graphs[0].nodes.Clear();
        return read && Is(name, details);
    }

    SystemAllocator allocator;
    NamePool names;
    bool ready = false;
    nodegraph::NodeTypeRegistry registry;
    MaterialNodeCatalog catalog;
    MaterialGraphSchema schema;
    nodegraph::GraphDocument document;
    nodegraph::GraphReadView view;
    GraphNodeTitle title;
};

bool WriteColor(NodePropertyWriter& writer, StringView field, float r, float g, float b,
                float a) noexcept {
    SystemAllocator allocator;
    NodePropertyWriter color(allocator, GeneratedType<LinearColor>::Schema());
    if (!color.WriteFloat("r", r) || !color.WriteFloat("g", g) || !color.WriteFloat("b", b) ||
        !color.WriteFloat("a", a)) {
        return false;
    }

    auto bytes = color.Finish();
    return bytes &&
           writer.WriteRecord(field, GeneratedType<LinearColor>::Schema(), bytes.Value().View());
}

bool WriteAsset(NodePropertyWriter& writer, StringView field) noexcept {
    SystemAllocator allocator;
    const TypeSchema& schema = GeneratedType<MaterialAssetReference>::Schema();
    NodePropertyWriter reference(allocator, schema);
    if (!reference.WriteGuid("assetId", SomeAsset)) {
        return false;
    }

    auto bytes = reference.Finish();
    return bytes && writer.WriteRecord(field, schema, bytes.Value().View());
}

struct TitleRow {
    StringView type;
    WriteFunction write;
    StringView name;
    StringView details{};
};

// 틀린 줄은 종류와 읽은 제목을 함께 알린다.
void CheckRows(TitleBench& bench, Span<const TitleRow> rows) noexcept {
    for (const TitleRow& row : rows) {
        const bool same = bench.Shows(row.type, row.write, row.name, row.details);
        CHECK(same);
        if (!same) {
            StringBuilder<> shown(bench.allocator);
            shown << row.type << ": " << bench.title.name.View() << " | "
                  << bench.title.details.View();
            String text(bench.allocator);
            if (text.TryAssign(shown.View())) {
                test::RecordFailure(text.CStr(), __FILE__, __LINE__);
            }
        }
    }
}

} // namespace

// 값이 이름인 노드다. 자릿수는 UE와 같다(하나 4·둘과 셋 3·넷 2).
TEST(MaterialNodeTitle_Values) {
    TitleBench bench;
    REQUIRE(bench.ready);
    const TitleRow rows[] = {
        {"Material.Constant", nullptr, "0"},
        {"Material.Constant",
         [](NodePropertyWriter& writer) { return writer.WriteFloat("r", 0.123456f).IsOk(); },
         "0.1235"},
        {"Material.Constant2",
         [](NodePropertyWriter& writer) {
             return writer.WriteFloat("r", 1.0f) && writer.WriteFloat("g", 0.12345f);
         },
         "1,0.123"},
        {"Material.Constant3",
         [](NodePropertyWriter& writer) {
             return WriteColor(writer, "constant", 0.25f, 0.5f, 1.0f, 1.0f);
         },
         "0.25,0.5,1"},
        {"Material.Constant4",
         [](NodePropertyWriter& writer) {
             return WriteColor(writer, "constant", 0.25f, 0.126f, 1.0f, 0.0f);
         },
         "0.25,0.13,1,0"},
        {"Material.ConstantDouble",
         [](NodePropertyWriter& writer) { return writer.WriteDouble("value", 2.5).IsOk(); }, "2.5"},
        {"Material.StaticBool", nullptr, "Static Bool (False)"},
        {"Material.StaticBool",
         [](NodePropertyWriter& writer) { return writer.WriteBool("value", true).IsOk(); },
         "Static Bool (True)"},
        {"Material.Time", nullptr, "Time"},
        {"Material.Time",
         [](NodePropertyWriter& writer) {
             return writer.WriteBool("override_Period", true).IsOk();
         },
         "Time (Stopped)"},
        {"Material.Time",
         [](NodePropertyWriter& writer) {
             return writer.WriteBool("override_Period", true) && writer.WriteFloat("period", 2.0f);
         },
         "Time (Period of 2.00)"},
        // 켜지 않은 주기는 값이 있어도 보이지 않는다.
        {"Material.Time",
         [](NodePropertyWriter& writer) { return writer.WriteFloat("period", 2.0f).IsOk(); },
         "Time"},
        {"Material.ViewProperty", nullptr, "Field Of View"},
        {"Material.ViewProperty",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("property", ExposedViewProperty::PreExposure).IsOk();
         },
         "Pre-Exposure"},
    };

    CheckRows(bench, rows);
}

// 파라미터는 이름이 제목이고 값이 설명 줄이다.
TEST(MaterialNodeTitle_Parameters) {
    TitleBench bench;
    REQUIRE(bench.ready);
    const TitleRow rows[] = {
        {"Material.ScalarParameter",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Gloss") &&
                    writer.WriteFloat("defaultValue", 0.5f);
         },
         "'Gloss'", "Param (0.5)"},
        // 이름이 비면 종류의 이름이다.
        {"Material.ScalarParameter",
         [](NodePropertyWriter& writer) { return writer.WriteFloat("defaultValue", 0.5f).IsOk(); },
         "Scalar Parameter", "Param (0.5)"},
        {"Material.ScalarParameter",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Gloss") &&
                    writer.WriteBool("useCustomPrimitiveData", true) &&
                    writer.WriteInteger("primitiveDataIndex", 7);
         },
         "'Gloss'", "Custom Primitive Data\nIndex 7"},
        {"Material.VectorParameter",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Tint") &&
                    WriteColor(writer, "defaultValue", 1.0f, 0.5f, 0.0f, 1.0f);
         },
         "'Tint'", "Param (1,0.5,0,1)"},
        // 쓸 수 있는 칸을 넘는 성분은 N/A다.
        {"Material.VectorParameter",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Tint") &&
                    writer.WriteBool("useCustomPrimitiveData", true) &&
                    writer.WriteInteger("primitiveDataIndex", MaxCustomPrimitiveDataFloats - 2);
         },
         "'Tint'", "Custom Primitive Data\nIndex 34, 35, N/A, N/A"},
        {"Material.DoubleVectorParameter",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Origin").IsOk();
         },
         "'Origin'", "Param (0,0,0,0)"},
        {"Material.ChannelMaskParameter",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Channel") &&
                    writer.WriteEnum("maskChannel", ChannelMaskParameterColor::Blue);
         },
         "'Channel'", "Blue"},
        {"Material.StaticBoolParameter",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Wet") &&
                    writer.WriteBool("defaultValue", true);
         },
         "'Wet'", "Static Bool Param (True)"},
        {"Material.StaticSwitchParameter",
         [](NodePropertyWriter& writer) { return writer.WriteText("parameterName", "Wet").IsOk(); },
         "'Wet'", "Switch Param (False)"},
        {"Material.StaticComponentMaskParameter",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Pick") &&
                    writer.WriteBool("defaultR", true) && writer.WriteBool("defaultB", true);
         },
         "'Pick'", "Mask (R B)"},
        // 자기 제목이 없는 파라미터는 이름 아래에 종류를 적는다.
        {"Material.TextureSampleParameter2D",
         [](NodePropertyWriter& writer) { return writer.WriteText("parameterName", "Map").IsOk(); },
         "'Map'", "Param2D"},
        {"Material.TextureSampleParameter2D", nullptr, "Param2D"},
        // 컬렉션을 고르지 않은 노드는 종류의 이름이다.
        {"Material.ParameterCollectionValue",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Wind").IsOk();
         },
         "Parameter Collection Value"},
        {"Material.ParameterCollectionValue",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("parameterName", "Wind") && WriteAsset(writer, "collection");
         },
         "'Wind'", "Parameter Collection Value"},
    };

    CheckRows(bench, rows);
}

// 좌표·위치·변환이다.
TEST(MaterialNodeTitle_Coordinates) {
    TitleBench bench;
    REQUIRE(bench.ready);
    const TitleRow rows[] = {
        {"Material.TextureCoordinate", nullptr, "TexCoord[0]"},
        {"Material.TextureCoordinate",
         [](NodePropertyWriter& writer) {
             return writer.WriteInteger("coordinateIndex", 3).IsOk();
         },
         "TexCoord[3]"},
        {"Material.WorldPosition", nullptr, "Absolute World Position"},
        {"Material.WorldPosition",
         [](NodePropertyWriter& writer) {
             return writer
                 .WriteEnum("worldPositionShaderOffset",
                            WorldPositionIncludedOffsets::CameraRelativeNoOffsets)
                 .IsOk();
         },
         "Camera Relative World Position (Excluding Material Offsets)"},
        {"Material.LocalPosition", nullptr, "Local Position"},
        {"Material.LocalPosition",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("localOrigin", LocalPositionOrigin::Primitive) &&
                    writer.WriteEnum("includedOffsets", PositionIncludedOffsets::ExcludeOffsets);
         },
         "Component Local Position (Excluding Material Offsets)"},
        {"Material.LocalPosition",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("localOrigin", LocalPositionOrigin::InstancePreSkinning)
                 .IsOk();
         },
         "Pre-Skinned Local Position"},
        {"Material.ObjectPosition", nullptr, "Object Position (Absolute)"},
        {"Material.ActorPosition",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("originType", PositionOrigin::CameraRelative).IsOk();
         },
         "Actor Position (Camera Relative)"},
        {"Material.ParticlePosition", nullptr, "Particle Position (Absolute)"},
        {"Material.Bounds", nullptr, "Bounds (Instance Local)"},
        {"Material.Bounds",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("type", BoundsType::PreSkinnedLocal).IsOk();
         },
         "Bounds (Pre-Skinned Local)"},
        {"Material.TransformVector", nullptr, "Transform Vector", "Tangent Space to World Space"},
        {"Material.TransformPosition",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("transformType", PositionTransformSpace::World).IsOk();
         },
         "Transform Position", "Local Space to Absolute World Space"},
    };

    CheckRows(bench, rows);
}

// 고른 것이 뜻인 노드다.
TEST(MaterialNodeTitle_Choices) {
    TitleBench bench;
    REQUIRE(bench.ready);
    const TitleRow rows[] = {
        {"Material.ComponentMask",
         [](NodePropertyWriter& writer) {
             return writer.WriteBool("r", true) && writer.WriteBool("g", true);
         },
         "Mask (R G)"},
        {"Material.ComponentMask", nullptr, "Mask ()"},
        {"Material.Operator",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("operatorKind", OperatorKind::GreaterThan).IsOk();
         },
         "Greater Than"},
        {"Material.Noise", nullptr, "Noise", "Simplex - Texture Based"},
        {"Material.VectorNoise",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("noiseFunction", VectorNoiseFunction::CurlALU).IsOk();
         },
         "Vector Noise", "Perlin Curl"},
        {"Material.ShadingModel", nullptr, "Shading Model", "Default Lit"},
        {"Material.SceneTexture", nullptr, "SceneTexture:SceneColor"},
        {"Material.UserSceneTexture", nullptr, "User Scene Texture"},
        {"Material.UserSceneTexture",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("userSceneTexture", "Outline").IsOk();
         },
         "UserSceneTexture:Outline"},
        {"Material.TextureProperty",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("property", ExposedTextureProperty::TexelSize).IsOk();
         },
         "Texel Size"},
        {"Material.DecalBufferTexture", nullptr, "DBufferA (BaseColor)"},
        {"Material.PathTracingBufferTexture", nullptr, "Radiance (Path Tracing)"},
        {"Material.NeuralNetworkInput", nullptr, "Neural Input (Texture)"},
        {"Material.NeuralNetworkOutput",
         [](NodePropertyWriter& writer) {
             return writer.WriteEnum("neuralIndexType", NeuralIndexType::BufferIndex).IsOk();
         },
         "Neural Output (Buffer)"},
        {"Material.PerInstanceCustomData",
         [](NodePropertyWriter& writer) { return writer.WriteInteger("dataIndex", 4).IsOk(); },
         "PerInstanceCustomData[4]"},
        {"Material.PerInstanceCustomData3",
         [](NodePropertyWriter& writer) { return writer.WriteInteger("dataIndex", 4).IsOk(); },
         "PerInstanceCustomData[4, 5, 6]"},
        {"Material.SkyAtmosphereLightDirection",
         [](NodePropertyWriter& writer) { return writer.WriteInteger("lightIndex", 1).IsOk(); },
         "Sky Atmosphere Light Direction[1]"},
        // 자기 제목이 없는 노드는 종류의 이름이다.
        {"Material.Multiply", nullptr, "Multiply"},
    };

    CheckRows(bench, rows);
}

// 사용자가 적은 이름이다. 비면 종류의 이름이다.
TEST(MaterialNodeTitle_WrittenNames) {
    TitleBench bench;
    REQUIRE(bench.ready);
    const TitleRow rows[] = {
        {"Material.CustomHlsl",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("description", "Edge Glow").IsOk();
         },
         "Edge Glow"},
        {"Material.Convert",
         [](NodePropertyWriter& writer) { return writer.WriteText("nodeName", "Split").IsOk(); },
         "Split"},
        {"Material.FunctionCall", nullptr, "Unspecified Function"},
        // 함수가 있으면 이름은 편집기가 넣는다.
        {"Material.FunctionCall",
         [](NodePropertyWriter& writer) { return WriteAsset(writer, "materialFunction"); },
         "Function Call"},
    };

    CheckRows(bench, rows);

    // 입력과 출력 노드는 함수 그래프에만 있다.
    TitleBench function(MaterialGraphKind::Function);
    REQUIRE(function.ready);
    const TitleRow functionRows[] = {
        {"Material.FunctionInput",
         [](NodePropertyWriter& writer) {
             return writer.WriteText("inputName", "UVs") &&
                    writer.WriteEnum("inputType", FunctionInputType::Vector2);
         },
         "Input UVs (Vector2)"},
        {"Material.FunctionOutput",
         [](NodePropertyWriter& writer) { return writer.WriteText("outputName", "Result").IsOk(); },
         "Output Result"},
    };

    CheckRows(function, functionRows);
}

// 쓰는 노드는 선언의 이름을 보이고, 선언이 바뀌거나 없어지면 따라간다. 선언이 아닌 노드를 가리키면
// 끊어진 것이다.
TEST(MaterialNodeTitle_NamedReroutes) {
    TitleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(
        DeclarationNode, MaterialRerouteDeclarationNodeTypeName,
        [](NodePropertyWriter& writer) { return writer.WriteText("name", "Base Tint").IsOk(); }));
    REQUIRE(bench.Add(TitledNode, MaterialRerouteUsageNodeTypeName, [](NodePropertyWriter& writer) {
        return writer.WriteGuid(MaterialRerouteDeclarationField, DeclarationNode).IsOk();
    }));
    REQUIRE(bench.Read(DeclarationNode));
    CHECK(bench.Is("Base Tint", {}));
    REQUIRE(bench.Read(TitledNode));
    CHECK(bench.Is("Base Tint", {}));

    Array<nodegraph::GraphNode>& nodes = bench.document.graphs[0].nodes;
    REQUIRE(nodes.TryRemoveAt(0));
    REQUIRE(bench.Read(TitledNode));
    CHECK(bench.Is("Invalid named reroute", {}));

    REQUIRE(bench.Add(DeclarationNode, "Material.Constant", nullptr));
    REQUIRE(bench.Read(TitledNode));
    CHECK(bench.Is("Invalid named reroute", {}));

    nodes.Clear();
    REQUIRE(bench.Add(TitledNode, MaterialRerouteUsageNodeTypeName, nullptr));
    REQUIRE(bench.Read(TitledNode));
    CHECK(bench.Is("Invalid named reroute", {}));
}

// 읽지 못하는 속성은 번역이 알린다. 제목은 종류의 이름이고 읽기는 성공한다.
TEST(MaterialNodeTitle_BrokenProperties) {
    TitleBench bench;
    REQUIRE(bench.ready);
    const uint8 broken[] = {1, 2, 3};
    REQUIRE(bench.AddRaw(TitledNode, "Material.ScalarParameter", broken));
    REQUIRE(bench.Read(TitledNode));
    CHECK(bench.Is("Scalar Parameter", {}));
}

} // namespace material_node_title_tests_file
