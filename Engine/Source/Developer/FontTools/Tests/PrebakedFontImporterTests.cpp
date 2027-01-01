#include "FontImportRig.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/MathUtility.h>
#include <Font/Font.generated.h>
#include <Font/FontModule.h>
#include <Font/FontValidation.h>
#include <FontTools/FontCook.h>
#include <FontTools/PrebakedFontImporter.h>
#include <Localization/Text.h>
#include <Progress/ProgressBinding.h>
#include <Progress/ProgressHub.h>
#include <TargetProfiles/TargetProfile.h>
#include <TextLayoutBackend/BakeFontGlyphs.h>
#include <Texture/Texture.generated.h>

// 미리 구운 글꼴 임포터의 시험이다(Docs/Design/Font 16.8·16.10절): 만드는 에셋, 그린 결과, 경고,
// 거부, 재임포트, 취소, 할당 실패, 쿠킹.
using namespace rocks;
namespace prebaked_font_importer_tests_file {

namespace {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::font_import_test;
using namespace rocks::import_scene_test;

// 문자 파일 하나다. role은 `characters:<이름>`이고 file은 SourceArt 아래의 이름이다.
struct CharacterFile {
    StringView role;
    StringView file;
};

struct PrebakedScene : FontImportRig {
    PrebakedScene(AssetEnv& env, Sources& sources, const char* tag,
                  text::FontGlyphBaker baker = &text::BakeFontGlyphs) noexcept
        : FontImportRig(env, sources, tag), tokens(env.allocator) {
        importer.SetBaker(baker);
        ready = scene.ready && RegisterFontTypes(env.modules) &&
                RegisterPrebakedFontImporter(&importer, scene.importers, tokens) &&
                service.Initialize();
    }

    bool PutText(StringView file, StringView text) noexcept {
        String path(env.allocator);
        return path.TryAppend("SourceArt/") && path.TryAppend(file) &&
               scene.PutSource(path.View(), text);
    }

    // 원본 목록이다. 글꼴은 마지막에 둔 파일이다.
    struct Inputs {
        explicit Inputs(Allocator& allocator) noexcept : paths(allocator), list(allocator) {
        }

        Array<String> paths;
        Array<AssetImportSourceInput> list;
    };

    bool Collect(bool withFont, std::initializer_list<CharacterFile> files, Inputs& out) noexcept {
        if (!out.paths.TryReserve(files.size() + 1)) {
            return false;
        }

        if (withFont) {
            if (!out.paths.TryPushBack(scene.Absolute(env.allocator, source.View())) ||
                !out.list.TryPushBack({DefaultImportSourceRole, out.paths[0].View()})) {
                return false;
            }
        }

        for (const CharacterFile& file : files) {
            String relative(env.allocator);
            if (!relative.TryAppend("SourceArt/") || !relative.TryAppend(file.file) ||
                !out.paths.TryPushBack(scene.Absolute(env.allocator, relative.View())) ||
                !out.list.TryPushBack({file.role, out.paths[out.paths.Size() - 1].View()})) {
                return false;
            }
        }

        return true;
    }

    ErrorCode Import(StringView path, std::initializer_list<StringView> options = {},
                     std::initializer_list<CharacterFile> files = {}) noexcept {
        Inputs inputs(env.allocator);
        Assignments assignments(env.allocator);
        for (const StringView option : options) {
            assignments.Add(option);
        }

        if (!Collect(true, files, inputs)) {
            return ErrorCode::OutOfMemory;
        }

        warnings.Clear();
        failure = AssetDiagnostic{};
        auto done =
            service.Import(scene.lock, path, inputs.list.View(), PrebakedFontImporterName,
                           assignments.list.View(), diagnostics, result, &warnings, &failure);
        return done ? ErrorCode::None : done.Error();
    }

    // files는 바꿀 문자 파일이다. replaces면 글꼴과 files가 새 원본의 전부다.
    ErrorCode Reimport(StringView path, std::initializer_list<StringView> options = {},
                       std::initializer_list<CharacterFile> files = {},
                       bool replaces = false) noexcept {
        Inputs inputs(env.allocator);
        Assignments assignments(env.allocator);
        for (const StringView option : options) {
            assignments.Add(option);
        }

        if (!Collect(replaces, files, inputs)) {
            return ErrorCode::OutOfMemory;
        }

        warnings.Clear();
        failure = AssetDiagnostic{};
        auto done = service.Reimport(scene.lock, path, inputs.list.View(), assignments.list.View(),
                                     diagnostics, result, &warnings, &failure, replaces);
        return done ? ErrorCode::None : done.Error();
    }

    // 새 임포트가 이 오류와 진단으로 실패하고 파일을 남기지 않는지다.
    bool Refuses(ErrorCode error, AssetDiagnosticCode code,
                 std::initializer_list<StringView> options = {},
                 std::initializer_list<CharacterFile> files = {}) noexcept {
        const usize packages = PackageFiles(scene);
        return Import("/Game/Bad", options, files) == error && failure.code == code &&
               PackageFiles(scene) == packages && service.Packages().Count() == 0;
    }

    // path의 Font에 ValidateFont가 찾는 잘못과 알림이 하나도 없는지다.
    bool IsClean(AssetService& reader, StringView path) noexcept {
        auto parsed = scene.layout.ParsePath(path);
        if (!parsed) {
            return false;
        }

        auto entry = reader.Index().FindByPath(parsed.Value());
        EditorPackageSet& packages = reader.Packages();
        Array<AssetId> before(env.allocator);
        if (!entry || !packages.CollectOpen(before) || !packages.Open(entry.Value()->id)) {
            return false;
        }

        auto font = packages.Registry().FindChild(packages.Access(),
                                                  packages.Find(entry.Value()->id)->package, "");
        Array<FontIssue> issues(env.allocator);
        const bool clean =
            font && ValidateFont(packages.Registry(), packages.Access(), font.Value(), issues) &&
            issues.IsEmpty();
        return packages.CloseOpened(before.View()) && clean;
    }

    // path의 Font를 화면이 있는 Windows용으로 쿠킹한 패키지다. 쿠킹하지 못하면 비어 있다.
    Array<uint8> Cook(StringView path) noexcept {
        Array<uint8> none(env.allocator);
        TargetProfile profile(env.allocator);
        String backend(env.allocator);
        auto parsed = scene.layout.ParsePath(path);
        if (!parsed || !profile.id.TryAssign("Windows") || !backend.TryAssign("D3D12") ||
            !profile.graphicsBackends.TryPushBack(Move(backend))) {
            return none;
        }

        auto entry = service.Index().FindByPath(parsed.Value());
        EditorPackageSet& packages = service.Packages();
        Array<AssetId> before(env.allocator);
        if (!entry || !packages.CollectOpen(before) || !packages.Open(entry.Value()->id)) {
            return none;
        }

        const PackageWriteOptions expected = CookedOptions();
        MemoryPackageSink sink(env.allocator);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &packages.Registry();
        context.access = packages.Access();
        context.package = packages.Find(entry.Value()->id)->package;
        context.entry = entry.Value();
        context.profile = &profile;
        context.profileSettings = expected.profileSettings;
        context.cookerVersion = expected.cookerVersion;
        context.sink = &sink;
        context.failure = &failure;
        const bool cooked = FontCookProcessor().Cook(context).IsOk();
        return packages.CloseOpened(before.View()) && cooked ? sink.Take() : Move(none);
    }

    // path의 Font가 codePoint를 구웠는지다.
    bool Has(StringView path, uint32 codePoint) noexcept {
        return With<Font>(path, [codePoint](const Font& font, Package&) noexcept {
            return font.prebaked.codePointMap.Find(codePoint) != nullptr;
        });
    }

    // U+007F의 칸을 뺀, 구운 문자의 수다.
    usize CharacterCount(StringView path) noexcept {
        usize count = 0;
        CHECK(With<Font>(path, [&count](const Font& font, Package&) noexcept {
            count = font.prebaked.characters.Size() - 1;
            return font.prebaked.codePointMap.Count() == font.prebaked.characters.Size();
        }));
        return count;
    }

    // 페이지의 화소 형식을 정하는 설정이 이것인지다.
    bool IsPage(StringView path, TextureCompressionSettings compression, bool srgb,
                TextureGroup group) noexcept {
        return With<Texture2D>(path, [&](const Texture2D& page, Package&) noexcept {
            return page.compressionSettings == compression && (page.srgb != 0) == srgb &&
                   page.lodGroup == group;
        });
    }

    Array<uint8> File(StringView relative) noexcept {
        Array<uint8> copy(env.allocator);
        CHECK(copy.TryAppend(scene.files.Bytes(relative)));
        return copy;
    }

    PrebakedFontImporter importer;
    // 임포터보다 먼저 놓는다.
    Array<AssetImporterRegistration> tokens;
};

// 정한 대로 굽거나 실패하는 굽기 함수다. 글자는 모두 4×4 네모다.
struct FakeBake {
    ErrorCode error = ErrorCode::None;
    text::FontBakeProblem problem = text::FontBakeProblem::None;
    // 글리프를 그리지 않는다(문자가 아주 많을 때).
    bool blank = false;
    // 이 작업을 취소한다. cancelAt번째 글리프를 넘기기 전이고, 글리프의 수 이상이면 다 넘긴 뒤다.
    ProgressTaskId cancelTask{};
    usize cancelAt = 0;
    bool cancels = false;
    // 받는 쪽이 글리프를 모두 받았다. 굽기 함수가 적는다.
    bool deliveredAll = false;
};

FakeBake fakeBake;

Result<void> BakeSquares(Allocator& allocator, Span<const uint8>,
                         const text::FontBakeRequest& request, text::FontBakeSink& sink,
                         text::FontBakeFailure& failure) noexcept {
    if (fakeBake.error != ErrorCode::None) {
        failure.problem = fakeBake.problem;
        failure.codePoint = 'A';
        return Result<void>::Failure(fakeBake.error);
    }

    if (auto begun = sink.Begin({.ascender = 8.0f, .descender = 2.0f}); !begun) {
        return begun;
    }

    const usize count = request.codePoints.Size();
    for (usize index = 0; index <= count; ++index) {
        if (fakeBake.cancels && index == fakeBake.cancelAt) {
            CHECK(ProgressHub::Get().RequestCancel(fakeBake.cancelTask));
        }

        text::BakedGlyph glyph;
        glyph.codePoint = index < count ? request.codePoints[index] : 0x7F;
        glyph.index = index;
        glyph.isMissingGlyph = index == count;
        glyph.advance = 5.0f;
        text::GlyphBitmap bitmap(allocator);
        if (!fakeBake.blank) {
            bitmap.width = 4;
            bitmap.height = 4;
            bitmap.bearingY = 4;
            if (auto sized = bitmap.pixels.TryResize(16); !sized) {
                return sized;
            }

            for (uint8& pixel : bitmap.pixels) {
                pixel = 255;
            }
        }

        if (auto added = sink.Add(glyph, bitmap); !added) {
            return added;
        }
    }

    fakeBake.deliveredAll = true;
    if (fakeBake.cancels && fakeBake.cancelAt > count) {
        CHECK(ProgressHub::Get().RequestCancel(fakeBake.cancelTask));
    }

    return Result<void>::Success();
}

// 이 스레드에 바인딩한 취소할 수 있는 작업이다.
struct BoundTask {
    explicit BoundTask(Allocator& allocator) noexcept {
        if (!ProgressHub::Get().Initialize(allocator, {})) {
            return;
        }

        const Text title = Text::FromValue("Importing");
        ProgressTaskDesc desc;
        desc.title = &title;
        desc.cancel = ProgressCancel::UserCancellable;
        if (auto begun = ProgressHub::Get().Begin(desc)) {
            task = Move(begun.Value());
        }
    }

    ~BoundTask() {
        if (task.IsValid()) {
            CHECK(task.Finish(ProgressOutcome::Succeeded));
        }

        ProgressHub::Get().Shutdown();
    }

    ProgressTaskHandle task;
};

class AcceptingObserver final : public AssetReimportObserver {
public:
    Result<void> OnBeforeWrite(AssetId, ObjectHandle) noexcept override {
        ++calls;
        return Result<void>::Success();
    }

    usize calls = 0;
};

constexpr int32 CanvasWidth = 128;
constexpr int32 CanvasHeight = 48;

// 겹친 자리는 큰 값을 둔다.
struct Canvas {
    explicit Canvas(Allocator& allocator) noexcept : pixels(allocator) {
        CHECK(pixels.TryResize(static_cast<usize>(CanvasWidth) * CanvasHeight));
    }

    void Put(int32 x, int32 y, uint8 value) noexcept {
        if (value == 0) {
            return;
        }

        if (x < 0 || y < 0 || x >= CanvasWidth || y >= CanvasHeight) {
            overflowed = true;
            return;
        }

        uint8& pixel = pixels[static_cast<usize>(y) * CanvasWidth + static_cast<usize>(x)];
        pixel = math::Max(pixel, value);
        hasInk = true;
    }

    Array<uint8> pixels;
    bool overflowed = false;
    bool hasInk = false;
};

// 굽는 함수의 비트맵을 그대로 모은다.
class GlyphCollector final : public text::FontBakeSink {
public:
    struct Glyph {
        Glyph(const text::BakedGlyph& source, Allocator& allocator) noexcept
            : info(source), bitmap(allocator) {
        }

        text::BakedGlyph info;
        text::GlyphBitmap bitmap;
    };

    explicit GlyphCollector(Allocator& allocator) noexcept
        : glyphs(allocator), allocator_(allocator) {
    }

    Result<void> Begin(const text::FontBakeMetrics& value) noexcept override {
        metrics = value;
        return Result<void>::Success();
    }

    Result<void> Add(const text::BakedGlyph& glyph, text::GlyphBitmap& bitmap) noexcept override {
        auto added = glyphs.TryEmplaceBack(glyph, allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->bitmap = Move(bitmap);
        return Result<void>::Success();
    }

    const Glyph* Find(uint32 codePoint) const noexcept {
        for (const Glyph& glyph : glyphs) {
            if (glyph.info.codePoint == codePoint) {
                return &glyph;
            }
        }

        return nullptr;
    }

    text::FontBakeMetrics metrics;
    Array<Glyph> glyphs;

private:
    Allocator& allocator_;
};

} // namespace

TEST(PrebakedFontImporter_MakesAFontAndItsPages) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-import");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    REQUIRE(at.Import("/Game/Title", {"height=20", "kerning=1"}) == ErrorCode::None);
    CHECK(at.warnings.IsEmpty() && at.result.companions.IsEmpty());
    REQUIRE(at.result.outputs.Size() == 1);
    CHECK(at.result.outputs[0].key.View() == "Page0" &&
          at.result.outputs[0].path.View() == "/Game/Title_Page0");

    int32 width = 0;
    int32 height = 0;
    ContentHash hash{};
    CHECK(at.With<Texture2D>("/Game/Title_Page0", [&](const Texture2D& page,
                                                      Package& package) noexcept {
        width = static_cast<int32>(page.source.sizeX);
        height = static_cast<int32>(page.source.sizeY);
        auto pixels = package.BulkBytes(page.source.bulk);
        if (!pixels || pixels.Value().Size() != static_cast<usize>(width) * height * 4) {
            return false;
        }

        hash = ContentHasher::Hash(pixels.Value());
        return page.source.format == TextureSourceFormat::RGBA8 && page.source.numSlices == 1 &&
               page.source.numMips == 1 && page.source.numLayers == 1 &&
               page.mipGenSettings == TextureMipGenSettings::NoMipmaps && page.neverStream != 0 &&
               page.addressX == TextureAddress::Clamp && page.addressY == TextureAddress::Clamp;
    }));
    CHECK(at.IsPage("/Game/Title_Page0", TextureCompressionSettings::Default, true,
                    TextureGroup::UI));
    CHECK(at.With<Font>("/Game/Title", [&](const Font& font, Package&) noexcept {
        const PrebakedFontData& data = font.prebaked;
        return font.cacheType == FontCacheType::Prebaked && data.pages.Size() == 1 &&
               data.pageInfos.Size() == 1 && data.pageInfos[0].width == width &&
               data.pageInfos[0].height == height && data.pageInfos[0].sourceHash == hash &&
               data.distanceFieldRadius == 0.0f && data.emScale == 1024.0f / 20.0f &&
               data.ascent > 0.0f && data.descent > 0.0f && data.kerning == 1 &&
               data.codePointMap.Count() == data.characters.Size();
    }));
    CHECK(at.IsClean(at.service, "/Game/Title"));
    // 기본 구간이고, 없는 문자의 칸이 늘 있다.
    CHECK(at.Has("/Game/Title", 'A') && at.Has("/Game/Title", 0xFF) &&
          at.Has("/Game/Title", 0x7F) && !at.Has("/Game/Title", 0x100));
    CHECK(Matches(env, at.scene, at.service.Index()));
}

// 구운 Font를 FontCharacter의 규칙으로 그린 한 줄이 같은 글리프를 펜 자리에 그린 것과 같다.
TEST(PrebakedFontImporter_DrawsTheSameLine) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-draw");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    constexpr uint32 Line[] = {'A', 'g', ' ', 'j', 0xE9, 'A'};
    constexpr uint32 Sorted[] = {' ', 'A', 'g', 'j', 0xE9};
    constexpr int32 Start = 4;
    constexpr int32 Height = 24;
    GlyphCollector glyphs(env.allocator);
    text::FontBakeFailure bakeFailure;
    REQUIRE(text::BakeFontGlyphs(env.allocator, at.bytes.View(),
                                 {.pixelHeight = Height, .codePoints = Sorted}, glyphs,
                                 bakeFailure));
    const int32 baseline = static_cast<int32>(math::Round(glyphs.metrics.ascender));
    Canvas expected(env.allocator);
    float pen = static_cast<float>(Start);
    for (const uint32 codePoint : Line) {
        const GlyphCollector::Glyph* glyph = glyphs.Find(codePoint);
        REQUIRE(glyph != nullptr);
        const text::GlyphBitmap& bitmap = glyph->bitmap;
        for (int32 y = 0; y < bitmap.height; ++y) {
            for (int32 x = 0; x < bitmap.width; ++x) {
                expected.Put(static_cast<int32>(pen) + bitmap.bearingX + x,
                             baseline - bitmap.bearingY + y,
                             bitmap.pixels[static_cast<usize>(y * bitmap.width + x)]);
            }
        }

        pen += glyph->info.advance;
    }

    REQUIRE(expected.hasInk && !expected.overflowed);
    // 칸을 넓히거나 페이지를 나눠도 그린 결과는 같다.
    for (const StringView option :
         {StringView("pageWidth=256"), StringView("extendBox.left=3"),
          StringView("extendBox.top=2"), StringView("pageMaxHeight=40")}) {
        REQUIRE(at.Import("/Game/Line", {"height=24", option}) == ErrorCode::None);
        Array<Array<uint8>> pages(env.allocator);
        Array<int32> widths(env.allocator);
        for (const AssetImportOutput& output : at.result.outputs) {
            REQUIRE(at.With<Texture2D>(
                output.path.View(), [&](const Texture2D& page, Package& package) noexcept {
                    auto stored = package.BulkBytes(page.source.bulk);
                    Array<uint8> copy(env.allocator);
                    return stored && copy.TryAppend(stored.Value()) &&
                           widths.TryPushBack(static_cast<int32>(page.source.sizeX)) &&
                           pages.TryPushBack(Move(copy));
                }));
        }

        CHECK(option != "pageMaxHeight=40" || pages.Size() > 1);
        Canvas drawn(env.allocator);
        REQUIRE(at.With<Font>("/Game/Line", [&](const Font& font, Package&) noexcept {
            const PrebakedFontData& data = font.prebaked;
            float penX = static_cast<float>(Start);
            for (const uint32 codePoint : Line) {
                const uint16* found = data.codePointMap.Find(codePoint);
                if (found == nullptr) {
                    return false;
                }

                const FontCharacter& cell = data.characters[*found];
                const Array<uint8>& page = pages[cell.pageIndex];
                for (int32 y = 0; y < cell.sizeV; ++y) {
                    for (int32 x = 0; x < cell.sizeU; ++x) {
                        const usize pixel = static_cast<usize>(
                            (cell.startV + y) * widths[cell.pageIndex] + cell.startU + x);
                        drawn.Put(static_cast<int32>(penX) + cell.horizontalOffset + x,
                                  cell.verticalOffset + y, page[pixel * 4 + 3]);
                    }
                }

                penX += cell.advance + static_cast<float>(data.kerning);
            }

            return true;
        }));
        CHECK(!drawn.overflowed && SameBytes(drawn.pixels.View(), expected.pixels.View()));
        AssetDeleteResult deleted(env.allocator);
        for (const AssetImportOutput& output : at.result.outputs) {
            REQUIRE(at.service.Delete(at.scene.lock, output.path.View(), true, deleted));
        }

        REQUIRE(at.service.Delete(at.scene.lock, "/Game/Line", true, deleted));
    }
}

// 이름을 대고 고른 문자가 글꼴에 없을 때만 경고한다. 문자 파일도 이름을 댄 것이다.
TEST(PrebakedFontImporter_ReportsMissingCharacters) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-missing");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    REQUIRE(at.Import("/Game/Some", {"characters=A\uAC00\uAC01"}) == ErrorCode::None);
    CHECK(at.Warned(AssetDiagnosticCode::FontCharactersMissing, 2));
    CHECK(at.CharacterCount("/Game/Some") == 1 && at.Has("/Game/Some", 'A') &&
          at.IsClean(at.service, "/Game/Some"));

    // 파일의 줄바꿈은 글꼴에 없어도 잘못이 아니다.
    REQUIRE(at.PutText("Ui.txt", "\xEF\xBB\xBFOK\r\n\uAC00\r\n"));
    REQUIRE(at.Import("/Game/File", {"includeAsciiRange=false"}, {{"characters:ui", "Ui.txt"}}) ==
            ErrorCode::None);
    CHECK(at.Warned(AssetDiagnosticCode::FontCharactersMissing, 1));
    CHECK(at.Has("/Game/File", 'O') && at.Has("/Game/File", 'K') && !at.Has("/Game/File", 'A'));

    // 구간에는 빈 자리가 있는 것이 보통이다.
    REQUIRE(at.Import("/Game/Range", {"unicodeRanges[0]={}", "unicodeRanges[0].first=44032",
                                      "unicodeRanges[0].last=44035"}) == ErrorCode::None);
    CHECK(at.warnings.IsEmpty() && at.Has("/Game/Range", 'A'));

    // 하나도 없으면 만들 것이 없다.
    CHECK(
        at.Refuses(ErrorCode::NotFound, AssetDiagnosticCode::InvalidSource, {"characters=\uAC00"}));
}

// 거부는 아무 파일도 남기지 않는다.
TEST(PrebakedFontImporter_Refusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-refusals");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    constexpr AssetDiagnosticCode BadOption = AssetDiagnosticCode::InvalidImportOption;
    CHECK(at.Refuses(ErrorCode::InvalidArgument, BadOption, {"height=0"}));
    CHECK(at.Refuses(ErrorCode::InvalidArgument, BadOption, {"subFaceIndex=1"}));
    CHECK(at.Refuses(ErrorCode::InvalidArgument, BadOption, {"height=64", "pageWidth=16"}));
    CHECK(at.Refuses(
        ErrorCode::InvalidArgument, BadOption,
        {"unicodeRanges[0]={}", "unicodeRanges[0].first=66", "unicodeRanges[0].last=65"}));
    CHECK(at.Refuses(ErrorCode::Unsupported, BadOption, {"characterSet=Symbol"}));
    REQUIRE(at.PutText("Bad.txt", "A\xFF"));
    CHECK(at.Refuses(ErrorCode::CorruptData, AssetDiagnosticCode::InvalidSource, {},
                     {{"characters:bad", "Bad.txt"}}));

    // 비트맵만 있는 글꼴은 키우거나 기울일 수 없다.
    REQUIRE(at.Put(EmojiPath, "Emoji.ttf"));
    CHECK(at.Refuses(ErrorCode::Unsupported, BadOption,
                     {"height=200", "pageWidth=1024", "pageMaxHeight=1024"}));
    CHECK(at.Refuses(ErrorCode::Unsupported, BadOption, {"italic=true"}));

    REQUIRE(at.Put(WoffPath, "Bad.ttf"));
    CHECK(at.Refuses(ErrorCode::Unsupported, AssetDiagnosticCode::UnsupportedSourceFormat));
    REQUIRE(at.Put(OpenTypePath, "Bad.otf") && at.bytes.TryResize(at.bytes.Size() / 2) &&
            at.PutBytes("Bad.otf"));
    CHECK(at.Refuses(ErrorCode::CorruptData, AssetDiagnosticCode::InvalidSource));

    // Font의 이름은 되지만 `_Page0`을 붙인 페이지의 이름이 길이 상한을 넘는다.
    REQUIRE(at.Put(RobotoPath, "Title.ttf"));
    const usize packages = PackageFiles(at.scene);
    String path(env.allocator);
    REQUIRE(path.TryAppend("/Game/"));
    for (usize count = 0; count < MaxNameComponentBytes; ++count) {
        REQUIRE(path.TryAppend("n"));
    }

    REQUIRE(at.scene.layout.ParsePath(path.View()));
    CHECK(at.Import(path.View()) == ErrorCode::InvalidArgument &&
          at.failure.code == AssetDiagnosticCode::InvalidPath &&
          PackageFiles(at.scene) == packages);

    // 굽기 함수가 없으면 대신하는 것 없이 거부한다.
    at.importer.SetBaker(nullptr);
    CHECK(at.Refuses(ErrorCode::Unsupported, AssetDiagnosticCode::None));
}

TEST(PrebakedFontImporter_MapsBakeFailures) {
    using text::FontBakeProblem;
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-problems", &BakeSquares);
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    struct Row {
        FontBakeProblem problem;
        ErrorCode error;
        AssetDiagnosticCode code;
    };
    constexpr AssetDiagnosticCode BadOption = AssetDiagnosticCode::InvalidImportOption;
    constexpr AssetDiagnosticCode BadSource = AssetDiagnosticCode::InvalidSource;
    for (const Row& row : {
             Row{FontBakeProblem::UnreadableFont, ErrorCode::CorruptData, BadSource},
             Row{FontBakeProblem::UnreadableGlyph, ErrorCode::CorruptData, BadSource},
             Row{FontBakeProblem::NoUnicodeCharacterMap, ErrorCode::Unsupported, BadSource},
             Row{FontBakeProblem::NoSymbolCharacterMap, ErrorCode::Unsupported, BadOption},
             Row{FontBakeProblem::SubFaceOutOfRange, ErrorCode::InvalidArgument, BadOption},
             Row{FontBakeProblem::NeedsOutlines, ErrorCode::Unsupported, BadOption},
             Row{FontBakeProblem::StrikesTooSmall, ErrorCode::Unsupported, BadOption},
             Row{FontBakeProblem::GlyphTooLarge, ErrorCode::CapacityExceeded, BadOption},
             Row{FontBakeProblem::None, ErrorCode::OutOfMemory, AssetDiagnosticCode::None},
         }) {
        fakeBake = FakeBake{.error = row.error, .problem = row.problem};
        CHECK(at.Refuses(row.error, row.code));
    }

    fakeBake = FakeBake{};
}

// 번호가 uint16이므로 U+007F의 칸을 넣어 65,536개까지다.
TEST(PrebakedFontImporter_CharacterLimit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-limit", &BakeSquares);
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    fakeBake = FakeBake{.blank = true};
    REQUIRE(at.Import("/Game/Most", {"includeAsciiRange=false", "unicodeRanges[0]={}",
                                     "unicodeRanges[0].first=65536",
                                     "unicodeRanges[0].last=131070"}) == ErrorCode::None);
    CHECK(at.CharacterCount("/Game/Most") == 65535 && at.Has("/Game/Most", 131070));
    CHECK(at.Refuses(ErrorCode::CapacityExceeded, AssetDiagnosticCode::InvalidImportOption,
                     {"includeAsciiRange=false", "unicodeRanges[0]={}",
                      "unicodeRanges[0].first=65536", "unicodeRanges[0].last=131071"}));
    fakeBake = FakeBake{};
}

// 재임포트는 구운 데이터와 화소의 형식만 바꾼다. 사용자가 고친 설정은 그대로다.
TEST(PrebakedFontImporter_ReimportKeepsUserSettings) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-reimport");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    REQUIRE(at.Import("/Game/Title", {"height=20", "characters=ABC"}) == ErrorCode::None);
    const AssetId font = at.result.id;
    REQUIRE(at.result.outputs.Size() == 1);
    const AssetId page = at.result.outputs[0].id;
    Assignments world(env.allocator);
    world.Add("lodGroup=World");
    REQUIRE(at.service.Set(at.scene.lock, "/Game/Title_Page0", world.list.View(), false,
                           at.diagnostics));
    // Set이 연 에셋을 닫는다. 열린 에셋의 재임포트는 Busy다.
    REQUIRE(at.service.Packages().CloseOpened({}));

    const auto isFont = [&](bool distanceField) noexcept {
        return at.With<Font>("/Game/Title", [&](const Font& value, Package&) noexcept {
            return value.cacheType == FontCacheType::Prebaked &&
                   (value.prebaked.distanceFieldRadius > 0.0f) == distanceField &&
                   value.prebaked.emScale == 1024.0f / 20.0f;
        });
    };
    REQUIRE(at.Reimport("/Game/Title", {"distanceFieldAlpha=true"}) == ErrorCode::None);
    CHECK(at.warnings.IsEmpty() && at.result.id == font && at.result.outputs.Size() == 1 &&
          at.result.outputs[0].id == page);
    CHECK(isFont(true) && at.CharacterCount("/Game/Title") == 3);
    CHECK(at.IsPage("/Game/Title_Page0", TextureCompressionSettings::DistanceFieldFont, false,
                    TextureGroup::World));

    // 거리장을 끄면 화소의 형식도 돌아온다.
    REQUIRE(at.Reimport("/Game/Title", {"distanceFieldAlpha=false"}) == ErrorCode::None);
    CHECK(isFont(false) && at.CharacterCount("/Game/Title") == 3);
    CHECK(at.IsPage("/Game/Title_Page0", TextureCompressionSettings::Default, true,
                    TextureGroup::World));
    CHECK(Matches(env, at.scene, at.service.Index()));
}

// 종류를 On Demand로 되돌린 글꼴은 굽지 않는다. 다시 Prebaked로 바꾸면 앞의 페이지를 쓴다.
TEST(PrebakedFontImporter_RejectsOnDemandFonts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-on-demand");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    REQUIRE(at.Import("/Game/Title", {"height=20", "characters=ABC"}) == ErrorCode::None);
    REQUIRE(at.result.outputs.Size() == 1);
    const AssetId page = at.result.outputs[0].id;
    const auto setType = [&](const char* assignment) noexcept {
        Assignments type(env.allocator);
        type.Add(assignment);
        return at.service.Set(at.scene.lock, "/Game/Title", type.list.View(), false,
                              at.diagnostics) &&
               at.service.Packages().CloseOpened({});
    };
    REQUIRE(setType("cacheType=OnDemand"));
    const Array<uint8> font = at.File("Content/Title.rasset");
    const Array<uint8> pixels = at.File("Content/Title_Page0.rasset");
    CHECK(at.Reimport("/Game/Title", {"height=30"}) == ErrorCode::Unsupported &&
          at.failure.code == AssetDiagnosticCode::FontNotPrebaked);
    CHECK(SameBytes(at.scene.files.Bytes("Content/Title.rasset"), font.View()) &&
          SameBytes(at.scene.files.Bytes("Content/Title_Page0.rasset"), pixels.View()));

    REQUIRE(setType("cacheType=Prebaked"));
    REQUIRE(at.Reimport("/Game/Title", {"height=30"}) == ErrorCode::None);
    CHECK(at.result.outputs.Size() == 1 && at.result.outputs[0].id == page);
}

TEST(PrebakedFontImporter_ReimportsCharacterFiles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-files");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    REQUIRE(at.PutText("One.txt", "AB") && at.PutText("Two.txt", "CD"));
    REQUIRE(at.Import("/Game/Title", {"includeAsciiRange=false"},
                      {{"characters:one", "One.txt"}}) == ErrorCode::None);
    CHECK(at.CharacterCount("/Game/Title") == 2 && at.Has("/Game/Title", 'B'));

    // 파일의 내용을 고친 뒤 그대로 다시 한다.
    REQUIRE(at.PutText("One.txt", "ABE") && at.Reimport("/Game/Title") == ErrorCode::None);
    CHECK(at.CharacterCount("/Game/Title") == 3 && at.Has("/Game/Title", 'E'));

    // 같은 역할의 파일을 바꾼다.
    REQUIRE(at.Reimport("/Game/Title", {}, {{"characters:one", "Two.txt"}}) == ErrorCode::None);
    CHECK(at.CharacterCount("/Game/Title") == 2 && at.Has("/Game/Title", 'D') &&
          !at.Has("/Game/Title", 'A'));

    // 원본 전체를 새로 주어 파일을 더하고 뺀다.
    REQUIRE(at.Reimport("/Game/Title", {},
                        {{"characters:one", "One.txt"}, {"characters:two", "Two.txt"}},
                        true) == ErrorCode::None);
    CHECK(at.CharacterCount("/Game/Title") == 5);
    REQUIRE(at.Reimport("/Game/Title", {}, {{"characters:two", "Two.txt"}}, true) ==
            ErrorCode::None);
    CHECK(at.CharacterCount("/Game/Title") == 2 && at.Has("/Game/Title", 'C'));

    // 사라지거나 손상된 파일은 에셋을 바꾸지 않는다.
    const Array<uint8> font = at.File("Content/Title.rasset");
    const Array<uint8> page = at.File("Content/Title_Page0.rasset");
    REQUIRE(at.PutText("Two.txt", "\xC3("));
    CHECK(at.Reimport("/Game/Title") == ErrorCode::CorruptData &&
          at.failure.code == AssetDiagnosticCode::InvalidSource);
    at.scene.files.Remove("SourceArt/Two.txt");
    CHECK(at.Reimport("/Game/Title") == ErrorCode::NotFound &&
          at.failure.code == AssetDiagnosticCode::MissingSource);
    CHECK(SameBytes(at.scene.files.Bytes("Content/Title.rasset"), font.View()) &&
          SameBytes(at.scene.files.Bytes("Content/Title_Page0.rasset"), page.View()));
}

// 줄어든 페이지는 고아로 남고, 다시 늘면 같은 에셋을 쓴다.
TEST(PrebakedFontImporter_PagesShrinkAndGrow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-pages");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    REQUIRE(at.Import("/Game/Title", {"height=24", "pageMaxHeight=64"}) == ErrorCode::None);
    const usize pageCount = at.result.outputs.Size();
    REQUIRE(pageCount > 2);
    Array<AssetId> pages(env.allocator);
    for (const AssetImportOutput& output : at.result.outputs) {
        REQUIRE(pages.TryPushBack(output.id));
    }

    CHECK(at.IsClean(at.service, "/Game/Title"));
    REQUIRE(at.Reimport("/Game/Title", {"characters=A"}) == ErrorCode::None);
    REQUIRE(at.result.outputs.Size() == 1 && at.warnings.Size() == pageCount - 1);
    CHECK(at.result.outputs[0].id == pages[0]);
    for (const EditorWarning& warning : at.warnings) {
        CHECK(warning.kind == EditorWarningKind::OrphanedOutput);
    }

    CHECK(at.scene.files.Has("Content/Title_Page1.rasset") &&
          at.IsClean(at.service, "/Game/Title"));

    REQUIRE(at.Reimport("/Game/Title", {"characters="}) == ErrorCode::None);
    CHECK(at.warnings.IsEmpty());
    REQUIRE(at.result.outputs.Size() == pageCount);
    for (usize index = 0; index < pageCount; ++index) {
        CHECK(at.result.outputs[index].id == pages[index]);
    }

    CHECK(at.IsClean(at.service, "/Game/Title") && Matches(env, at.scene, at.service.Index()));
}

// 페이지 파일을 잃은 Font는 재임포트로 되살린다.
TEST(PrebakedFontImporter_RestoresLostPages) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-lost");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    REQUIRE(at.Import("/Game/Title", {"characters=ABC"}) == ErrorCode::None);
    REQUIRE(at.result.outputs.Size() == 1);
    const AssetId font = at.result.id;
    const AssetId page = at.result.outputs[0].id;
    REQUIRE(at.service.FlushCache(at.scene.lock));
    at.scene.files.Remove("Content/Title_Page0.rasset");

    AssetService again(env.allocator, at.scene.layout, at.scene.Config(env));
    REQUIRE(again.Initialize());
    REQUIRE(again.Reimport(at.scene.lock, "/Game/Title", {}, {}, at.diagnostics, at.result,
                           &at.warnings, &at.failure));
    REQUIRE(at.result.outputs.Size() == 1);
    CHECK(at.result.id == font && !(at.result.outputs[0].id == page) &&
          at.scene.files.Has("Content/Title_Page0.rasset"));
    CHECK(at.IsClean(again, "/Game/Title") && Matches(env, at.scene, again.Index()));
}

// 글자를 굽는 동안에도, 다 구운 뒤 페이지를 만들 때도 취소할 수 있다. 어느 쪽이든 에셋은
// 그대로다.
TEST(PrebakedFontImporter_CancelChangesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-cancel", &BakeSquares);
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    fakeBake = FakeBake{};
    REQUIRE(at.Import("/Game/Title", {"characters=ABC"}) == ErrorCode::None);
    const AssetId id = at.result.id;
    const Array<uint8> font = at.File("Content/Title.rasset");
    const Array<uint8> page = at.File("Content/Title_Page0.rasset");
    for (const usize cancelAt : {usize{1}, usize{100000}}) {
        // 취소한 작업은 되돌릴 수 없으므로 부를 때마다 새 작업을 만든다. 하나를 나눠 쓰면
        // 둘째부터는 정한 자리에 이르기 전에 취소된다.
        const auto cancelled = [&](auto&& run) noexcept {
            BoundTask bound(env.allocator);
            auto binding = ProgressBinding::Bind(bound.task.Id(), ProgressBindingRole::Primary);
            fakeBake =
                FakeBake{.cancelTask = bound.task.Id(), .cancelAt = cancelAt, .cancels = true};
            const bool stopped = run();
            return binding && stopped && fakeBake.deliveredAll == (cancelAt != 1);
        };
        CHECK(cancelled([&]() noexcept {
            return at.Refuses(ErrorCode::Cancelled, AssetDiagnosticCode::None);
        }));
        CHECK(cancelled([&]() noexcept {
            return at.Reimport("/Game/Title", {"height=32", "characters=ABCDE"}) ==
                   ErrorCode::Cancelled;
        }));
        CHECK(SameBytes(at.scene.files.Bytes("Content/Title.rasset"), font.View()) &&
              SameBytes(at.scene.files.Bytes("Content/Title_Page0.rasset"), page.View()));

        // 열린 채 해도 같다.
        EditorPackageSet& packages = at.service.Packages();
        REQUIRE(packages.Open(id));
        Array<AssetId> before(env.allocator);
        REQUIRE(packages.CollectOpen(before));
        Assignments options(env.allocator);
        options.Add("height=32").Add("characters=ABCDE");
        AcceptingObserver observer;
        AssetReimportOpenResult opened(env.allocator);
        CHECK(cancelled([&]() noexcept {
            auto done = at.service.ReimportOpen(at.scene.lock, "/Game/Title", {},
                                                options.list.View(), observer, at.diagnostics,
                                                opened, &at.warnings, &at.failure);
            return !done && done.Error() == ErrorCode::Cancelled;
        }));
        CHECK(!packages.Find(id)->dirty);
        REQUIRE(packages.CloseTemporary(before.View()));
        CHECK(at.CharacterCount("/Game/Title") == 3);
        REQUIRE(packages.CloseOpened({}));
    }

    fakeBake = FakeBake{};
    REQUIRE(at.Reimport("/Game/Title", {"characters=ABCDE"}) == ErrorCode::None);
    CHECK(at.CharacterCount("/Game/Title") == 5);
}

// 임포트한 그대로 쿠킹 검사를 통과하고, 쿠킹한 글꼴은 페이지를 함께 로드할 의존으로 남긴다.
TEST(PrebakedFontImporter_ImportedFontsCook) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-cook");
    REQUIRE(at.ready && at.Put(RobotoPath, "Title.ttf"));
    for (const bool distanceField : {false, true}) {
        const StringView path = distanceField ? "/Game/Field" : "/Game/Mask";
        REQUIRE((distanceField ? at.Import(path, {"characters=ABC", "distanceFieldAlpha=true"})
                               : at.Import(path, {"characters=ABC"})) == ErrorCode::None);
        REQUIRE(at.result.outputs.Size() == 1);
        const AssetId page = at.result.outputs[0].id;
        const Array<uint8> cooked = at.Cook(path);
        PackageReadOptions options;
        options.expectedKind = PackageKind::Cooked;
        auto contents = ReadPackage(env.allocator, cooked.View(), options, nullptr);
        REQUIRE(contents && contents.Value().dependencies.Size() == 1);
        CHECK(contents.Value().dependencies[0].asset == page &&
              contents.Value().dependencies[0].kind == PackageDependencyKind::Hard);
    }
}

TEST(PrebakedFontImporter_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    PrebakedScene at(env, sources, "prebaked-oom", &BakeSquares);
    REQUIRE(at.ready && at.Put(OpenTypePath, "Title.otf"));
    fakeBake = FakeBake{};
    const String file = at.scene.Absolute(env.allocator, at.source.View());
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
    Assignments options(env.allocator);
    options.Add("characters=A\uAC00").Add("distanceFieldAlpha=true").Add("distanceFieldScale=2");
    TaggedFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        AssetService service(failing, at.scene.layout, at.scene.Config(env));
        REQUIRE(service.Initialize());
        const usize packages = PackageFiles(at.scene);
        AssetImportResult result(failing);
        Array<EditorWarning> warnings(failing);
        failing.FailOnAttempt(attempt);
        auto imported =
            service.Import(at.scene.lock, "/Game/Title", inputs, PrebakedFontImporterName,
                           options.list.View(), at.diagnostics, result, &warnings);
        const bool failed = failing.Failed();
        failing.DisableFailure();
        if (imported) {
            CHECK(PackageFiles(at.scene) == packages + 2);
            if (!failed) {
                break;
            }

            // 삼킨 실패다(GC 표, 성공 뒤 닫기).
            at.scene.files.Remove("Content/Title.rasset");
            at.scene.files.Remove("Content/Title_Page0.rasset");
            continue;
        }

        CHECK(imported.Error() == ErrorCode::OutOfMemory && PackageFiles(at.scene) == packages);
        ++failures;
    }

    CHECK(failures > 0);
}

TEST(PrebakedFontImporter_Registration) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterTable table(env.allocator, env.types);
    Array<AssetImporterRegistration> tokens(env.allocator);
    CHECK(RegisterPrebakedFontImporter(nullptr, table, tokens).Error() ==
          ErrorCode::InvalidArgument);
    // Font 모듈의 타입이 먼저다.
    PrebakedFontImporter importer;
    CHECK(RegisterPrebakedFontImporter(&importer, table, tokens).Error() == ErrorCode::NotFound &&
          tokens.IsEmpty());
    REQUIRE(RegisterFontTypes(env.modules));
    REQUIRE(RegisterPrebakedFontImporter(&importer, table, tokens));
    CHECK(tokens.Size() == 1 && table.FindByName(PrebakedFontImporterName) == &importer);
    // 확장자의 기본 임포터가 아니다.
    CHECK(table.FindByExtension("ttf") == nullptr);
}

} // namespace prebaked_font_importer_tests_file
