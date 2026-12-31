#include "FontCookSupport.h"
#include "FontToolsLog.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Font/Font.generated.h>
#include <Font/FontValidation.h>
#include <FontTools/FontCook.h>

namespace rocks {

Result<void> FontCookProcessor::Cook(CookContext& context) const noexcept {
    auto font = font_cook::FindAsset(context, TypeIdOf<Font>());
    if (!font) {
        return Result<void>::Failure(font.Error());
    }

    Array<FontIssue> issues(*context.allocator);
    if (auto checked = ValidateFont(*context.registry, context.access, font.Value(), issues);
        !checked) {
        return font_cook::Fail(context, AssetDiagnosticCode::None, checked.Error());
    }

    for (const FontIssue& issue : issues) {
        Log::Error(LogFontTools,
                   "{Path}: the font can't be cooked: {Issue} ({Part}, sub typeface "
                   "{SubTypeface}, item {Item})",
                   font_cook::AssetPath(context), DescribeFontIssue(issue.kind),
                   FontIssuePartName(issue.part), issue.subTypeface, issue.item);
    }

    // 알림(SubFaceCountUnknown)도 거부한다. 번호가 맞는지 모르는 글꼴을 배포하지 않는다.
    if (!issues.IsEmpty()) {
        return font_cook::Fail(context, AssetDiagnosticCode::InvalidFontAsset,
                               ErrorCode::InvalidArgument, static_cast<uint64>(issues[0].kind));
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterFontCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<Font>(), *static_cast<const FontCookProcessor*>(state));
}

} // namespace rocks
