#include "../../../Runtime/TextLayoutBackend/Tests/TextLibrariesTestSupport.h"
#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/AssetTypeSession.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <Font/EngineFontAssets.h>
#include <Font/Font.generated.h>
#include <Font/FontConversions.h>
#include <Font/FontFace.generated.h>
#include <Font/FontSubTypeface.generated.h>
#include <Font/TextLibraryData.generated.h>
#include <FontTools/FontFaceImporter.h>
#include <TestSupport/Test.h>
#include <TextLayoutBackend/InspectFontFile.h>
#include <ToolFontSet/ToolFontSet.h>
#include <UiSampleContent/EngineFontContent.h>
#include <UiSampleContent/EngineFontContentCommandlet.h>

// engine-font-content 명령 시험이다(Docs/Design/Font 15.9절): 임시 엔진 폴더에 글꼴 원본을 두고
// 에셋을 써서, 조합이 한글과 이모지를 뺀 도구 글꼴과 같고 byte가 원본과 같은지 본다.
using namespace rocks;
namespace engine_font_content_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

namespace {

struct EngineFontRun {
    explicit EngineFontRun(Allocator& allocator) noexcept : captured(allocator) {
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
        auto ran = RunEngineFontContentCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    FontFaceImporter importer;
    AssetCommandContext context;
    Captured captured;
};

// 저장소의 엔진 파일 relative를 읽는다.
bool ReadRepositoryFile(StringView relative, Array<uint8>& out) noexcept {
    char path[512] = {};
    FixedStringBuilder builder{Span<char>(path)};
    return builder.TryAppendFormat("Engine/{}", relative) &&
           textlayouttest::ReadTestFile(path, out);
}

// 저장소의 엔진 파일 relative를 engine의 같은 자리에 복사한다.
bool CopyEngineFile(Allocator& allocator, CommandScene& engine, StringView relative) noexcept {
    Array<uint8> bytes(allocator);
    char folder[1024] = {};
    FixedStringBuilder builder{Span<char>(folder)};
    usize slash = relative.ByteCount();
    while (slash > 0 && relative.Data()[slash - 1] != '/') {
        --slash;
    }

    return ReadRepositoryFile(relative, bytes) && slash > 0 &&
           builder.TryAppendFormat("{}/{}", engine.root.Root(),
                                   StringView(relative.Data(), slash - 1)) &&
           static_cast<bool>(platform::MakeDirectoryTree(platform::PhysicalFileSystem(),
                                                         builder.View().Data(),
                                                         builder.View().ByteCount())) &&
           engine.WriteFile(relative,
                            StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
}

// 명령이 읽는 원본을 모두 복사한다.
bool CopySources(Allocator& allocator, CommandScene& engine) noexcept {
    for (const ui::EngineFontFace& face : ui::EngineFontFaces()) {
        if (!CopyEngineFile(allocator, engine, ui::EngineFontSourceFile(face))) {
            return false;
        }
    }

    return CopyEngineFile(allocator, engine, ui::EngineTextLibraryDataFile());
}

// 엔진 콘텐츠의 에셋 path("/Engine/…")를 engine의 같은 자리에 복사한다.
bool CopyEngineAsset(Allocator& allocator, CommandScene& engine, StringView path) noexcept {
    constexpr StringView Prefix = "/Engine/";
    char file[256] = {};
    FixedStringBuilder builder{Span<char>(file)};
    return path.StartsWith(Prefix) &&
           builder.TryAppendFormat("Content/{}.rasset",
                                   StringView(path.Data() + Prefix.ByteCount(),
                                              path.ByteCount() - Prefix.ByteCount())) &&
           CopyEngineFile(allocator, engine, builder.View());
}

bool ExpectedLines(StringBuilder<2048>& out) noexcept {
    for (const ui::EngineFontFace& face : ui::EngineFontFaces()) {
        if (!out.TryAppendFormat("{} {}\n", face.path, face.id)) {
            return false;
        }
    }

    return out
        .TryAppendFormat("{} {}\n{} {}\n", EngineFontPath, EngineFontId, TextLibraryDataPath,
                         TextLibraryDataId)
        .IsOk();
}

// ref가 저장소의 엔진 파일 relative와 같은 byte인지다.
bool IsFile(Allocator& allocator, const BulkDataRef& ref, StringView relative) noexcept {
    Array<uint8> bytes(allocator);
    MemoryBulkSource source(allocator);
    if (!ReadRepositoryFile(relative, bytes)) {
        return false;
    }

    auto expected = source.AddCopy(bytes.View());
    return expected && ref.hash == expected.Value().hash &&
           ref.rawBytes == expected.Value().rawBytes;
}

// 다시 연 엔진 콘텐츠다.
struct SavedFonts {
    SavedFonts(EditSession& opened, Allocator& work) noexcept
        : session(opened), allocator(work), set(opened.service->Packages()),
          objects(set.Registry()) {
    }

    ObjectHandle Open(AssetId id) noexcept {
        auto package = set.Open(id);
        auto asset = package ? objects.FindChild(set.Access(), package.Value(), StringView())
                             : Result<ObjectHandle>::Failure(package.Error());
        CHECK(asset);
        return asset ? asset.Value() : ObjectHandle{};
    }

    // 저장한 typeface가 도구 글꼴의 것과 이름, 순서, 원본 byte, hinting까지 같은지다.
    bool IsTypeface(const TypefaceDesc& typeface, Span<const ui::ToolFontFace> expected) noexcept {
        if (typeface.entries.Size() != expected.Size()) {
            return false;
        }

        const ObjectAccessContext access = objects.OwnerAccess();
        for (usize index = 0; index < expected.Size(); ++index) {
            const TypefaceEntryDesc& entry = typeface.entries[index];
            auto face = objects.Resolve<FontFace>(access, entry.face.Handle());
            if (!face) {
                return false;
            }

            const FontFace& value = *face.Value().Get().Value();
            auto name = objects.Names()->TryFind(expected[index].typeface);
            if (!name || entry.name != name.Value() || entry.subFaceIndex != 0 ||
                ToTextFont(value.hinting) != expected[index].hinting ||
                value.loadingPolicy != FontLoadingPolicy::LazyLoad ||
                !IsFile(allocator, value.sourceData, expected[index].path)) {
                return false;
            }
        }

        return true;
    }

    EditSession& session;
    Allocator& allocator;
    EditorPackageSet& set;
    ObjectRegistry& objects;
};

// face마다 원본을 복사하지 않고 엔진의 파일로 기록했는지, 조합이 도구 글꼴에서 한글을 뺀 것과
// 같은지, ICU 자료가 원본과 같은지 본다.
void CheckSavedEngineFont(Allocator& allocator, EngineFontRun& run) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    REQUIRE(OpenSession(output, allocator, "engine-font-content-test", {},
                        run.context.engineDirectory, {}, false, session, failure,
                        AssetSessionScope::EngineOnly));
    SavedFonts saved(session, allocator);
    for (const ui::EngineFontFace& face : ui::EngineFontFaces()) {
        CHECK(!saved.Open(face.id).IsNull());
        const EditorPackageInfo* info = saved.set.Find(face.id);
        REQUIRE(info != nullptr);
        auto record = ReadImportRecord(allocator, face.id, info->importRecord.View());
        REQUIRE(record && record.Value().sources.Size() == 1);
        const ImportSource& source = record.Value().sources[0];
        CHECK(source.root.View() == EngineSourceRootName &&
              source.relativePath.View() == ui::EngineFontSourceFile(face) &&
              record.Value().outputs.Size() == 1);
    }

    const ObjectHandle font = saved.Open(EngineFontId);
    const ObjectHandle data = saved.Open(TextLibraryDataId);
    const ObjectAccessContext access = saved.objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = saved.objects.Resolve<Font>(access, font);
    REQUIRE(borrow);
    const Font& value = *borrow.Value().Get().Value();
    const ui::ToolFontLayout& layout = ui::ToolFontSet::Layout();
    CHECK(value.cacheType == FontCacheType::OnDemand);
    CHECK(saved.IsTypeface(value.compositeFont.defaultTypeface, layout.defaultTypeface));
    CHECK(saved.IsTypeface(value.compositeFont.fallbackTypeface.typeface, layout.fallbackTypeface));

    // 도구 글꼴의 보조는 명시 대체, 아랍 문자, 한글 순이다. 한글만 없다.
    REQUIRE(layout.subTypefaces.Size() == 3 && value.compositeFont.subTypefaces.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        auto resolved =
            saved.objects.Resolve<FontSubTypeface>(access, value.compositeFont.subTypefaces[index]);
        REQUIRE(resolved);
        const FontSubTypeface& sub = *resolved.Value().Get().Value();
        const ui::ToolFontSubTypeface& expected = layout.subTypefaces[index];
        CHECK(saved.IsTypeface(sub.typeface, expected.faces));
        REQUIRE(sub.characterRanges.Size() == expected.ranges.Size());
        for (usize range = 0; range < expected.ranges.Size(); ++range) {
            CHECK(sub.characterRanges[range].first == expected.ranges[range].first &&
                  sub.characterRanges[range].last == expected.ranges[range].last);
        }
    }

    auto library = saved.objects.Resolve<TextLibraryData>(access, data);
    REQUIRE(library);
    CHECK(IsFile(allocator, library.Value().Get().Value()->data, layout.icuData));
}

} // namespace

// 정의한 face는 모두 도구 글꼴에 원본이 있고 경로와 id가 겹치지 않는다.
TEST(EngineFontContent_FacesAreUnique) {
    const Span<const ui::EngineFontFace> faces = ui::EngineFontFaces();
    for (usize index = 0; index < faces.Size(); ++index) {
        CHECK(!ui::EngineFontSourceFile(faces[index]).IsEmpty());
        CHECK(faces[index].id != EngineFontId && faces[index].id != TextLibraryDataId);
        for (usize other = 0; other < index; ++other) {
            CHECK(faces[index].id != faces[other].id && faces[index].path != faces[other].path);
        }
    }

    CHECK(ui::EngineFontSourceFile({.fileName = "/Missing.ttf"}).IsEmpty());
}

// 프로젝트 없이 엔진 콘텐츠에 쓴다. 다시 부르면 거부하고, --replace는 같은 id로 다시 쓴다.
TEST(EngineFontContent_WritesTheEngineFonts) {
    SystemAllocator allocator;
    EngineFontRun run(allocator);
    CommandScene engine("engine-font-content");
    REQUIRE(engine.ready && CopySources(allocator, engine));
    run.context.engineDirectory = engine.root.Root();
    StringBuilder<2048> lines(allocator);
    REQUIRE(ExpectedLines(lines));

    CHECK(run.Call({}) == 0);
    CHECK(StringView(run.captured.out.View()) == lines.View() && run.captured.error.IsEmpty());
    CHECK(engine.Exists("Content/Fonts/Roboto.rasset") &&
          engine.Exists("Content/Fonts/TextLibraryData.rasset") &&
          engine.Exists("Content/Fonts/Faces/Roboto_VeryLight.rasset"));
    CheckSavedEngineFont(allocator, run);

    CHECK(run.Call({}) == 1);
    CHECK(run.captured.out.IsEmpty() && StringView(run.captured.error.View())
                                            .StartsWith("engine-font-content: DuplicatePath: "
                                                        "/Engine/Fonts/Faces/Roboto_Regular: "));

    const StringView replace[] = {"--replace"};
    CHECK(run.Call(replace) == 0);
    CHECK(StringView(run.captured.out.View()) == lines.View() && run.captured.error.IsEmpty());
    CheckSavedEngineFont(allocator, run);
    StringBuilder<256> trash(allocator);
    REQUIRE(trash.TryAppendFormat("Saved/EngineFontContent/Trash/{}.rasset", EngineFontId));
    CHECK(!engine.Exists(trash.View()));

    // 다시 쓰다 실패하면 엔진의 휴지통에서 원본을 모두 되살린다.
    REQUIRE(engine.RemoveFile(ui::EngineTextLibraryDataFile()));
    CHECK(run.Call(replace) == 1);
    const StringView error(run.captured.error.View());
    CHECK(run.captured.out.IsEmpty() &&
          error.Contains("/Engine/Fonts/Faces/Roboto_Regular: restored the original package\n") &&
          error.Contains("/Engine/Fonts/TextLibraryData: restored the original package\n"));
    CheckSavedEngineFont(allocator, run);
}

// 마지막에 쓰는 ICU 자료의 원본이 없으면 앞에서 쓴 글꼴도 지운다.
TEST(EngineFontContent_MissingSourceLeavesNothing) {
    SystemAllocator allocator;
    EngineFontRun run(allocator);
    CommandScene engine("engine-font-content-missing");
    REQUIRE(engine.ready && CopySources(allocator, engine) &&
            engine.RemoveFile(ui::EngineTextLibraryDataFile()));
    run.context.engineDirectory = engine.root.Root();
    CHECK(run.Call({}) == 1);
    CHECK(run.captured.out.IsEmpty() &&
          StringView(run.captured.error.View())
              .StartsWith("engine-font-content: NotFound: /Engine/Fonts/TextLibraryData: "));
    CHECK(!engine.Exists("Content/Fonts/Roboto.rasset") &&
          !engine.Exists("Content/Fonts/TextLibraryData.rasset") &&
          !engine.Exists("Content/Fonts/Faces/Roboto_Regular.rasset"));
}

// 저장소에 커밋한 에셋이 지금 코드가 쓰는 것과 같다: 원본 글꼴이나 ICU 자료, 도구 글꼴의 조합을
// 바꾸고 engine-font-content --replace를 부르지 않으면 실패한다. 저장소의 잠금을 잡지 않도록 임시
// 엔진 폴더에 복사해 연다.
TEST(EngineFontContent_SavedAssetsMatchTheSources) {
    SystemAllocator allocator;
    EngineFontRun run(allocator);
    CommandScene engine("engine-font-content-saved");
    REQUIRE(engine.ready);
    for (const ui::EngineFontFace& face : ui::EngineFontFaces()) {
        REQUIRE(CopyEngineAsset(allocator, engine, face.path));
    }

    REQUIRE(CopyEngineAsset(allocator, engine, EngineFontPath) &&
            CopyEngineAsset(allocator, engine, TextLibraryDataPath));
    run.context.engineDirectory = engine.root.Root();
    CheckSavedEngineFont(allocator, run);
}

// EngineContent.json5의 필수 목록에 글꼴 항목들이 코드 상수와 같은 경로와 id로 하나씩 있다.
TEST(EngineFontContent_RequiredAssetsMatchTheConstants) {
    struct Expected {
        StringView path;
        AssetId id;
        StringView type;
    };

    const Expected expected[] = {{EngineFontPath, EngineFontId, "Font"},
                                 {EngineTextFontPath, EngineTextFontId, "Font"},
                                 {TextLibraryDataPath, TextLibraryDataId, "TextLibraryData"}};
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(ReadRepositoryFile("Config/EngineContent.json5", bytes));
    JsonDocument json(allocator);
    JsonReadOptions syntax;
    syntax.syntax = JsonSyntax::Json5;
    REQUIRE(
        json.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), syntax)
            .code == JsonErrorCode::None);
    const JsonValue required = json.Root().Find("requiredAssets");
    REQUIRE(required.IsArray());
    for (const Expected& row : expected) {
        StringBuilder<> id(allocator);
        REQUIRE(id.TryAppendFormat("{}", row.id));
        usize count = 0;
        for (usize index = 0; index < required.Size(); ++index) {
            const JsonValue entry = required.At(index);
            if (entry.Find("path").GetString() == row.path) {
                ++count;
                CHECK(entry.Find("id").GetString() == id.View());
                CHECK(entry.Find("type").GetString() == row.type);
            }
        }

        CHECK(count == 1);
    }
}

// 엔진에만 쓰므로 --project를 받지 않는다.
TEST(EngineFontContent_RejectsBadUsage) {
    SystemAllocator allocator;
    EngineFontRun run(allocator);
    for (const StringView argument : {StringView("--project=."), StringView("--font=Other")}) {
        const StringView args[] = {argument};
        CHECK(run.Call(args) == 2);
        CHECK(StringView(run.captured.error.View()).Contains("usage: engine-font-content"));
    }

    const StringView help[] = {"--help"};
    CHECK(run.Call(help) == 0);
    CHECK(StringView(run.captured.out.View()).StartsWith("usage: engine-font-content"));
}

} // namespace engine_font_content_tests_file
