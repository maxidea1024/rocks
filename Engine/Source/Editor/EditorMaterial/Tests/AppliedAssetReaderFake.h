#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/EditorPackageStamp.h>
#include <AssetRuntime/Package.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>

// 다른 창이 고치고 적용하지 않은 에셋 하나를 흉내 낸다(Docs/Design/MaterialEditor 15.1절 MED118).
// 열린 패키지는 고친 판이고, 여기에 담은 빈 에셋이 적용한 판이다.
namespace material_editor_test {

class AppliedAssetReaderFake final : public rocks::editor::AppliedAssetReader {
public:
    // asset의 적용한 판을 만든다. 상태는 지금 것으로 둔다. 시험이 내용을 채운다(실패는 null).
    rocks::ObjectHandle Hold(rocks::EditorPackageSet& packages, rocks::AssetId asset,
                             rocks::TypeId type) noexcept {
        Release();
        rocks::ConstructionContext transaction(packages.Registry(), packages.Access());
        auto package = rocks::NewPackage(transaction, asset, rocks::PackageKind::Editor);
        if (!package) {
            return {};
        }

        auto object = rocks::NewRepresentativeAsset(transaction, package.Value(), type);
        auto root = transaction.Commit();
        if (!object || !root) {
            return {};
        }

        packages_ = &packages;
        held_ = asset;
        root_ = rocks::Move(root.Value());
        stamp_ = rocks::StampEditorPackage(packages, asset);
        return object.Value();
    }

    // 적용했다. 이제 열린 판이 적용한 판이다.
    void Release() noexcept {
        held_ = {};
        root_ = {};
    }

    // 아직 붙잡지 않은 에셋도 묻기 전에 부른다.
    void Watch(rocks::EditorPackageSet& packages) noexcept {
        packages_ = &packages;
    }

    rocks::Result<rocks::ObjectHandle> OpenApplied(rocks::AssetId asset) noexcept override {
        return rocks::Result<rocks::ObjectHandle>::Success(IsHeld(asset) ? root_.Handle()
                                                                         : rocks::ObjectHandle{});
    }

    rocks::EditorPackageStamp StampApplied(rocks::AssetId asset) const noexcept override {
        return IsHeld(asset) ? stamp_ : rocks::StampEditorPackage(*packages_, asset);
    }

private:
    bool IsHeld(rocks::AssetId asset) const noexcept {
        return !held_.IsNull() && held_ == asset;
    }

    rocks::EditorPackageSet* packages_ = nullptr;
    rocks::AssetId held_{};
    rocks::RootRef<rocks::Object> root_;
    rocks::EditorPackageStamp stamp_;
};

} // namespace material_editor_test
