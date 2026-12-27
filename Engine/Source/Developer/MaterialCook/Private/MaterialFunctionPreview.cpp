#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <MaterialCook/MaterialFunctionPreview.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphNameOrder.h>
#include <Object/ObjectRegistry.h>

// 함수를 보이는 임시 머티리얼 만들기다(Docs/Design/MaterialEditor 15.6절).
namespace rocks {

bool IsFunctionPreviewGraph(const nodegraph::GraphDocument& document,
                            const NamePool& names) noexcept {
    auto function = names.TryFind(material::MaterialFunctionOutputNodeTypeName);
    auto layer = names.TryFind(material::MaterialLayerOutputNodeTypeName);
    if (!function && !layer) {
        return false;
    }

    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if ((function && node.type == function.Value()) ||
                (layer && node.type == layer.Value())) {
                return true;
            }
        }
    }

    return false;
}

#if ROCKS_WITH_EDITOR_DATA
namespace material_function_preview_file {

namespace {

bool HasNode(const nodegraph::GraphDocument& document, Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return true;
            }
        }
    }

    return false;
}

// 주 그래프에 결과 노드를 더한다(노드는 id 순이다).
Result<void> AddMaterialOutput(NamePool& names, nodegraph::GraphDocument& document) noexcept {
    nodegraph::Graph* main = nullptr;
    for (nodegraph::Graph& graph : document.graphs) {
        main = graph.id == document.mainGraph ? &graph : main;
    }

    if (main == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto type = names.TryIntern(material::MaterialOutputNodeTypeName);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    nodegraph::GraphNode node(main->nodes.GetAllocator());
    node.id = FunctionPreviewOutputNode;
    while (HasNode(document, node.id)) {
        ++node.id.low;
    }

    node.type = type.Value();
    node.typeSchemaVersion = 1;
    usize at = 0;
    while (at < main->nodes.Size() && nodegraph::CompareGuid(main->nodes[at].id, node.id) < 0) {
        ++at;
    }

    return main->nodes.TryInsert(Move(node), at);
}

} // namespace

} // namespace material_function_preview_file

material::MaterialTraitsDesc MakeFunctionPreviewTraits(const MaterialFunction& function) noexcept {
    material::MaterialTraitsDesc traits;
    traits.shadingModel = material::ShadingModelPreset::Unlit;
    traits.domain = function.previewMaterialDomain;
    traits.blendMode = function.previewBlendMode;
    return traits;
}

Result<void> BuildFunctionPreviewMaterial(const MaterialCookGatherContext& context,
                                          ObjectHandle function, ObjectHandle material) noexcept {
    using namespace material_function_preview_file;
    if (context.registry == nullptr || context.opener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *context.registry;
    NamePool& names = *registry.Names();
    nodegraph::GraphDocument document(registry.ObjectAllocator());
    material::MaterialTraitsDesc traits;
    {
        auto borrow = registry.Resolve<MaterialFunction>(context.access, function);
        auto pointer =
            borrow ? borrow.Value().Get() : Result<MaterialFunction*>::Failure(borrow.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        const MaterialFunction& source = *pointer.Value();
        traits = MakeFunctionPreviewTraits(source);
        if (auto cloned = nodegraph::CloneGraphDocument(source.graph, document); !cloned) {
            return cloned;
        }
    }

    auto domain = names.TryIntern(material::MaterialDomainName);
    auto staticMesh = names.TryIntern(material::StaticMeshVertexInputName);
    if (!domain || !staticMesh) {
        return Result<void>::Failure(domain ? staticMesh.Error() : domain.Error());
    }

    document.domain = domain.Value();
    if (auto added = AddMaterialOutput(names, document); !added) {
        return added;
    }

    {
        auto borrow = registry.ResolveForWrite<Material>(context.access, material);
        auto pointer = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        Material& made = *pointer.Value();
        made.graph = Move(document);
        made.traits = traits;
        if (auto added = material::AddVertexInput(made.usage, staticMesh.Value()); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    bool changed = false;
    return SyncMaterialReferences(context, material, changed);
}
#else
Result<void> BuildFunctionPreviewMaterial(const MaterialCookGatherContext&, ObjectHandle,
                                          ObjectHandle) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}
#endif

} // namespace rocks
