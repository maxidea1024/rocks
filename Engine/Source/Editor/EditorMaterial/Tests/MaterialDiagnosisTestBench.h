#pragma once

#include "../Private/MaterialDiagnosis.h"
#include "../Private/NodeTitles/MaterialAssetTitles.h"
#include "MaterialNodeAssetsTestBench.h"
#include "MaterialShaderResultTestBench.h"

#include <Base/Compiler.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <TestSupport/Test.h>

// 머티리얼 하나를 진단하는 시험의 문서와 셰이더 결과다(Docs/Design/MaterialEditor 11장).
#if ROCKS_WITH_EDITOR_DATA

namespace material_diagnosis_test {

using namespace material_node_assets_test;
using editor::MaterialAssetTitles;
using editor::MaterialDiagnosis;
using rocks::material_shader_result_test::ShaderResultBench;

inline constexpr uint64 DiagnosedMaterialId = 4320;
inline constexpr Guid DiagnosedOutput{0x4e46, 1};
inline constexpr Guid DiagnosedNormalize{0x4e46, 2};
inline constexpr Guid DiagnosedConstant{0x4e46, 3};
inline constexpr Guid DiagnosedCall{0x4e46, 4};
inline constexpr Guid DiagnosedTexture{0x4e46, 5};
inline constexpr Guid DiagnosedLoose{0x4e46, 6};
inline constexpr Guid DiagnosedCustom{0x4e46, 7};
inline constexpr Guid DiagnosedSum{0x4e46, 8};
inline constexpr Guid DiagnosedCopy{0x4e46, 9};
inline constexpr Guid DiagnosedParameter{0x4e46, 10};
inline constexpr StringView BrokenCode = "return UnknownValue;";
inline constexpr StringView EmissivePin = "EmissiveColor";
inline constexpr StringView OffsetPin = "WorldPositionOffset";
inline constexpr uint32 TextureCoordinateComponents = 2;

struct DiagnosisBench {
    DiagnosisBench() noexcept {
        ok = Make();
    }

    ~DiagnosisBench() {
        diagnosis.Reset();
    }

    bool Make() noexcept {
        if (!nodes.ok || !nodes.MakeAsset<Material>("M_Diagnosed", DiagnosedMaterialId)) {
            return false;
        }

        material = RepresentativeOf(*nodes.set, DiagnosedMaterialId);
        const bool filled =
            WithBorrow<Material>(nodes.set->Registry(), material, [&](Material& value) noexcept {
                value.graph.domain = nodes.Intern(rocks::material::MaterialDomainName);
                value.graph.mainGraph = NodeAssetsGraph;
                value.graph.graphs.Clear();
                Graph main(nodes.set->Registry().ObjectAllocator());
                main.id = NodeAssetsGraph;
                return value.graph.graphs.TryPushBack(Move(main)).IsOk();
            });
        auto named = UniquePtr<MaterialAssetTitles>::TryMake(
            nodes.env.allocator, nodes.env.allocator,
            MaterialAssetTitles::Sources{.index = nodes.project.index,
                                         .packages = *nodes.set,
                                         .catalog = nodes.catalog.Catalog()});
        if (!named) {
            return false;
        }

        titles = Move(named.Value());
        auto made = UniquePtr<MaterialDiagnosis>::TryMake(
            nodes.env.allocator, nodes.env.allocator,
            MaterialDiagnosis::Sources{.packages = *nodes.set,
                                       .catalog = nodes.catalog,
                                       .material = material,
                                       .shaders = &shaders.table,
                                       .titles = titles.Get()});
        if (!filled || !made) {
            return false;
        }

        diagnosis = Move(made.Value());
        return Add(DiagnosedOutput, rocks::material::MaterialOutputNodeTypeName);
    }

    // 머티리얼의 주 그래프를 고치고 패키지에 알린다.
    template <typename Edit>
    bool Change(Edit&& edit) noexcept {
        return WithBorrow<Material>(
                   nodes.set->Registry(), material,
                   [&](Material& value) noexcept { return edit(value.graph.graphs[0]); }) &&
               nodes.set->MarkDirty(FixedId(DiagnosedMaterialId));
    }

    bool Add(Guid id, StringView type) noexcept {
        return Add(id, type, nodes.Record(type));
    }

    bool Add(Guid id, StringView type, const Array<uint8>& properties) noexcept {
        GraphNode node(nodes.set->Registry().ObjectAllocator());
        node.id = id;
        node.type = nodes.Intern(type);
        node.typeSchemaVersion = 1;
        return node.properties.bytes.TryAppend(properties.View()) &&
               Change([&](Graph& graph) noexcept {
                   return graph.nodes.TryPushBack(Move(node)).IsOk();
               });
    }

    bool Wire(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        return Change([&](Graph& graph) noexcept {
            return graph.edges.TryPushBack(NodeAssetsBench::Edge(from, fromPin, to, toPin)).IsOk();
        });
    }

    bool Remove(Guid id) noexcept {
        return Change([&](Graph& graph) noexcept {
            for (usize index = 0; index < graph.nodes.Size(); ++index) {
                if (graph.nodes[index].id == id) {
                    return graph.nodes.TryRemoveAt(index).IsOk();
                }
            }

            return false;
        });
    }

    // 기본값이 value인 scalar 파라미터의 속성이다. 파라미터 id는 늘 같다.
    Array<uint8> ParameterRecord(float value) noexcept {
        constexpr StringView Type = "Material.ScalarParameter";
        const material::MaterialNodeDefinition* definition =
            nodes.catalog.Catalog().Find(nodes.Intern(Type));
        NodePropertyWriter writer(nodes.env.allocator, definition->propertiesSchema());
        CHECK(writer.WriteText("parameterName", "Strength"));
        CHECK(writer.WriteGuid("parameterId", DiagnosedParameter));
        CHECK(writer.WriteFloat("defaultValue", value));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(nodes.env.allocator);
    }

    bool SetProperties(Guid id, const Array<uint8>& properties) noexcept {
        return Change([&](Graph& graph) noexcept {
            for (GraphNode& node : graph.nodes) {
                if (node.id == id) {
                    node.properties.bytes.Clear();
                    return node.properties.bytes.TryAppend(properties.View()).IsOk();
                }
            }

            return false;
        });
    }

    // HLSL이 code인 Custom 노드의 속성이다.
    Array<uint8> CustomRecord(StringView code) noexcept {
        const material::MaterialNodeDefinition* definition =
            nodes.catalog.Catalog().Find(nodes.Intern("Material.CustomHlsl"));
        NodePropertyWriter writer(nodes.env.allocator, definition->propertiesSchema());
        CHECK(writer.WriteText("code", code));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(nodes.env.allocator);
    }

    // HLSL이 code인 Custom 노드를 Emissive에 잇는다.
    bool AddCustom(StringView code) noexcept {
        return Add(DiagnosedCustom, "Material.CustomHlsl", CustomRecord(code)) &&
               Wire(DiagnosedCustom, nodes.Intern("Result"), DiagnosedOutput,
                    nodes.Intern(EmissivePin));
    }

    // 함수 asset 안에 HLSL이 code인 Custom 노드를 두고 출력 to에 잇는다.
    bool AddFunctionCustom(uint64 asset, StringView code, Guid to) noexcept {
        constexpr StringView Type = "Material.CustomHlsl";
        const material::MaterialNodeDefinition* definition =
            nodes.catalog.Catalog().Find(nodes.Intern(Type));
        NodePropertyWriter writer(nodes.env.allocator, definition->propertiesSchema());
        auto bytes = writer.WriteText("code", code)
                         ? writer.Finish()
                         : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        return bytes &&
               WithBorrow<MaterialFunction>(
                   nodes.set->Registry(), RepresentativeOf(*nodes.set, asset),
                   [&](MaterialFunction& function) noexcept {
                       GraphNode node(nodes.set->Registry().ObjectAllocator());
                       node.id = DiagnosedCustom;
                       node.type = nodes.Intern(Type);
                       node.typeSchemaVersion = 1;
                       return node.properties.bytes.TryAppend(bytes.Value().View()) &&
                              function.graph.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
                   }) &&
               WireFunction(asset, DiagnosedCustom, to);
    }

    // Constant → 함수 입력 둘, 함수 출력 첫째 → Emissive다.
    bool AddCall(uint64 function, const NodeAssetsBench::PinPair& inputs, Guid output) noexcept {
        const Name result = nodes.Intern("Result");
        return Add(DiagnosedConstant, "Material.Constant") &&
               Add(DiagnosedCall, "Material.FunctionCall", nodes.CallRecord(function)) &&
               Wire(DiagnosedConstant, result, DiagnosedCall, nodes.Pin(inputs.first.id)) &&
               Wire(DiagnosedConstant, result, DiagnosedCall, nodes.Pin(inputs.second.id)) &&
               Wire(DiagnosedCall, nodes.Pin(output), DiagnosedOutput, nodes.Intern(EmissivePin));
    }

    // 함수 asset의 입력 from을 출력 to에 잇는다.
    bool WireFunction(uint64 asset, Guid from, Guid to) noexcept {
        return WithBorrow<MaterialFunction>(
                   nodes.set->Registry(), RepresentativeOf(*nodes.set, asset),
                   [&](MaterialFunction& function) noexcept {
                       return function.graph.graphs[0]
                           .edges
                           .TryPushBack(NodeAssetsBench::Edge(from, nodes.Intern("Result"), to,
                                                              nodes.Intern("A")))
                           .IsOk();
                   }) &&
               nodes.set->MarkDirty(FixedId(asset));
    }

    NodeAssetsBench nodes;
    ShaderResultBench shaders;
    ObjectHandle material;
    UniquePtr<MaterialAssetTitles> titles;
    UniquePtr<MaterialDiagnosis> diagnosis;
    bool ok = false;
};

} // namespace material_diagnosis_test

#endif // ROCKS_WITH_EDITOR_DATA
