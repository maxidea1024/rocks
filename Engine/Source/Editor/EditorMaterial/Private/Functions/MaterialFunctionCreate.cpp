#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionCreate.h"

#include "../GraphTools/MaterialNodeDraft.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/GraphEditing/NewGraphDocument.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

using material::BlendInputRelevance;
using material::MaterialFunctionUsage;

// 한 번 적용이라 값에 뜻이 없는 mutator 출처 번호다.
constexpr uint64 NewFunctionSource = 1;

constexpr Vec2 OutputPosition{200.0f, 300.0f};

// 레이어와 혼합이 처음 갖는 입력이다. 이름과 자리는 UE와 같다.
struct NewLayerInput {
    MaterialFunctionUsage usage = MaterialFunctionUsage::Layer;
    StringView name;
    Vec2 position{};
    BlendInputRelevance relevance = BlendInputRelevance::General;
};

// 위 레이어가 아래에 선다(섞기 노드의 B와 나란하다 — UE).
constexpr NewLayerInput NewLayerInputs[] = {
    {MaterialFunctionUsage::Layer, "Material Attributes", {-350.0f, 300.0f}},
    {MaterialFunctionUsage::LayerBlend, "Top Layer", {-300.0f, 400.0f}, BlendInputRelevance::Top},
    {MaterialFunctionUsage::LayerBlend,
     "Bottom Layer",
     {-300.0f, 200.0f},
     BlendInputRelevance::Bottom},
};

// 새 입력 노드의 속성을 레이어의 입력으로 바꾼다.
Result<void> WriteLayerInput(Allocator& allocator, const NewLayerInput& input,
                             MaterialNodeDraft& draft) noexcept {
    const TypeSchema& schema = draft.definition->propertiesSchema();
    Array<uint8>& bytes = draft.node.properties.bytes;
    auto reader = nodegraph::NodePropertyReader::Open(allocator, bytes.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    Result<void> written = writer.WriteText("inputName", input.name);
    if (written) {
        written = writer.WriteEnum("inputType", material::FunctionInputType::MaterialAttributes);
    }

    if (written) {
        written = writer.WriteBool("usePreviewValueAsDefault", true);
    }

    if (written && input.relevance != BlendInputRelevance::General) {
        written = writer.WriteEnum("blendInputRelevance", input.relevance);
    }

    const StringView replaced[] = {"inputName", "inputType", "usePreviewValueAsDefault",
                                   "blendInputRelevance"};
    if (written) {
        written = writer.CopyFieldsExcept(reader.Value(), replaced);
    }

    if (!written) {
        return written;
    }

    auto record = writer.Finish();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    bytes = Move(record.Value());
    return Result<void>::Success();
}

Result<void> AddFunctionNodes(const MaterialCookCatalog& catalog, MaterialFunctionUsage usage,
                              nodegraph::GraphDocument& document,
                              nodegraph::GraphDocumentLayout& layout) noexcept {
    Allocator& allocator = document.graphs.GetAllocator();
    const nodegraph::NodeTypeRegistry& registry = catalog.Registry();
    nodegraph::RandomGraphIdSource ids;
    nodegraph::GraphMutator mutator(document, layout, registry, ids);
    if (auto initialized = mutator.Initialize(); !initialized) {
        return initialized;
    }

    const nodegraph::GraphReadView view(document, registry);
    const MaterialGraphEditContext context{.view = view,
                                           .layout = layout,
                                           .catalog = catalog.Catalog(),
                                           .ids = ids,
                                           .allocator = allocator,
                                           .graph = document.mainGraph};
    nodegraph::GraphCommandList commands(allocator);
    const auto add = [&](StringView type, Vec2 position,
                         const NewLayerInput* input) noexcept -> Result<void> {
        MaterialNodeDraft draft(allocator);
        Result<void> made = MakeMaterialNodeDraft(context, type, position, draft);
        if (made && input != nullptr) {
            made = WriteLayerInput(allocator, *input, draft);
        }

        if (!made) {
            return made;
        }

        return commands.InsertNode(document.mainGraph, draft.node, draft.layout);
    };
    const StringView output = usage == MaterialFunctionUsage::General
                                  ? material::MaterialFunctionOutputNodeTypeName
                                  : material::MaterialLayerOutputNodeTypeName;
    if (auto added = add(output, OutputPosition, nullptr); !added) {
        return added;
    }

    for (const NewLayerInput& input : NewLayerInputs) {
        if (input.usage != usage) {
            continue;
        }

        if (auto added = add(material::MaterialFunctionInputNodeTypeName, input.position, &input);
            !added) {
            return added;
        }
    }

    auto applied = mutator.Execute(NewFunctionSource, mutator.Revision(), commands);
    return applied ? Result<void>::Success() : Result<void>::Failure(applied.Error());
}

} // namespace

Result<void> FillNewMaterialFunctionGraph(const MaterialCookCatalog& catalog,
                                          MaterialFunctionUsage usage,
                                          nodegraph::GraphDocument& document,
                                          nodegraph::GraphDocumentLayout& layout) noexcept {
    if (auto empty = FillNewGraphDocument(catalog.Registry(), material::MaterialFunctionDomainName,
                                          NewGraphContent::Empty, document, layout);
        !empty) {
        return empty;
    }

    auto added = AddFunctionNodes(catalog, usage, document, layout);
    if (!added) {
        document.graphs.Clear();
        document.mainGraph = Guid{};
        document.domain = Name{};
        layout.graphs.Clear();
    }

    return added;
}

Result<void> FillNewMaterialFunction(const MaterialCookCatalog& catalog,
                                     MaterialFunctionUsage usage,
                                     const AssetCreateInitArgs& args) noexcept {
    const auto fail = [&args](ErrorCode error) noexcept {
        if (args.failure != nullptr) {
            *args.failure = AssetDiagnostic{};
            args.failure->error = error;
            args.failure->asset = args.asset;
        }

        return Result<void>::Failure(error);
    };

    ObjectRegistry& objects = args.packages.Registry();
    // 그래프 Name은 패키지의 pool로 저장된다.
    if (objects.Names() != &catalog.Registry().Names()) {
        return fail(ErrorCode::InvalidArgument);
    }

    auto borrowed = objects.ResolveForWrite<MaterialFunction>(args.packages.Access(), args.object);
    if (!borrowed) {
        return fail(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return fail(pointer.Error());
    }

    MaterialFunction& function = *pointer.Value();
    if (auto filled = FillNewMaterialFunctionGraph(catalog, usage, function.graph, function.layout);
        !filled) {
        return fail(filled.Error());
    }

    function.usage = usage;
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
