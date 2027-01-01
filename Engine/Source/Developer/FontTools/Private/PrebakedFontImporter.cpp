#include "FontToolsLog.h"
#include "Prebaked/PrebakedCharacterSet.h"
#include "Prebaked/PrebakedGlyphCells.h"
#include "Prebaked/PrebakedOptions.h"
#include "Prebaked/PrebakedPageLayout.h"
#include "Prebaked/PrebakedPagePixels.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Font/Font.generated.h>
#include <Font/PrebakedFontImportOptions.generated.h>
#include <FontTools/PrebakedFontImporter.h>
#include <Object/ObjectRegistry.h>
#include <TextLayout/FontFileInfo.h>
#include <Texture/Texture.generated.h>

namespace rocks {

namespace {

using namespace prebaked_font;

constexpr Guid PrebakedFontImporterId{0x2f9b6d1ec4a74f30ull, 0x8d5316e97ab0c24bull};
constexpr StringView PrebakedFontExtensions[] = {"ttf", "ttc", "otf", "otc"};
constexpr StringView PrebakedFontRolePrefixes[] = {PrebakedFontCharactersRole};

// Font의 줄 치수가 쓰는 em의 크기다(UE와 같다).
constexpr float FontUnitsPerEm = 1024.0f;
// codePointMap의 값이 uint16이다. MissingCharacter를 넣어 센다.
constexpr usize MaxPrebakedCharacters = 65536;
// 로그에 적는 없는 문자의 수다.
constexpr usize MaxListedCharacters = 8;

// 구운 것 전부다. 에셋에 쓰기 전에 모두 만든다.
struct PrebakedResult {
    PrebakedResult(Allocator& allocator, const BakeSettings& settings) noexcept
        : characters(allocator), builder(allocator, settings), layout(allocator) {
    }

    CharacterSet characters;
    GlyphCellBuilder builder;
    PageLayout layout;
};

// 진행의 전체는 처음부터 정해져 있어야 하는데 페이지 수는 배치한 뒤에 안다. 문자마다 1, 페이지
// 전체에 문자의 1/8을 준다.
class PrebakedProgress {
public:
    PrebakedProgress(AssetImportContext& context, usize characterCount) noexcept
        : context_(context), characters_(characterCount), pages_(characterCount / 8 + 1) {
    }

    Result<void> ReportCharacters(usize done) noexcept {
        return context_.ReportProgress(math::Min(uint64{done}, characters_), characters_ + pages_);
    }

    Result<void> ReportPages(usize done, usize count) noexcept {
        return context_.ReportProgress(characters_ + pages_ * done / count, characters_ + pages_);
    }

private:
    AssetImportContext& context_;
    uint64 characters_;
    uint64 pages_;
};

// 글리프를 칸으로 넘기고 진행을 알린다. 취소하면 굽기가 멈춘다.
class PrebakedProgressSink final : public text::FontBakeSink {
public:
    PrebakedProgressSink(GlyphCellBuilder& builder, PrebakedProgress& progress) noexcept
        : builder_(builder), progress_(progress) {
    }

    Result<void> Begin(const text::FontBakeMetrics& metrics) noexcept override {
        return builder_.Begin(metrics);
    }

    Result<void> Add(const text::BakedGlyph& glyph, text::GlyphBitmap& bitmap) noexcept override {
        if (auto added = builder_.Add(glyph, bitmap); !added) {
            return added;
        }

        return progress_.ReportCharacters(glyph.index + 1);
    }

private:
    GlyphCellBuilder& builder_;
    PrebakedProgress& progress_;
};

// 옵션이나 원본 때문인 오류면 진단을 남긴다. 그 밖(할당 실패, 취소)은 그대로 돌려준다.
Result<void> FailStage(AssetImportContext& context, Result<void> failed) noexcept {
    switch (failed.Error()) {
    case ErrorCode::InvalidArgument:
    case ErrorCode::CapacityExceeded:
        return context.Fail(AssetDiagnosticCode::InvalidImportOption, failed.Error());
    case ErrorCode::CorruptData:
    case ErrorCode::NotFound:
        return context.Fail(AssetDiagnosticCode::InvalidSource, failed.Error());
    default:
        return failed;
    }
}

// 파일이 글꼴이고 고른 하위 face가 있는지 본다.
Result<void> CheckPrebakedSource(AssetImportContext& context, const AssetImportSource& source,
                                 int32 subFaceIndex) noexcept {
    auto file = text::ReadFontFileInfo(source.bytes);
    if (!file) {
        const bool unsupported = file.Error() == ErrorCode::Unsupported;
        Log::Error(LogFontTools, "'{Path}' cannot be baked: {Reason}", source.path,
                   unsupported ? "it is not a TrueType or OpenType font file"
                               : "the font file is truncated or corrupt");
        return context.Fail(unsupported ? AssetDiagnosticCode::UnsupportedSourceFormat
                                        : AssetDiagnosticCode::InvalidSource,
                            file.Error());
    }

    if (static_cast<uint32>(subFaceIndex) >= file.Value().faceCount) {
        Log::Error(LogFontTools,
                   "'{Path}' cannot be baked: subFaceIndex is {Index} but the file has {Count} "
                   "fonts",
                   source.path, subFaceIndex, file.Value().faceCount);
        return context.Fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 굽기 함수의 실패를 알린다.
Result<void> FailBake(AssetImportContext& context, const AssetImportSource& source,
                      const BakeSettings& settings, const text::FontBakeFailure& failure,
                      Result<void> failed) noexcept {
    using text::FontBakeProblem;
    StringView reason;
    AssetDiagnosticCode code = AssetDiagnosticCode::InvalidImportOption;
    switch (failure.problem) {
    case FontBakeProblem::None:
        return FailStage(context, Move(failed));
    case FontBakeProblem::UnreadableFont:
        reason = "the font cannot be opened";
        code = AssetDiagnosticCode::InvalidSource;
        break;
    case FontBakeProblem::UnreadableGlyph:
        Log::Error(LogFontTools, "'{Path}' cannot be baked: U+{CodePoint:04X} cannot be drawn",
                   source.path, failure.codePoint);
        return context.Fail(AssetDiagnosticCode::InvalidSource, failed.Error());
    case FontBakeProblem::GlyphTooLarge:
        Log::Error(LogFontTools,
                   "'{Path}' cannot be baked: U+{CodePoint:04X} is too large; use a smaller height "
                   "or distanceFieldScale",
                   source.path, failure.codePoint);
        return context.Fail(code, failed.Error());
    case FontBakeProblem::NoUnicodeCharacterMap:
        reason = "the font has no Unicode character map; if it is a symbol font, set characterSet "
                 "to Symbol";
        code = AssetDiagnosticCode::InvalidSource;
        break;
    case FontBakeProblem::NoSymbolCharacterMap:
        reason = "the font has no symbol character map; set characterSet to Default";
        break;
    case FontBakeProblem::SubFaceOutOfRange:
        reason = "the font has no sub-face with that subFaceIndex";
        break;
    case FontBakeProblem::NeedsOutlines:
        reason = "the font has only bitmaps, which cannot be made italic";
        break;
    case FontBakeProblem::StrikesTooSmall:
        if (settings.distanceField) {
            Log::Error(LogFontTools,
                       "'{Path}' cannot be baked: the font has only bitmaps and all of them are "
                       "smaller than {Pixels} pixels, which is height ({Height}) times "
                       "distanceFieldScale ({Scale}); use a smaller distanceFieldScale or height",
                       source.path, int64{settings.height} * settings.scale, settings.height,
                       settings.scale);
            return context.Fail(code, failed.Error());
        }

        reason = "the font has only bitmaps and all of them are smaller than height";
        break;
    }

    Log::Error(LogFontTools, "'{Path}' cannot be baked: {Reason}", source.path, reason);
    return context.Fail(code, failed.Error());
}

// 고른 문자 가운데 글꼴에 없는 것과 그려도 보이지 않는 것을 알린다. 경고할 수를 missingNamed에
// 둔다.
Result<void> ReportCoverage(const PrebakedResult& result, Span<const GlyphCell> cells,
                            StringView path, uint64& missingNamed) noexcept {
    StringBuilder<> listed(result.characters.codePoints.GetAllocator());
    const Span<const uint32> named = result.characters.named.View();
    usize nextNamed = 0;
    usize nextCell = 0;
    uint64 missingInRanges = 0;
    uint64 blank = 0;
    for (const uint32 codePoint : result.characters.codePoints) {
        const bool isNamed = nextNamed < named.Size() && named[nextNamed] == codePoint;
        nextNamed += isNamed ? 1 : 0;
        if (nextCell < cells.Size() && cells[nextCell].codePoint == codePoint) {
            blank += !cells[nextCell].hasInk && !MayBeBlank(codePoint) ? 1 : 0;
            ++nextCell;
            continue;
        }

        if (!IsExpectedInFont(codePoint)) {
            continue;
        }

        if (!isNamed) {
            ++missingInRanges;
            continue;
        }

        if (missingNamed < MaxListedCharacters) {
            if (auto added =
                    listed.TryAppendFormat("{}U+{:04X}", missingNamed == 0 ? "" : ", ", codePoint);
                !added) {
                return added;
            }
        }

        ++missingNamed;
    }

    if (missingNamed != 0) {
        Log::Warning(LogFontTools,
                     "'{Path}' does not have {Count} of the chosen characters: {Characters}{More}",
                     path, missingNamed, listed.View(),
                     missingNamed > MaxListedCharacters ? ", ..." : "");
    }

    if (missingInRanges != 0) {
        Log::Info(LogFontTools, "'{Path}' does not have {Count} characters of the chosen ranges",
                  path, missingInRanges);
    }

    if (blank != 0) {
        Log::Info(LogFontTools, "{Count} characters of '{Path}' are drawn empty", blank, path);
    }

    return Result<void>::Success();
}

// 칸을 페이지에 놓는다. 까닭은 로그에 적는다.
Result<void> LayOutCells(const BakeSettings& settings, Span<const GlyphCell> cells,
                         PageLayout& out) noexcept {
    Array<CellSize> sizes(out.pages.GetAllocator());
    if (auto reserved = sizes.TryReserve(cells.Size()); !reserved) {
        return reserved;
    }

    for (const GlyphCell& cell : cells) {
        (void)sizes.TryPushBack({cell.width, cell.height});
    }

    const PageLimits limits{settings.pageWidth, settings.pageMaxHeight, settings.paddingX,
                            settings.paddingY};
    usize tooLarge = 0;
    auto placed = LayOutPages(sizes.View(), limits, out, tooLarge);
    if (!placed && placed.Error() == ErrorCode::InvalidArgument) {
        const GlyphCell& cell = cells[tooLarge];
        Log::Error(LogFontTools,
                   "U+{CodePoint:04X} does not fit in a page; pageWidth must be at least {Width} "
                   "and pageMaxHeight at least {Height}",
                   cell.codePoint, cell.width + 2 * settings.paddingX,
                   cell.height + 2 * settings.paddingY);
    } else if (!placed && placed.Error() == ErrorCode::CapacityExceeded) {
        Log::Error(LogFontTools,
                   "The characters need more than {Pages} pages or {Pixels} pixels; bake fewer "
                   "characters, use a smaller height, or use larger pages",
                   MaxPages, MaxPagePixels);
    }

    return placed;
}

// 원본을 구워 배치까지 한다. 에셋은 건드리지 않는다.
Result<void> BakeSource(AssetImportContext& context, text::FontGlyphBaker baker,
                        const BakeSettings& settings, PrebakedProgress& progress,
                        PrebakedResult& result) noexcept {
    const AssetImportSource& source = context.Sources()[0];
    text::FontBakeRequest request;
    request.subFaceIndex = settings.subFaceIndex;
    request.pixelHeight = static_cast<uint32>(settings.height * settings.scale);
    request.antialiasing = settings.antialiasing;
    request.hinting = settings.hinting;
    request.bold = settings.bold;
    request.italic = settings.italic;
    request.symbolCharacters = settings.symbolCharacters;
    request.codePoints = result.characters.codePoints.View();
    PrebakedProgressSink sink(result.builder, progress);
    text::FontBakeFailure failure;
    if (auto baked =
            baker(context.Registry().ObjectAllocator(), source.bytes, request, sink, failure);
        !baked) {
        return FailBake(context, source, settings, failure, Move(baked));
    }

    if (result.builder.BakedCount() == 0) {
        Log::Error(LogFontTools, "'{Path}' has none of the chosen characters", source.path);
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::NotFound);
    }

    if (result.builder.BakedCount() + 1 > MaxPrebakedCharacters) {
        Log::Error(LogFontTools, "{Count} characters were chosen; a font can have {Maximum}",
                   result.builder.BakedCount(), MaxPrebakedCharacters - 1);
        return context.Fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::CapacityExceeded);
    }

    // 없는 문자의 칸을 넣기 전에 센다.
    uint64 missingNamed = 0;
    if (auto reported =
            ReportCoverage(result, result.builder.Cells().View(), source.path, missingNamed);
        !reported) {
        return reported;
    }

    if (missingNamed != 0) {
        if (auto warned = context.Warn(AssetDiagnosticCode::FontCharactersMissing, missingNamed);
            !warned) {
            return warned;
        }
    }

    if (auto finished = result.builder.Finish(); !finished) {
        return FailStage(context, Move(finished));
    }

    if (auto placed = LayOutCells(settings, result.builder.Cells().View(), result.layout);
        !placed) {
        return FailStage(context, Move(placed));
    }

    return Result<void>::Success();
}

// 페이지 하나의 텍스처를 채운다.
Result<void> WritePage(AssetImportContext& context, const BakeSettings& settings, ObjectHandle page,
                       CellSize size, const BulkDataRef& bulk) noexcept {
    auto borrowed = context.Registry().ResolveForWrite<Texture2D>(context.Access(), page);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    Texture2D& texture = *value.Value();
    texture.source.format = TextureSourceFormat::RGBA8;
    texture.source.sizeX = static_cast<uint32>(size.width);
    texture.source.sizeY = static_cast<uint32>(size.height);
    texture.source.numSlices = 1;
    texture.source.numMips = 1;
    texture.source.numLayers = 1;
    texture.source.bulk = bulk;
    // 옵션이 정하는 설정이다. 옛 값이 남으면 마스크가 틀리게 나온다.
    texture.compressionSettings = settings.alphaOnly ? TextureCompressionSettings::DistanceFieldFont
                                                     : TextureCompressionSettings::Default;
    texture.srgb = settings.alphaOnly ? 0 : 1;
    texture.mipGenSettings = TextureMipGenSettings::NoMipmaps;
    if (!context.IsExistingOutput(page)) {
        texture.lodGroup = TextureGroup::UI;
        texture.neverStream = 1;
        texture.addressX = TextureAddress::Clamp;
        texture.addressY = TextureAddress::Clamp;
    }

    return Result<void>::Success();
}

// 문자 표를 만든다.
Result<void> FillCharacters(Span<const GlyphCell> cells, const PageLayout& layout,
                            PrebakedFontData& out) noexcept {
    if (auto reserved = out.characters.TryReserve(cells.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.codePointMap.Reserve(cells.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < cells.Size(); ++index) {
        const GlyphCell& cell = cells[index];
        const CellPlace& place = layout.places[index];
        FontCharacter character;
        character.startU = place.x;
        character.startV = place.y;
        character.sizeU = cell.width;
        character.sizeV = cell.height;
        character.pageIndex = static_cast<uint8>(place.page);
        character.horizontalOffset = cell.horizontalOffset;
        character.verticalOffset = cell.verticalOffset;
        character.advance = cell.advance;
        (void)out.characters.TryPushBack(character);
        if (auto mapped =
                out.codePointMap.Insert(uint32{cell.codePoint}, static_cast<uint16>(index));
            !mapped) {
            return Result<void>::Failure(mapped.Error());
        }
    }

    return Result<void>::Success();
}

// Font의 구운 데이터를 data로 바꾼다. 페이지 참조는 pages다.
Result<void> WriteFont(AssetImportContext& context, ObjectHandle font, PrebakedFontData& data,
                       Span<const ObjectHandle> pages) noexcept {
    ObjectRegistry& registry = context.Registry();
    auto borrowed = registry.ResolveForWrite<Font>(context.Access(), font);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    PrebakedFontData& target = value.Value()->prebaked;
    if (auto assigned = registry.AssignReferences(context.Access(), font, target.pages, pages);
        !assigned) {
        return assigned;
    }

    target.characters = Move(data.characters);
    target.pageInfos = Move(data.pageInfos);
    target.codePointMap = Move(data.codePointMap);
    target.distanceFieldRadius = data.distanceFieldRadius;
    target.emScale = data.emScale;
    target.ascent = data.ascent;
    target.descent = data.descent;
    target.leading = data.leading;
    target.kerning = data.kerning;
    if (!context.IsExistingOutput(font)) {
        value.Value()->cacheType = FontCacheType::Prebaked;
    }

    return Result<void>::Success();
}

// 출력을 만들고 채운다. 이름이 찼거나 길다는 오류, 화소의 저장, 취소는 모두 에셋의 칸을 쓰기 전에
// 끝난다. 열린 채 하는 재임포트는 이미 쓴 칸을 되돌리지 않기 때문이다.
Result<void> WriteOutputs(AssetImportContext& context, ObjectHandle font,
                          const BakeSettings& settings, PrebakedProgress& progress,
                          PrebakedResult& result) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    const Span<const GlyphCell> cells = result.builder.Cells().View();
    const PageLayout& layout = result.layout;
    const usize pageCount = layout.pages.Size();
    Array<ObjectHandle> pages(allocator);
    for (usize index = 0; index < pageCount; ++index) {
        auto key = TryFormat(allocator, "Page{}", index);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        auto page = context.Output(key.Value().View(), TypeIdOf<Texture2D>());
        if (!page) {
            return Result<void>::Failure(page.Error());
        }

        if (auto added = pages.TryPushBack(page.Value()); !added) {
            return added;
        }
    }

    PrebakedFontData data(allocator);
    Array<BulkDataRef> bulks(allocator);
    for (usize index = 0; index < pageCount; ++index) {
        Array<uint8> pixels(allocator);
        if (auto composed = ComposePage(settings, cells, layout, index, pixels); !composed) {
            return composed;
        }

        auto bulk = context.AddBulk(pages[index], Move(pixels));
        if (!bulk) {
            return Result<void>::Failure(bulk.Error());
        }

        if (auto added = bulks.TryPushBack(bulk.Value()); !added) {
            return added;
        }

        FontPageInfo info;
        info.width = layout.pages[index].width;
        info.height = layout.pages[index].height;
        info.sourceHash = bulk.Value().hash;
        if (auto added = data.pageInfos.TryPushBack(info); !added) {
            return added;
        }

        if (auto reported = progress.ReportPages(index + 1, pageCount); !reported) {
            return reported;
        }
    }

    if (auto filled = FillCharacters(cells, layout, data); !filled) {
        return filled;
    }

    const LineMetrics& metrics = result.builder.Metrics();
    data.distanceFieldRadius = settings.distanceFieldRadius;
    data.emScale = FontUnitsPerEm / static_cast<float>(settings.height);
    data.ascent = static_cast<float>(metrics.ascent) * data.emScale;
    data.descent = metrics.descent * data.emScale;
    data.leading = metrics.leading * data.emScale;
    data.kerning = settings.kerning;
    for (usize index = 0; index < pageCount; ++index) {
        if (auto written =
                WritePage(context, settings, pages[index], layout.pages[index], bulks[index]);
            !written) {
            return written;
        }
    }

    return WriteFont(context, font, data, pages.View());
}

// font가 있던 글꼴이면 Prebaked인지 본다. 종류를 On Demand로 되돌린 글꼴에도 임포트 기록이 남아
// 있어 재임포트가 여기까지 온다.
Result<void> CheckFontType(AssetImportContext& context, ObjectHandle font) noexcept {
    if (!context.IsExistingOutput(font)) {
        return Result<void>::Success();
    }

    auto borrowed = context.Registry().Resolve<Font>(context.Access(), font);
    auto value = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    if (value.Value()->cacheType == FontCacheType::Prebaked) {
        return Result<void>::Success();
    }

    Log::Error(LogFontTools, "This font is On Demand. Change its Font Type to Prebaked to bake it "
                             "again.");
    return context.Fail(AssetDiagnosticCode::FontNotPrebaked, ErrorCode::Unsupported);
}

} // namespace

PrebakedFontImporter::PrebakedFontImporter() noexcept {
    info_.id = PrebakedFontImporterId;
    info_.name = PrebakedFontImporterName;
    info_.version = PrebakedFontImporterVersion;
    info_.outputType = TypeIdOf<Font>();
    info_.optionsType = TypeIdOf<PrebakedFontImportOptions>();
    info_.readableExtensions = Span<const StringView>(PrebakedFontExtensions);
    info_.rolePrefixes = Span<const StringView>(PrebakedFontRolePrefixes);
    info_.reportsProgress = true;
}

Result<void> PrebakedFontImporter::Import(AssetImportContext& context) noexcept {
    const Span<const AssetImportSource> sources = context.Sources();
    if (sources.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (baker_ == nullptr) {
        Log::Error(LogFontTools,
                   "Fonts cannot be baked because this program did not set the function that draws "
                   "glyphs (PrebakedFontImporter::SetBaker)");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 굽기 전에 본다. 큰 글꼴의 굽기는 오래 걸린다.
    const auto font = context.Output({}, info_.outputType);
    if (!font) {
        return Result<void>::Failure(font.Error());
    }

    if (auto checked = CheckFontType(context, font.Value()); !checked) {
        return checked;
    }

    Allocator& allocator = context.Registry().ObjectAllocator();
    const PrebakedFontImportOptions defaults(allocator);
    const void* given = context.Options();
    const PrebakedFontImportOptions& options =
        given == nullptr ? defaults : *static_cast<const PrebakedFontImportOptions*>(given);
    BakeSettings settings;
    if (auto resolved = ResolveSettings(options, settings); !resolved) {
        return FailStage(context, Move(resolved));
    }

    // 고정 역할인 글꼴 파일이 첫째이고 나머지는 문자 파일이다.
    if (auto checked = CheckPrebakedSource(context, sources[0], settings.subFaceIndex); !checked) {
        return checked;
    }

    PrebakedResult result(allocator, settings);
    if (auto selected =
            SelectCharacters(options, sources.Slice(1, sources.Size() - 1), result.characters);
        !selected) {
        return FailStage(context, Move(selected));
    }

    PrebakedProgress progress(context, result.characters.codePoints.Size());
    if (auto baked = BakeSource(context, baker_, settings, progress, result); !baked) {
        return baked;
    }

    return WriteOutputs(context, font.Value(), settings, progress, result);
}

Result<void> RegisterPrebakedFontImporter(void* state, AssetImporterTable& table,
                                          Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    auto registered = table.Register(*static_cast<PrebakedFontImporter*>(state));
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    (void)tokens.TryPushBack(Move(registered.Value()));
    return Result<void>::Success();
}

} // namespace rocks
