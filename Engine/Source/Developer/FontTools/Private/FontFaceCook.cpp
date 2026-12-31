#include "FontCookSupport.h"
#include "FontToolsLog.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Font/FontFace.generated.h>
#include <Font/FontValidation.h>
#include <FontTools/FontFaceCook.h>
#include <TextLayout/FontFileInfo.h>

namespace rocks {

namespace {

// 쿠킹이 쓰는 FontFace의 칸이다.
struct FaceFacts {
    BulkDataRef source{};
    FontLoadingPolicy policy = FontLoadingPolicy::LazyLoad;
    int32 subFaceCount = 0;
};

Result<FaceFacts> ReadFacts(const CookContext& context, ObjectHandle face) noexcept {
    using Out = Result<FaceFacts>;
    auto borrowed = context.registry->Resolve<FontFace>(context.access, face);
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Out::Failure(value.Error());
    }

    const FontFace& data = *value.Value();
    return Out::Success({data.sourceData, data.loadingPolicy, data.subFaceCount});
}

Result<void> CheckSettings(const CookContext& context, ObjectHandle face) noexcept {
    Array<FontFaceIssue> issues(*context.allocator);
    if (auto checked = ValidateFontFace(*context.registry, context.access, face, issues);
        !checked) {
        return font_cook::Fail(context, AssetDiagnosticCode::None, checked.Error());
    }

    for (const FontFaceIssue issue : issues) {
        Log::Error(LogFontTools, "{Path}: the font face can't be cooked: {Issue}",
                   font_cook::AssetPath(context), DescribeFontFaceIssue(issue));
    }

    return issues.IsEmpty()
               ? Result<void>::Success()
               : font_cook::Fail(context, AssetDiagnosticCode::InvalidFontAsset,
                                 ErrorCode::InvalidArgument, static_cast<uint64>(issues[0]));
}

// 글꼴 파일을 읽어 bytes에 두고 검사한다. bytes는 scratch나 bulk 원본의 것이라 bulk 원본을 다시
// 부를 때까지 유효하다.
Result<void> ReadSource(const CookContext& context, const FaceFacts& facts, Array<uint8>& scratch,
                        Span<const uint8>& bytes) noexcept {
    if (facts.source.IsEmpty()) {
        Log::Error(LogFontTools, "{Path}: the font face has no font file",
                   font_cook::AssetPath(context));
        return font_cook::Fail(context, AssetDiagnosticCode::InvalidSource, ErrorCode::NotReady);
    }

    auto read = font_cook::ReadBulk(context, facts.source, scratch);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    bytes = read.Value();
    auto file = text::ReadFontFileInfo(bytes);
    if (!file) {
        Log::Error(LogFontTools, "{Path}: the font file can't be used: {Reason}",
                   font_cook::AssetPath(context),
                   file.Error() == ErrorCode::Unsupported
                       ? "it is not a TrueType or OpenType font file"
                       : "it is damaged or cut off");
        return font_cook::Fail(context, AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData);
    }

    const uint32 count = file.Value().faceCount;
    if (facts.subFaceCount < 0 || static_cast<uint32>(facts.subFaceCount) != count) {
        Log::Error(LogFontTools,
                   "{Path}: the font file has {Count} faces but the asset says {Stored}. Reimport "
                   "the font file.",
                   font_cook::AssetPath(context), count, facts.subFaceCount);
        return font_cook::Fail(context, AssetDiagnosticCode::InvalidFontAsset,
                               ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> FontFaceCookProcessor::Cook(CookContext& context) const noexcept {
    auto face = font_cook::FindAsset(context, TypeIdOf<FontFace>());
    if (!face) {
        return Result<void>::Failure(face.Error());
    }

    if (auto checked = CheckSettings(context, face.Value()); !checked) {
        return checked;
    }

    auto facts = ReadFacts(context, face.Value());
    if (!facts) {
        return font_cook::Fail(context, AssetDiagnosticCode::None, facts.Error());
    }

    // 서버도 원본을 검사한다. 클라이언트 쿠킹만 실패하는 에셋을 남기지 않는다.
    Array<uint8> scratch(*context.allocator);
    Span<const uint8> bytes;
    if (auto read = ReadSource(context, facts.Value(), scratch, bytes); !read) {
        return read;
    }

    return font_cook::WriteWithBulk(
        context, face.Value(), &FontFace::sourceData, facts.Value().source, bytes,
        facts.Value().policy == FontLoadingPolicy::Inline ? PackageBulkPlacement::Package
                                                          : PackageBulkPlacement::Sidecar);
}

Result<void> RegisterFontFaceCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<FontFace>(), *static_cast<const FontFaceCookProcessor*>(state));
}

} // namespace rocks
