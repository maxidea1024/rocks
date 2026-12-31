#include <UiAssetTools/RichTextStyleSheetCook.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>
#include <UiWidget/Text/RichTextStyleSheet.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogRichTextStyleSheetCook{"UiAssetTools.Cook"};

// context의 시트 항목을 검사한다. found는 대표 에셋이 시트였는지다(거짓이면 구조 오류).
Result<void> CheckCookedStyleSheet(const CookContext& context, bool& found) noexcept {
    ObjectRegistry& objects = *context.registry;
    auto asset = objects.FindChild(context.access, context.package, StringView());
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto sheet = objects.Resolve<ui::RichTextStyleSheet>(context.access, asset.Value());
    if (!sheet) {
        return Result<void>::Failure(sheet.Error());
    }

    found = true;
    auto data = sheet.Value().Get().Value()->CreateData(*context.allocator);
    return data ? Result<void>::Success() : Result<void>::Failure(data.Error());
}

} // namespace

Result<void> RichTextStyleSheetCookProcessor::Cook(CookContext& context) const noexcept {
    bool found = false;
    auto checked = CheckCookedStyleSheet(context, found);
    if (checked) {
        return WriteCookedPackage(context, 0);
    }

    const ErrorCode error = checked.Error();
    const bool invalid = found && error != ErrorCode::OutOfMemory;
    if (error != ErrorCode::OutOfMemory) {
        const StringView path =
            context.entry != nullptr ? context.entry->path.View() : StringView("(unknown)");
        const StringView what = found ? StringView("has an invalid or duplicate style")
                                      : StringView("package has no style sheet asset");
        Log::Error(LogRichTextStyleSheetCook, "{Path}: the rich text style sheet {What}: {Error}",
                   path, what, ErrorCodeName(error));
    }

    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code =
            invalid ? AssetDiagnosticCode::InvalidWidgetAsset : AssetDiagnosticCode::None;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail =
            invalid ? static_cast<uint64>(ui::WidgetCompileDiagnosticCode::TextStyleSheetInvalid)
                    : 0;
    }

    return checked;
}

Result<void> RegisterRichTextStyleSheetCookProcessor(void* state,
                                                     CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<ui::RichTextStyleSheet>(),
                          *static_cast<const RichTextStyleSheetCookProcessor*>(state));
}

} // namespace rocks
