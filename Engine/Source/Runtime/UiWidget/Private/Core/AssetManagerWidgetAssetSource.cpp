#include <UiWidget/Core/AssetManagerWidgetAssetSource.h>
#include <AssetRuntime/AssetManager.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

namespace rocks::ui {

namespace {

// LoadBlocking 진단의 호출 자리 이름이다.
constexpr const char* WidgetTemplateLoadSite = "WidgetTemplateLibrary";

} // namespace

AssetManagerWidgetAssetSource::AssetManagerWidgetAssetSource(AssetManager& manager) noexcept
    : manager_(manager) {
}

Result<void> AssetManagerWidgetAssetSource::WithAsset(AssetId asset, Visit visit) noexcept {
    AssetRequest request;
    request.id = asset;
    request.expectedType = GeneratedType<WidgetAsset>::Id();
    auto lease = manager_.LoadBlocking(request, WidgetTemplateLoadSite);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    Result<void> visited = Result<void>::Failure(ErrorCode::NotReady);
    auto opened = manager_.With(lease.Value(), [&](ObjectHandle object) noexcept {
        visited = visit(manager_.Registry(), object);
    });
    if (!opened) {
        return opened;
    }

    return visited;
}

} // namespace rocks::ui
