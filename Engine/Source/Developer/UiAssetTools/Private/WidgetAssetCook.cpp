#include "WidgetDiagnosticLine.h"

#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <UiAssetTools/WidgetAssetCook.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

// WidgetAsset 쿠킹 처리기다(Docs/Design/UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md "쿠킹").
namespace rocks {

namespace {

inline constexpr LogCategory LogWidgetAssetCook{"UiAssetTools.Cook"};

// 쿠킹 진단 줄의 명령 이름이다(validate --ui와 같은 꼴).
constexpr StringView WidgetAssetCookCommand = "asset-cook";

Result<void> WidgetCookFail(const CookContext& context, ErrorCode error, uint64 detail) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory
                                    ? AssetDiagnosticCode::None
                                    : AssetDiagnosticCode::InvalidWidgetAsset;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

} // namespace

Result<void> WidgetAssetCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& objects = *context.registry;
    Allocator& allocator = *context.allocator;
    ui::WidgetCompileDiagnostic diagnostic(allocator);
    ErrorCode failed = ErrorCode::None;
    {
        auto asset = objects.FindChild(context.access, context.package, StringView());
        if (!asset) {
            return WidgetCookFail(context, asset.Error(), 0);
        }

        auto widgetAsset = objects.Resolve<ui::WidgetAsset>(context.access, asset.Value());
        if (!widgetAsset) {
            return WidgetCookFail(context, widgetAsset.Error(), 0);
        }

        auto compiled =
            widgetAsset.Value().Get().Value()->Compile(objects, allocator, nullptr, &diagnostic);
        if (!compiled) {
            failed = compiled.Error();
        }
    }

    const StringView path =
        context.entry != nullptr ? context.entry->path.View() : StringView("(unknown)");
    // 이벤트 결합은 게임 모듈의 이벤트 카탈로그가 있어야 검사된다 — 검사하지 못한 채 쓴다.
    if (failed == ErrorCode::NotReady && diagnostic.code == ui::WidgetCompileDiagnosticCode::None) {
        Log::Warning(LogWidgetAssetCook,
                     "{Path}: the widget asset has event bindings that need the game event "
                     "catalog; it is cooked without the binding check",
                     path);
        return WriteCookedPackage(context, 0);
    }

    if (failed != ErrorCode::None) {
        if (failed != ErrorCode::OutOfMemory) {
            StringBuilder<256> line(allocator);
            if (ui_asset_tools::AppendWidgetDiagnostic(line, WidgetAssetCookCommand, path, failed,
                                                       diagnostic)) {
                Log::Error(LogWidgetAssetCook, "{Line}", line.View());
            }
        }

        return WidgetCookFail(context, failed, static_cast<uint64>(diagnostic.code));
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterWidgetAssetCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<ui::WidgetAsset>(),
                          *static_cast<const WidgetAssetCookProcessor*>(state));
}

} // namespace rocks
