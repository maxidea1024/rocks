#include <AssetDatabase/EditorPackageSet.h>
#include <Object/ObjectRegistry.h>
#include <UiAssetTools/EditorPackageWidgetAssetSource.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

// 에디터 패키지 위젯 에셋 소스다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md
// 53.7.3절 2항).
namespace rocks::ui_asset_tools {

EditorPackageWidgetAssetSource::EditorPackageWidgetAssetSource(
    EditorPackageSet& packages, Array<EditorWarning>* warnings) noexcept
    : packages_(packages), warnings_(warnings) {
}

Result<void> EditorPackageWidgetAssetSource::WithAsset(AssetId asset, Visit visit) noexcept {
    auto package = packages_.Open(asset, warnings_);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    ObjectRegistry& objects = packages_.Registry();
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto object = objects.FindChild(access, package.Value(), StringView());
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    // 대표 객체가 위젯 에셋인지 먼저 본다(소스 계약 — 아니면 TypeMismatch, visit을 부르지 않는다).
    if (auto widgetAsset = objects.Resolve<ui::WidgetAsset>(access, object.Value()); !widgetAsset) {
        return Result<void>::Failure(widgetAsset.Error());
    }

    return visit(objects, object.Value());
}

} // namespace rocks::ui_asset_tools
