#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialAssetTitles.h"

#include "../MaterialNodeAssets.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Material/MaterialFunctionLibraryTags.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks::editor {

namespace {

constexpr StringView TitleFunctionField = "materialFunction";
constexpr StringView TitleCollectionField = "collection";
constexpr StringView TitleCollectionTypes[] = {"Material.ParameterCollectionValue",
                                               "Material.ParameterCollectionTransform"};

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

    String name(allocator_);
    if (definition->type == material::MaterialOutputNodeTypeName) {
        auto named = ReadMaterialAssetName(allocator_, sources_.index, sources_.packages,
                                           sources_.material, name);
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        return named.Value() ? title.name.TryAssign(name.View()) : Result<void>::Success();
    }

    const bool isCall = definition->type == material::MaterialFunctionCallNodeTypeName;
    if (!isCall && !IsCollectionType(definition->type)) {
        return Result<void>::Success();
    }

    // 속성을 읽지 못하면 문서에서 읽은 제목(메뉴 이름)이 남는다. 까닭은 번역이 진단한다.
    const auto keepTitle = [](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Result<void>::Failure(error)
                                               : Result<void>::Success();
    };
    auto properties = nodegraph::NodePropertyReader::Open(allocator_, node.properties.bytes.View(),
                                                          definition->propertiesSchema());
    if (!properties) {
        return keepTitle(properties.Error());
    }

    auto asset = MaterialNodeAssets::ReadReference(
        properties.Value(), isCall ? TitleFunctionField : TitleCollectionField);
    if (!asset) {
        return keepTitle(asset.Error());
    }

    if (asset.Value().IsNull()) {
        return Result<void>::Success();
    }

    auto named = isCall ? ReadFunctionName(asset.Value(), name)
                        : ReadMaterialAssetName(allocator_, sources_.index, sources_.packages,
                                                asset.Value(), name);
    if (!named) {
        return Result<void>::Failure(named.Error());
    }

    if (!named.Value()) {
        return Result<void>::Success();
    }

    if (isCall) {
        return title.name.TryAssign(name.View());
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
