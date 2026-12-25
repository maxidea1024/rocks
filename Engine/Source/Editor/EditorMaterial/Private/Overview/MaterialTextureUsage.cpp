#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialTextureUsage.h"

#include "../EditorMaterialLog.h"
#include "../MaterialNodeAssets.h"
#include "../Parameters/MaterialParameterList.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

namespace {

using material::MaterialAssetReferenceField;
using material::MaterialAssetReferenceRole;
using material::MaterialNodeDefinition;
using nodegraph::NodePropertyReader;

// 텍스처를 담지만 읽지 않는 노드다(UE Texture Object는 Texture Sample 계열이 아니다. Texture
// Object Parameter는 그 계열이다).
constexpr StringView TextureUsageObjectType = "Material.TextureObject";
// 레이어 노드가 레이어 목록을 담는 필드다.
constexpr StringView TextureUsageLayersField = "defaultLayers";
constexpr StringView TextureUsageLayerListField = "layers";
constexpr StringView TextureUsageLayerField = "layer";
constexpr StringView TextureUsageBlendField = "blend";

bool TextureUseBefore(const MaterialTextureUse& left, const MaterialTextureUse& right) noexcept {
    if (left.count != right.count) {
        return left.count < right.count;
    }

    if (const int name = nodegraph::CompareNameText(left.name.View(), right.name.View());
        name != 0) {
        return name < 0;
    }

    return GuidLess(left.key, right.key);
}

Result<void> AddTextureCall(AssetId function, Array<AssetId>& out) noexcept {
    return function.IsNull() ? Result<void>::Success() : out.TryPushBack(function);
}

// 레이어마다 레이어와 혼합 함수를 더한다. 첫 레이어에는 혼합이 없다.
Result<void> AddLayerCalls(NodePropertyReader& properties, Array<AssetId>& out) noexcept {
    auto defaults = properties.OpenStruct(TextureUsageLayersField,
                                          GeneratedType<material::LayerStackDefaults>::Schema());
    if (!defaults) {
        return Result<void>::Failure(defaults.Error());
    }

    auto layers = defaults.Value().OpenStructArray(
        TextureUsageLayerListField, GeneratedType<material::LayerStackLayer>::Schema());
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    for (usize index = 0; index < layers.Value().Count(); ++index) {
        auto layer = layers.Value().Element(index);
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }

        auto function = MaterialNodeAssets::ReadReference(layer.Value(), TextureUsageLayerField);
        auto blend = MaterialNodeAssets::ReadReference(layer.Value(), TextureUsageBlendField);
        if (!function || !blend) {
            return Result<void>::Failure(!function ? function.Error() : blend.Error());
        }

        Result<void> added = AddTextureCall(function.Value(), out);
        if (added && index != 0) {
            added = AddTextureCall(blend.Value(), out);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddTextureUse(Allocator& allocator, Guid key, StringView name,
                           const Optional<GraphNodePlace>& node,
                           Array<MaterialTextureUse>& out) noexcept {
    for (MaterialTextureUse& use : out) {
        if (use.key == key) {
            ++use.count;
            if (node) {
                use.node = node;
            }

            return Result<void>::Success();
        }
    }

    MaterialTextureUse use(allocator);
    use.key = key;
    use.count = 1;
    use.node = node;
    Result<void> named = use.name.TryAssign(name);
    return named ? out.TryPushBack(Move(use)) : Move(named);
}

} // namespace

Result<void> MaterialTextureUsage::Count(const nodegraph::GraphReadView& view,
                                         Array<MaterialTextureUse>& out) noexcept {
    out.Clear();
    functions_.Clear();
    seen_.Clear();
    seenIndex_ = sources_.index.Revision();
    Contents material(allocator_);
    if (auto read = ReadGraphs(view, material); !read) {
        return read;
    }

    for (const Sample& sample : material.samples) {
        if (auto added = AddTextureUse(allocator_, sample.key, sample.name.View(),
                                       Optional<GraphNodePlace>(sample.place), out);
            !added) {
            return added;
        }
    }

    for (const AssetId& function : material.calls) {
        if (auto added = AddCall(function, out); !added) {
            return added;
        }
    }

    algo::Sort(out.View(), &TextureUseBefore);
    return Result<void>::Success();
}

bool MaterialTextureUsage::HasChanges() const noexcept {
    if (seenIndex_ != sources_.index.Revision()) {
        return true;
    }

    for (const EditorPackageStamp& seen : seen_) {
        if (!SameEditorPackageContent(seen, StampEditorPackage(sources_.packages, seen.id))) {
            return true;
        }
    }

    return false;
}

void MaterialTextureUsage::NoteFailed() noexcept {
    seen_.Clear();
    seenIndex_ = sources_.index.Revision();
}

Result<void> MaterialTextureUsage::ReadGraphs(const nodegraph::GraphReadView& view,
                                              Contents& out) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            auto read = ReadNode(view, graph.id, node, out);
            if (!read && read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }

            // 속성을 읽지 못하는 노드는 진단이 알린다.
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialTextureUsage::ReadNode(const nodegraph::GraphReadView& view, Guid graph,
                                            const nodegraph::GraphNode& node,
                                            Contents& out) noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return Result<void>::Success();
    }

    const MaterialAssetReferenceField* texture = nullptr;
    const MaterialAssetReferenceField* function = nullptr;
    for (const MaterialAssetReferenceField& reference : definition->assetReferences) {
        if (reference.role == MaterialAssetReferenceRole::Texture &&
            definition->type != TextureUsageObjectType) {
            texture = &reference;
        } else if (reference.role == MaterialAssetReferenceRole::Function) {
            function = &reference;
        }
    }

    const bool hasLayers =
        HasMaterialNodeField(definition->propertiesSchema(), TextureUsageLayersField);
    if (texture == nullptr && function == nullptr && !hasLayers) {
        return Result<void>::Success();
    }

    auto reader = NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                           definition->propertiesSchema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    if (hasLayers) {
        return AddLayerCalls(reader.Value(), out.calls);
    }

    auto asset = MaterialNodeAssets::ReadReference(
        reader.Value(), texture != nullptr ? texture->field : function->field);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    return texture != nullptr ? AddSample(view, graph, node, asset.Value(), out)
                              : AddTextureCall(asset.Value(), out.calls);
}

Result<void> MaterialTextureUsage::AddSample(const nodegraph::GraphReadView& view, Guid graph,
                                             const nodegraph::GraphNode& node, AssetId texture,
                                             Contents& out) noexcept {
    Sample sample(allocator_);
    sample.place = {.graph = graph, .node = node.id};
    auto named =
        texture.IsNull() ? Result<bool>::Success(false) : ReadTextureName(texture, sample.name);
    if (!named) {
        return Result<void>::Failure(named.Error());
    }

    sample.key = named.Value() ? texture.value : node.id;
    if (!named.Value()) {
        if (auto title = nodegraph::ReadGraphNodeTitle(sources_.registry, view.Document().domain,
                                                       node, allocator_, sample.name);
            !title) {
            return title;
        }
    }

    return out.samples.TryPushBack(Move(sample));
}

Result<bool> MaterialTextureUsage::ReadTextureName(AssetId texture, String& out) noexcept {
    // 색인 경로가 먼저다(이름 바꾸기를 따라간다). 저장하지 않은 새 에셋은 패키지가 경로를 쥔다.
    const auto entry = sources_.index.FindById(texture);
    const EditorPackageInfo* package = entry ? nullptr : sources_.packages.Find(texture);
    if (!entry && package == nullptr) {
        return Result<bool>::Success(false);
    }

    const StringView text = entry ? entry.Value()->path.View() : package->logicalPath.View();
    const auto path = ParseLogicalPath(allocator_, text);
    if (!path && path.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(path.Error());
    }

    // 가를 수 없는 경로도 목록에서 빠지지 않게 그대로 보인다.
    const Result<void> named = out.TryAssign(path ? path.Value().Name() : text);
    return named ? Result<bool>::Success(true) : Result<bool>::Failure(named.Error());
}

Result<void> MaterialTextureUsage::Track(AssetId asset) noexcept {
    return seen_.TryPushBack(StampEditorPackage(sources_.packages, asset));
}

Result<usize> MaterialTextureUsage::ReadFunction(AssetId function) noexcept {
    for (usize index = 0; index < functions_.Size(); ++index) {
        if (functions_[index].function == function) {
            return Result<usize>::Success(index);
        }
    }

    Contents contents(allocator_);
    contents.function = function;
    if (auto read = ReadFunctionGraphs(contents); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return Result<usize>::Failure(read.Error());
        }

        if (!logged_.Contains(function)) {
            Log::Warning(LogEditorMaterial,
                         "The material function {Function} could not be opened ({Error}); its "
                         "textures are not counted",
                         function.value, ErrorCodeName(read.Error()));
            if (auto kept = logged_.TryPushBack(function); !kept) {
                return Result<usize>::Failure(kept.Error());
            }
        }
    }

    // 연 뒤의 상태를 본 것으로 한다. 읽지 못한 함수도 바뀌면 다시 읽어 본다.
    if (auto tracked = Track(function); !tracked) {
        return Result<usize>::Failure(tracked.Error());
    }

    const usize at = functions_.Size();
    auto added = functions_.TryPushBack(Move(contents));
    return added ? Result<usize>::Success(at) : Result<usize>::Failure(added.Error());
}

Result<void> MaterialTextureUsage::ReadFunctionGraphs(Contents& out) noexcept {
    auto source = sources_.assets.OpenFunction(out.function);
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
    if (const AssetId base = pointer.Value()->Id(); !(base == out.function)) {
        if (auto tracked = Track(base); !tracked) {
            return tracked;
        }
    }

    return ReadGraphs(nodegraph::GraphReadView(pointer.Value()->graph, sources_.registry), out);
}

Result<void> MaterialTextureUsage::AddCall(AssetId function,
                                           Array<MaterialTextureUse>& out) noexcept {
    Array<AssetId> reached(allocator_);
    if (auto added = reached.TryPushBack(function); !added) {
        return added;
    }

    // 도는 동안 reached가 늘어난다.
    for (usize next = 0; next < reached.Size(); ++next) {
        auto at = ReadFunction(reached[next]);
        if (!at) {
            return Result<void>::Failure(at.Error());
        }

        const Contents& contents = functions_[at.Value()];
        for (const Sample& sample : contents.samples) {
            if (auto added = AddTextureUse(allocator_, sample.key, sample.name.View(), {}, out);
                !added) {
                return added;
            }
        }

        for (const AssetId& called : contents.calls) {
            if (reached.Contains(called)) {
                continue;
            }

            if (auto added = reached.TryPushBack(called); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
