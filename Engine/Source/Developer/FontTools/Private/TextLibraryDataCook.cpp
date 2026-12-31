#include "FontCookSupport.h"
#include "FontToolsLog.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Font/TextLibraryData.generated.h>
#include <FontTools/TextLibraryDataCook.h>

namespace rocks {

Result<void> TextLibraryDataCookProcessor::Cook(CookContext& context) const noexcept {
    auto asset = font_cook::FindAsset(context, TypeIdOf<TextLibraryData>());
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto source = font_cook::BulkField(context, asset.Value(), &TextLibraryData::data);
    if (!source) {
        return font_cook::Fail(context, AssetDiagnosticCode::None, source.Error());
    }

    if (source.Value().IsEmpty()) {
        Log::Error(LogFontTools, "{Path}: the text library data is empty",
                   font_cook::AssetPath(context));
        return font_cook::Fail(context, AssetDiagnosticCode::InvalidSource, ErrorCode::NotReady);
    }

    // 서버도 자료를 읽어 손상을 찾는다. 클라이언트 쿠킹만 실패하는 에셋을 남기지 않는다.
    Array<uint8> scratch(*context.allocator);
    auto bytes = font_cook::ReadBulk(context, source.Value(), scratch);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    return font_cook::WriteWithBulk(context, asset.Value(), &TextLibraryData::data, source.Value(),
                                    bytes.Value(), PackageBulkPlacement::Package);
}

Result<void> RegisterTextLibraryDataCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<TextLibraryData>(),
                          *static_cast<const TextLibraryDataCookProcessor*>(state));
}

} // namespace rocks
