#include "FontCookSupport.h"
#include "FontToolsLog.h"

#include <AssetCooker/CookBulkSource.h>
#include <Font/FontFace.generated.h>
#include <Font/FontValidation.h>
#include <FontTools/FontFaceCook.h>
#include <Object/ObjectRegistry.h>
#include <TargetProfiles/TargetProfile.h>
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

Result<void> SetSource(const CookContext& context, ObjectHandle face,
                       const BulkDataRef& source) noexcept {
    auto borrowed = context.registry->ResolveForWrite<FontFace>(context.access, face);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    value.Value()->sourceData = source;
    return Result<void>::Success();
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

    if (context.bulkSource == nullptr) {
        return font_cook::Fail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto read = context.bulkSource->ReadTransientBulk(facts.source, scratch);
    if (!read) {
        return font_cook::Fail(context, AssetDiagnosticCode::InvalidSource, read.Error());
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

// 읽은 byte를 쿠킹할 자리에 더하고 그 ref를 준다. 화면이 없는 프로파일이면 빈 ref다.
Result<BulkDataRef> PlaceSource(const CookContext& context, const FaceFacts& facts,
                                Span<const uint8> bytes, CookChainedBulkSource& bulk) noexcept {
    if (context.profile->graphicsBackends.IsEmpty()) {
        return Result<BulkDataRef>::Success(BulkDataRef{});
    }

    auto placed =
        bulk.Add(bytes, facts.policy == FontLoadingPolicy::Inline ? PackageBulkPlacement::Package
                                                                  : PackageBulkPlacement::Sidecar);
    if (!placed) {
        return placed;
    }

    // Add는 받은 byte의 해시를 새로 계산하므로, 손상된 원본이 새 해시로 통과하지 않게 견준다.
    if (placed.Value().rawBytes != facts.source.rawBytes ||
        placed.Value().hash != facts.source.hash) {
        return Result<BulkDataRef>::Failure(ErrorCode::CorruptData);
    }

    return placed;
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

    CookChainedBulkSource bulk(*context.allocator, context.bulkSource);
    auto placed = PlaceSource(context, facts.Value(), bytes, bulk);
    if (!placed) {
        return font_cook::Fail(context,
                               placed.Error() == ErrorCode::CorruptData
                                   ? AssetDiagnosticCode::InvalidSource
                                   : AssetDiagnosticCode::None,
                               placed.Error());
    }

    if (auto set = SetSource(context, face.Value(), placed.Value()); !set) {
        return font_cook::Fail(context, AssetDiagnosticCode::None, set.Error());
    }

    CookContext write = context;
    write.bulkSource = &bulk;
    const Result<void> cooked = WriteCookedPackage(write, 0);
    // 되돌리지 못하면 에디터 객체가 쿠킹의 ref를 쥔 채 남으므로 쓰기 오류보다 먼저 알린다.
    if (auto restored = SetSource(context, face.Value(), facts.Value().source); !restored) {
        return font_cook::Fail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return cooked ? Result<void>::Success() : Result<void>::Failure(cooked.Error());
}

Result<void> RegisterFontFaceCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<FontFace>(), *static_cast<const FontFaceCookProcessor*>(state));
}

} // namespace rocks
