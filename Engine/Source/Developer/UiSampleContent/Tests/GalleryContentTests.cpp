#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/AssetTypeSession.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ImportRecord.h>
#include <Core/Memory/SystemAllocator.h>
#include <Font/Font.generated.h>
#include <Font/FontFace.generated.h>
#include <Font/FontSubTypeface.generated.h>
#include <FontTools/FontFaceImporter.h>
#include <TestSupport/Test.h>
#include <TextLayoutBackend/InspectFontFile.h>
#include <UiSampleContent/GalleryContentCommandlet.h>
#include <UiSampleContent/GalleryFontSample.h>

// ui-gallery-content 명령 시험이다(Docs/Design/Font 14.7절): 글꼴 셋을 엔진 원본에서 임포트하고
// 조합 글꼴을 고정 id로 쓴다. 같은 경로에 다시 부르면 거부하고, --replace는 같은 id로 다시 쓴다.
// 원본이 없으면 쓴 것을 지우고 옮겨 둔 것을 되살린다.
using namespace rocks;
namespace gallery_content_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

namespace {

constexpr usize FaceCount = static_cast<usize>(ui::GalleryFontScript::Count);
constexpr FontLoadingPolicy ExpectedPolicies[FaceCount] = {
    FontLoadingPolicy::LazyLoad, FontLoadingPolicy::Stream, FontLoadingPolicy::Inline};

struct GalleryRun {
    explicit GalleryRun(Allocator& allocator) noexcept : captured(allocator) {
        importer.SetInspector(&text::InspectFontFile);
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        // UiWorld의 의존 폐포가 글꼴 타입을 든다.
        context.typeModule = "UiWorld";
        context.importers = {&RegisterFontFaceImporter, &importer};
    }

    int32 Call(Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = RunUiGalleryContentCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    FontFaceImporter importer;
    AssetCommandContext context;
    Captured captured;
};

// 성공 출력이다(쓰는 순서 — face 셋, 조합 글꼴).
bool ExpectedLines(FixedStringBuilder& out) noexcept {
    for (const ui::GalleryFontFace& face : ui::GalleryFontFaces()) {
        if (!out.TryAppendFormat("{} {}\n", face.path, face.id)) {
            return false;
        }
    }

    return out.TryAppendFormat("{} {}\n", ui::GalleryFontPath, ui::GalleryFontAssetId).IsOk();
}

// typeface의 하나뿐인 entry가 face의 subFace를 가리키는지다.
bool HasOneEntry(const TypefaceDesc& typeface, ObjectHandle face, int32 subFace) noexcept {
    return typeface.entries.Size() == 1 && typeface.entries[0].face.Handle() == face &&
           typeface.entries[0].subFaceIndex == subFace;
}

bool Covers(const FontSubTypeface& sub, uint32 codePoint) noexcept {
    for (const FontCodePointRange& range : sub.characterRanges) {
        if (codePoint >= range.first && codePoint <= range.last) {
            return true;
        }
    }

    return false;
}

// 저장한 에셋 넷을 다시 열어 본다: face의 원본 기록과 로딩 방식, 조합 글꼴의 구간과 하위 face
// 번호.
void CheckSavedFonts(Allocator& allocator, GalleryRun& run, StringView project) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "ui-gallery-content-test", project, {}, {}, false,
                        session, failure));
    EditorPackageSet& set = session.service->Packages();
    ObjectRegistry& objects = set.Registry();
    // 못 열면 빈 handle이다(뒤의 Resolve가 실패해 잡힌다).
    const auto open = [&](AssetId id) noexcept {
        auto package = set.Open(id);
        auto asset = package ? objects.FindChild(set.Access(), package.Value(), StringView())
                             : Result<ObjectHandle>::Failure(package.Error());
        CHECK(asset);
        return asset ? asset.Value() : ObjectHandle{};
    };
    ObjectHandle faces[FaceCount] = {};
    for (usize index = 0; index < FaceCount; ++index) {
        const ui::GalleryFontFace& expected = ui::GalleryFontFaces()[index];
        faces[index] = open(expected.id);
        const EditorPackageInfo* info = set.Find(expected.id);
        REQUIRE(info != nullptr);
        auto record = ReadImportRecord(allocator, expected.id, info->importRecord.View());
        REQUIRE(record && record.Value().sources.Size() == 1);
        // 글꼴을 복사하지 않고 엔진의 원본을 가리킨다. Font를 함께 만들지 않았다.
        const ImportSource& source = record.Value().sources[0];
        CHECK(source.root.View() == EngineSourceRootName &&
              source.relativePath.View() == expected.sourceFile &&
              record.Value().outputs.Size() == 1);
    }

    const ObjectHandle font = open(ui::GalleryFontAssetId);
    CHECK(set.Find(ui::GalleryFontAssetId)->importRecord.IsEmpty());
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    for (usize index = 0; index < FaceCount; ++index) {
        auto face = objects.Resolve<FontFace>(access, faces[index]);
        REQUIRE(face);
        CHECK(face.Value().Get().Value()->loadingPolicy == ExpectedPolicies[index]);
    }

    auto borrow = objects.Resolve<Font>(access, font);
    REQUIRE(borrow);
    const Font& value = *borrow.Value().Get().Value();
    CHECK(value.cacheType == FontCacheType::OnDemand &&
          HasOneEntry(value.compositeFont.defaultTypeface, faces[0], 0));
    REQUIRE(value.compositeFont.subTypefaces.Size() == 2);
    auto hangul = objects.Resolve<FontSubTypeface>(access, value.compositeFont.subTypefaces[0]);
    auto arabic = objects.Resolve<FontSubTypeface>(access, value.compositeFont.subTypefaces[1]);
    REQUIRE(hangul && arabic);
    const FontSubTypeface& hangulSub = *hangul.Value().Get().Value();
    const FontSubTypeface& arabicSub = *arabic.Value().Get().Value();
    CHECK(HasOneEntry(hangulSub.typeface, faces[1], 0) &&
          HasOneEntry(arabicSub.typeface, faces[2], ui::GalleryArabicSubFace));
    CHECK(Covers(hangulSub, 0xAC00) && Covers(hangulSub, 0xD7A3) && !Covers(hangulSub, 'A') &&
          !Covers(hangulSub, 0x0627));
    CHECK(Covers(arabicSub, 0x0627) && Covers(arabicSub, 0xFEFB) && !Covers(arabicSub, 'A') &&
          !Covers(arabicSub, 0xAC00));
}

// 패키지 파일이 하나도 없는지다.
bool HasNoPackages(CommandScene& scene) noexcept {
    return !scene.Exists("Content/Fonts/RobotoCondensed_BoldItalic.rasset") &&
           !scene.Exists("Content/Fonts/NanumGothic_ExtraBold.rasset") &&
           !scene.Exists("Content/Fonts/RobotoArabic.rasset") &&
           !scene.Exists("Content/Fonts/GalleryFont.rasset");
}

} // namespace

// 새 프로젝트에 쓰고 `<경로> <AssetId>` 줄을 낸다. 다시 부르면 DuplicatePath이고, --replace는 같은
// id로 다시 쓰고 휴지통을 비운다.
TEST(UiGalleryContent_WritesTheFonts) {
    SystemAllocator allocator;
    GalleryRun run(allocator);
    CommandScene scene("ui-gallery-content");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char expected[1024] = {};
    FixedStringBuilder lines{Span<char>(expected)};
    REQUIRE(ExpectedLines(lines));

    const StringView write[] = {projectOption.View()};
    CHECK(run.Call(write) == 0);
    CHECK(StringView(run.captured.out.View()) == lines.View() && run.captured.error.IsEmpty());
    CheckSavedFonts(allocator, run, scene.root.Root());

    CHECK(run.Call(write) == 1);
    CHECK(run.captured.out.IsEmpty() &&
          StringView(run.captured.error.View())
              .StartsWith("ui-gallery-content: DuplicatePath: "
                          "/Game/Fonts/RobotoCondensed_BoldItalic: "));

    const StringView replace[] = {"--replace", projectOption.View()};
    CHECK(run.Call(replace) == 0);
    CHECK(StringView(run.captured.out.View()) == lines.View() && run.captured.error.IsEmpty());
    CheckSavedFonts(allocator, run, scene.root.Root());
    char trash[256] = {};
    FixedStringBuilder trashFile{Span<char>(trash)};
    REQUIRE(trashFile.TryAppendFormat("Saved/UiGalleryContent/Trash/{}.rasset",
                                      ui::GalleryFontAssetId));
    CHECK(!scene.Exists(trashFile.View()));
}

// 원본이 없는 엔진 폴더면 실패하고 아무것도 남기지 않는다. --replace였으면 있던 넷을 되살린다.
TEST(UiGalleryContent_MissingSourceRestoresTheOriginals) {
    SystemAllocator allocator;
    GalleryRun run(allocator);
    CommandScene engine("ui-gallery-content-engine");
    CommandScene scene("ui-gallery-content-missing");
    REQUIRE(engine.ready && scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));

    run.context.engineDirectory = engine.root.Root();
    const StringView write[] = {projectOption.View()};
    CHECK(run.Call(write) == 1);
    CHECK(run.captured.out.IsEmpty() &&
          StringView(run.captured.error.View()).Contains("/Game/Fonts/RobotoCondensed_BoldItalic"));
    CHECK(HasNoPackages(scene));

    run.context.engineDirectory = {};
    REQUIRE(run.Call(write) == 0);
    run.context.engineDirectory = engine.root.Root();
    const StringView replace[] = {"--replace", projectOption.View()};
    CHECK(run.Call(replace) == 1);
    const StringView error(run.captured.error.View());
    CHECK(
        run.captured.out.IsEmpty() &&
        error.Contains("/Game/Fonts/RobotoCondensed_BoldItalic: restored the original package\n") &&
        error.Contains("/Game/Fonts/GalleryFont: restored the original package\n"));
    run.context.engineDirectory = {};
    CheckSavedFonts(allocator, run, scene.root.Root());
}

TEST(UiGalleryContent_RejectsBadUsage) {
    SystemAllocator allocator;
    GalleryRun run(allocator);
    const StringView unknown[] = {"--font=Other"};
    CHECK(run.Call(unknown) == 2);
    CHECK(StringView(run.captured.error.View()).Contains("usage: ui-gallery-content"));
    const StringView help[] = {"--help"};
    CHECK(run.Call(help) == 0);
    CHECK(StringView(run.captured.out.View()).StartsWith("usage: ui-gallery-content"));
}

} // namespace gallery_content_tests_file
