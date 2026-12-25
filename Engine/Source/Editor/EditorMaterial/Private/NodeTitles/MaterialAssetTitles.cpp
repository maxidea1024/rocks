#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialAssetTitles.h"

#include "../MaterialNodeAssets.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Move.h>
#include <Material/MaterialFunctionLibraryTags.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AggregateProperties.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

namespace {

constexpr StringView TitleFunctionField = "materialFunction";
constexpr StringView TitleCollectionField = "collection";
constexpr StringView TitleCollectionTypes[] = {"Material.ParameterCollectionValue",
                                               "Material.ParameterCollectionTransform"};
constexpr StringView TitleAggregateType = "Material.Aggregate";
constexpr StringView TitleAggregateField = "userAggregate";
constexpr StringView TitleAggregateKindField = "kind";

bool IsCollectionType(StringView type) noexcept {
    for (const StringView collection : TitleCollectionTypes) {
        if (type == collection) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<bool> ReadMaterialAssetName(Allocator& allocator, const AssetIndex& index,
                                   const EditorPackageSet& packages, AssetId asset,
                                   String& out) noexcept {
    const auto entry = index.FindById(asset);
    const EditorPackageInfo* package = entry ? nullptr : packages.Find(asset);
    if (!entry && package == nullptr) {
        return Result<bool>::Success(false);
    }

    const StringView text = entry ? entry.Value()->path.View() : package->logicalPath.View();
    const auto path = ParseLogicalPath(allocator, text);
    if (!path && path.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(path.Error());
    }

    // 가를 수 없는 경로도 이름 없는 채로 두지 않게 그대로 보인다.
    const auto named = out.TryAssign(path ? path.Value().Name() : text);
    return named ? Result<bool>::Success(true) : Result<bool>::Failure(named.Error());
}

Result<void> MaterialAssetTitles::Read(const nodegraph::GraphReadView& view,
                                       const nodegraph::GraphNode& node,
                                       nodegraph::GraphNodeTitle& out) const noexcept {
    if (auto read = nodegraph::ReadGraphNodeTitle(view, node, allocator_, out); !read) {
        return read;
    }

    return Adjust(node, out);
}

Result<void> MaterialAssetTitles::Adjust(const nodegraph::GraphNode& node,
                                         nodegraph::GraphNodeTitle& title) const noexcept {
    const material::MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
    if (definition == nullptr) {
        return Result<void>::Success();
    }

    const Result<AssetId> asset = ShownAsset(*definition, node);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    String name(allocator_);
    const Result<bool> named = asset.Value().IsNull()
                                   ? Result<bool>::Success(false)
                                   : ReadShownName(*definition, asset.Value(), name);
    if (!named) {
        return Result<void>::Failure(named.Error());
    }

    if (!named.Value()) {
        return Result<void>::Success();
    }

    if (!IsCollectionType(definition->type)) {
        const Result<void> written = title.name.TryAssign(name.View());
        return written ? nodegraph::KeepFirstGraphTitleLine(allocator_, title)
                       : Result<void>::Failure(written.Error());
    }

    // 컬렉션 이름이 설명의 첫 줄이다.
    if (!title.details.IsEmpty()) {
        if (auto added = name.TryAppend("\n"); !added) {
            return added;
        }

        if (auto added = name.TryAppend(title.details.View()); !added) {
            return added;
        }
    }

    return title.details.TryAssign(name.View());
}

Result<void> MaterialAssetTitles::CollectNames(const nodegraph::GraphReadView& view,
                                               Array<ShownName>& out) const noexcept {
    out.Clear();
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const material::MaterialNodeDefinition* definition = sources_.catalog.Find(node.type);
            if (definition == nullptr) {
                continue;
            }

            const Result<AssetId> asset = ShownAsset(*definition, node);
            if (!asset) {
                return Result<void>::Failure(asset.Error());
            }

            bool known = asset.Value().IsNull();
            for (usize index = 0; !known && index < out.Size(); ++index) {
                known = out[index].asset == asset.Value();
            }

            if (known) {
                continue;
            }

            ShownName shown(allocator_);
            shown.asset = asset.Value();
            if (auto named = ReadShownName(*definition, shown.asset, shown.name); !named) {
                return Result<void>::Failure(named.Error());
            }

            if (auto added = out.TryPushBack(Move(shown)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<AssetId> MaterialAssetTitles::ShownAsset(const material::MaterialNodeDefinition& definition,
                                                const nodegraph::GraphNode& node) const noexcept {
    using Out = Result<AssetId>;
    if (definition.type == material::MaterialOutputNodeTypeName) {
        return Out::Success(AssetId(sources_.material));
    }

    const bool isAggregate = definition.type == TitleAggregateType;
    const StringView field = definition.type == material::MaterialFunctionCallNodeTypeName
                                 ? TitleFunctionField
                             : isAggregate                       ? TitleAggregateField
                             : IsCollectionType(definition.type) ? TitleCollectionField
                                                                 : StringView();
    if (field.IsEmpty()) {
        return Out::Success({});
    }

    // 속성을 읽지 못하면 문서에서 읽은 제목(메뉴 이름)이 남는다. 까닭은 번역이 진단한다.
    const auto skip = [](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Out::Failure(error) : Out::Success({});
    };
    auto properties = nodegraph::NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                                          definition.propertiesSchema());
    if (!properties) {
        return skip(properties.Error());
    }

    if (isAggregate) {
        // 에셋은 사용자 aggregate일 때만 쓰인다.
        const auto kind = properties.Value().ReadInteger(
            TitleAggregateKindField,
            static_cast<int64>(material::AggregateKind::MaterialAttributes));
        if (!kind) {
            return skip(kind.Error());
        }

        if (kind.Value() != static_cast<int64>(material::AggregateKind::UserDefined)) {
            return Out::Success({});
        }
    }

    auto asset = MaterialNodeAssets::ReadReference(properties.Value(), field);
    return asset ? Out::Success(AssetId(asset.Value())) : skip(asset.Error());
}

Result<bool> MaterialAssetTitles::ReadShownName(const material::MaterialNodeDefinition& definition,
                                                AssetId asset, String& out) const noexcept {
    return definition.type == material::MaterialFunctionCallNodeTypeName
               ? ReadFunctionName(asset, out)
               : ReadMaterialAssetName(allocator_, sources_.index, sources_.packages, asset, out);
}

Result<bool> MaterialAssetTitles::ReadFunctionName(AssetId function, String& out) const noexcept {
    if (const auto entry = sources_.index.FindById(function)) {
        for (const PackageTag& tag : entry.Value()->tags) {
            if (tag.key.View() == MaterialFunctionCaptionTagKey && !tag.value.IsEmpty()) {
                const auto copied = out.TryAssign(tag.value.View());
                return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
            }
        }
    }

    return ReadMaterialAssetName(allocator_, sources_.index, sources_.packages, function, out);
}

uint64 MaterialAssetTitles::Revision() const noexcept {
    return sources_.index.Revision();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
