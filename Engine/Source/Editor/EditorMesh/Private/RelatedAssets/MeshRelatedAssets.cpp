#include "MeshRelatedAssets.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <SkeletonView/RelatedAssetBar.h>

namespace rocks::editor {

namespace mesh_related_assets_file {

namespace {

// 참조가 가리키는 패키지다. 비었거나 찾을 수 없으면 null이다.
AssetId PackageOf(EditorPackageSet& packages, ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return {};
    }

    const auto id = OutermostPackageId(packages.Registry(), packages.Access(), object);
    return id ? id.Value() : AssetId{};
}

RelatedAssetSubject ReadSubject(EditorPackageSet& packages, ObjectHandle mesh,
                                AssetId asset) noexcept {
    ObjectHandle skeleton;
    ObjectHandle body;
    // 프레임마다 불리므로 읽지 못해도 로그를 남기지 않는다. 그때 줄은 메시의 칸만 보인다.
    (void)ReadObject<SkeletalMesh>(packages.Registry(), packages.Access(), mesh,
                                   [&](const SkeletalMesh& value) noexcept {
                                       skeleton = value.skeleton.Handle();
                                       body = value.physicsAsset.Handle();
                                       return Result<void>::Success();
                                   });
    return {.asset = asset,
            .type = ObjectTypeIdOf<SkeletalMesh>(),
            .skeleton = PackageOf(packages, skeleton),
            .physicsAsset = PackageOf(packages, body)};
}

} // namespace

} // namespace mesh_related_assets_file

Result<SharedPtr<RelatedAssetBar>> MakeMeshRelatedAssets(Allocator& allocator,
                                                         const AssetEditorArgs& editor,
                                                         RelatedAssetHistory* history) noexcept {
    const AssetDetailsArgs& details = editor.details;
    const AssetDocument* const document =
        details.document != nullptr ? details.document->AsAssetDocument() : nullptr;
    if (history == nullptr || document == nullptr || details.assets == nullptr ||
        details.kinds == nullptr) {
        return Result<SharedPtr<RelatedAssetBar>>::Success({});
    }

    EditorPackageSet& packages = details.assets->Packages();
    auto subject = Delegate<RelatedAssetSubject()>::TryCreateLambda(
        allocator, [&packages, mesh = details.object, asset = document->GetAssetId()]() noexcept {
            return mesh_related_assets_file::ReadSubject(packages, mesh, asset);
        });
    if (!subject) {
        return Result<SharedPtr<RelatedAssetBar>>::Failure(subject.Error());
    }

    return RelatedAssetBar::Make(allocator, {.packages = &packages,
                                             .types = &details.assets->Types(),
                                             .kinds = details.kinds,
                                             .history = history,
                                             .browsing = details.browsing,
                                             .shaper = details.shaper,
                                             .subject = Move(subject.Value())});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
