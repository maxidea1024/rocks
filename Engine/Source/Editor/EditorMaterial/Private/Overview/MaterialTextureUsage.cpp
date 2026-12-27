#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialTextureUsage.h"

#include "../MaterialNodeAssets.h"
#include "../NodeTitles/MaterialAssetTitles.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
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
    called_.Begin();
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

    return called_.AppendCalls(view, out.calls);
}

Result<void> MaterialTextureUsage::ReadNode(const nodegraph::GraphReadView& view, Guid graph,
                                            const nodegraph::GraphNode& node,
                                            Contents& out) noexcept {
    const MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
    if (definition == nullptr || definition->propertiesSchema == nullptr) {
        return Result<void>::Success();
    }

    const MaterialAssetReferenceField* texture = nullptr;
    for (const MaterialAssetReferenceField& reference : definition->assetReferences) {
        if (reference.role == MaterialAssetReferenceRole::Texture &&
            definition->type != TextureUsageObjectType) {
            texture = &reference;
        }
    }

    if (texture == nullptr) {
        return Result<void>::Success();
    }

    auto reader = NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                           definition->propertiesSchema());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto asset = MaterialNodeAssets::ReadReference(reader.Value(), texture->field);
    return asset ? AddSample(view, graph, node, asset.Value(), out)
                 : Result<void>::Failure(asset.Error());
}

Result<void> MaterialTextureUsage::AddSample(const nodegraph::GraphReadView& view, Guid graph,
                                             const nodegraph::GraphNode& node, AssetId texture,
                                             Contents& out) noexcept {
    Sample sample(allocator_);
    sample.place = {.graph = graph, .node = node.id};
    auto named = texture.IsNull() ? Result<bool>::Success(false)
                                  : ReadMaterialAssetName(allocator_, sources_.index,
                                                          sources_.packages, texture, sample.name);
    if (!named) {
        return Result<void>::Failure(named.Error());
    }

    sample.key = named.Value() ? texture.value : node.id;
    if (!named.Value()) {
        nodegraph::GraphNodeTitle title(allocator_);
        if (auto read = nodegraph::ReadGraphNodeTitle(view, node, allocator_, title); !read) {
            return read;
        }

        sample.name = Move(title.name);
    }

    return out.samples.TryPushBack(Move(sample));
}

Result<usize> MaterialTextureUsage::ReadFunction(AssetId function) noexcept {
    for (usize index = 0; index < functions_.Size(); ++index) {
        if (functions_[index].function == function) {
            return Result<usize>::Success(index);
        }
    }

    Contents contents(allocator_);
    contents.function = function;
    auto read = called_.Read(function,
                             MaterialCalledFunctions::Reader::CreateLambda(
                                 [this, &contents](const nodegraph::GraphReadView& view) noexcept {
                                     return ReadGraphs(view, contents);
                                 }));
    if (!read) {
        return Result<usize>::Failure(read.Error());
    }

    const usize at = functions_.Size();
    auto added = functions_.TryPushBack(Move(contents));
    return added ? Result<usize>::Success(at) : Result<usize>::Failure(added.Error());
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
