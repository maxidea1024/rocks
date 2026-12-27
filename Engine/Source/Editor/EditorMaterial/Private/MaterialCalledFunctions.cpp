#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCalledFunctions.h"

#include "EditorMaterialLog.h"
#include "MaterialNodeAssets.h"
#include "Parameters/MaterialParameterList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

namespace {

using material::MaterialAssetReferenceField;
using material::MaterialAssetReferenceRole;
using material::MaterialNodeDefinition;
using nodegraph::NodePropertyReader;

// 레이어 노드가 레이어 목록을 담는 필드다.
constexpr StringView CalledLayersField = "defaultLayers";
constexpr StringView CalledLayerListField = "layers";
constexpr StringView CalledLayerField = "layer";
constexpr StringView CalledBlendField = "blend";

Result<void> AddCalledFunction(AssetId function, Array<AssetId>& out) noexcept {
    return function.IsNull() ? Result<void>::Success() : out.TryPushBack(function);
}

// 레이어마다 레이어와 혼합 함수를 더한다. 첫 레이어에는 혼합이 없다.
Result<void> AddCalledLayers(NodePropertyReader& properties, Array<AssetId>& out) noexcept {
    auto defaults = properties.OpenStruct(CalledLayersField,
                                          GeneratedType<material::LayerStackDefaults>::Schema());
    if (!defaults) {
        return Result<void>::Failure(defaults.Error());
    }

    auto layers = defaults.Value().OpenStructArray(
        CalledLayerListField, GeneratedType<material::LayerStackLayer>::Schema());
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    for (usize index = 0; index < layers.Value().Count(); ++index) {
        auto layer = layers.Value().Element(index);
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }

        auto function = MaterialNodeAssets::ReadReference(layer.Value(), CalledLayerField);
        auto blend = MaterialNodeAssets::ReadReference(layer.Value(), CalledBlendField);
        if (!function || !blend) {
            return Result<void>::Failure(!function ? function.Error() : blend.Error());
        }

        Result<void> added = AddCalledFunction(function.Value(), out);
        if (added && index != 0) {
            added = AddCalledFunction(blend.Value(), out);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

void MaterialCalledFunctions::Begin() noexcept {
    NoteFailed();
}

bool MaterialCalledFunctions::HasChanges() const noexcept {
    if (seenIndex_ != sources_.index.Revision()) {
        return true;
    }

    for (const EditorPackageStamp& seen : seen_) {
        if (!SameEditorPackageContent(seen, Stamp(seen.id))) {
            return true;
        }
    }

    return false;
}

EditorPackageStamp MaterialCalledFunctions::Stamp(AssetId asset) const noexcept {
    return sources_.applied != nullptr ? sources_.applied->StampApplied(asset)
                                       : StampEditorPackage(sources_.packages, asset);
}

void MaterialCalledFunctions::NoteFailed() noexcept {
    seen_.Clear();
    seenIndex_ = sources_.index.Revision();
}

Result<void> MaterialCalledFunctions::AppendCalls(const nodegraph::GraphReadView& view,
                                                  Array<AssetId>& out) const noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            auto added = AppendNodeCalls(node, out);
            if (!added && added.Error() == ErrorCode::OutOfMemory) {
                return added;
            }

            // 속성을 읽지 못하는 노드는 진단이 알린다.
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialCalledFunctions::AppendNodeCalls(const nodegraph::GraphNode& node,
                                                      Array<AssetId>& out) const noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return Result<void>::Success();
    }

    const MaterialAssetReferenceField* function = nullptr;
    for (const MaterialAssetReferenceField& reference : definition->assetReferences) {
        if (reference.role == MaterialAssetReferenceRole::Function) {
            function = &reference;
        }
    }

    const bool hasLayers = HasMaterialNodeField(definition->propertiesSchema(), CalledLayersField);
    if (function == nullptr && !hasLayers) {
        return Result<void>::Success();
    }

    auto reader = NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                           definition->propertiesSchema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (hasLayers) {
        return AddCalledLayers(reader.Value(), out);
    }

    auto asset = MaterialNodeAssets::ReadReference(reader.Value(), function->field);
    return asset ? AddCalledFunction(asset.Value(), out) : Result<void>::Failure(asset.Error());
}

Result<void> MaterialCalledFunctions::Track(AssetId asset) noexcept {
    return seen_.TryPushBack(Stamp(asset));
}

Result<bool> MaterialCalledFunctions::Read(AssetId function, const Reader& reader) noexcept {
    bool isOpened = false;
    const Result<void> read = ReadGraph(function, reader, isOpened);
    if (!read && (isOpened || read.Error() == ErrorCode::OutOfMemory)) {
        return Result<bool>::Failure(read.Error());
    }

    if (!read && !logged_.Contains(function)) {
        Log::Warning(
            LogEditorMaterial,
            "The material function {Function} could not be opened ({Error}); its nodes are "
            "left out",
            function.value, ErrorCodeName(read.Error()));
        if (auto kept = logged_.TryPushBack(function); !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    // 연 뒤의 상태를 본 것으로 한다. 읽지 못한 함수도 바뀌면 다시 읽어 본다.
    if (auto tracked = Track(function); !tracked) {
        return Result<bool>::Failure(tracked.Error());
    }

    return Result<bool>::Success(read.IsOk());
}

Result<void> MaterialCalledFunctions::ReadGraph(AssetId function, const Reader& reader,
                                                bool& opened) noexcept {
    auto source = sources_.assets.OpenFunction(function);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    auto borrow = sources_.packages.Registry().Resolve<MaterialFunction>(sources_.packages.Access(),
                                                                         source.Value());
    auto pointer =
        borrow ? borrow.Value().Get() : Result<MaterialFunction*>::Failure(borrow.Error());
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    // 함수 인스턴스는 그래프를 가진 함수도 본다.
    if (const AssetId base = pointer.Value()->Id(); !(base == function)) {
        if (auto tracked = Track(base); !tracked) {
            return tracked;
        }
    }

    opened = true;
    return reader.Execute(nodegraph::GraphReadView(pointer.Value()->graph, sources_.registry));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
