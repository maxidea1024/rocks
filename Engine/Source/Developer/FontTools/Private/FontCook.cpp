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

    const FontIssue* refused = nullptr;
    for (const FontIssue& issue : issues) {
        if (issue.kind == FontIssue::Kind::PageContentChanged) {
            // 페이지를 손질한 것은 바른 작업이다. 다시 구운 글꼴의 페이지를 함께 쓰는 사본일 수도
            // 있어 알리기만 한다.
            Log::Warning(LogFontTools, "{Path}: page {Item}: {Issue}",
                         font_cook::AssetPath(context), issue.item, DescribeFontIssue(issue.kind));
            continue;
        }

        refused = refused == nullptr ? &issue : refused;
        Log::Error(LogFontTools,
                   "{Path}: the font can't be cooked: {Issue} ({Part}, sub typeface "
                   "{SubTypeface}, item {Item})",
                   font_cook::AssetPath(context), DescribeFontIssue(issue.kind),
                   FontIssuePartName(issue.part), issue.subTypeface, issue.item);
    }

    // 알림 SubFaceCountUnknown도 거부한다. 번호가 맞는지 모르는 글꼴을 배포하지 않는다.
    if (refused != nullptr) {
        return font_cook::Fail(context, AssetDiagnosticCode::InvalidFontAsset,
                               ErrorCode::InvalidArgument, static_cast<uint64>(refused->kind));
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
