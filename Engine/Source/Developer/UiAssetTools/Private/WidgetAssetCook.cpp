#include "WidgetDiagnosticLine.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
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

// 대표 에셋 구조 오류를 Error로 남긴다(OutOfMemory는 쓰지 않는다).
void WidgetCookStructureError(const CookContext& context, StringView what,
                              ErrorCode error) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return;
    }

    const StringView path =
        context.entry != nullptr ? context.entry->path.View() : StringView("(unknown)");
    Log::Error(LogWidgetAssetCook, "{Path}: the widget package {What}: {Error}", path, what,
               ErrorCodeName(error));
}

// compiled가 참이면 Compile 실패(InvalidWidgetAsset, detail = 위젯 진단 코드), 거짓이면 대표 에셋을
// 찾지 못한 구조 오류다(코드 None — 다른 쿠킹 처리기와 같은 꼴).
Result<void> WidgetCookFail(const CookContext& context, ErrorCode error, uint64 detail,
                            bool compiled) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory || !compiled
                                    ? AssetDiagnosticCode::None
                                    : AssetDiagnosticCode::InvalidWidgetAsset;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

} // namespace

CookDependencyRule WidgetAssetCookProcessor::ClassifyCookDependency(
    const AssetIndexEntry&, const TargetProfile&,
    const PackageDependencyEntry& dependency) const noexcept {
    return dependency.kind == PackageDependencyKind::Soft ? CookDependencyRule::Follow
                                                          : CookDependencyRule::Default;
}

Result<void> WidgetAssetCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& objects = *context.registry;
    Allocator& allocator = *context.allocator;
    ui::WidgetCompileDiagnostic diagnostic(allocator);
    ErrorCode failed = ErrorCode::None;
    {
        auto asset = objects.FindChild(context.access, context.package, StringView());
        if (!asset) {
            WidgetCookStructureError(context, "has no representative asset", asset.Error());
            return WidgetCookFail(context, asset.Error(), 0, false);
        }

        auto widgetAsset = objects.Resolve<ui::WidgetAsset>(context.access, asset.Value());
        if (!widgetAsset) {
            WidgetCookStructureError(context, "representative asset is not a widget asset",
                                     widgetAsset.Error());
            return WidgetCookFail(context, widgetAsset.Error(), 0, false);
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

        return WidgetCookFail(context, failed, static_cast<uint64>(diagnostic.code), true);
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
