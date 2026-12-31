#include "../../../Runtime/TextLayoutBackend/Tests/TextLibrariesTestSupport.h"
#include "../../AssetDatabase/Tests/AssetImportSceneTestSupport.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Font/Font.generated.h>
#include <Font/FontFace.generated.h>
#include <Font/FontModule.h>
#include <FontTools/FontFaceImporter.h>
#include <Localization/TextContext.h>
#include <TestSupport/NFailAllocator.h>
#include <TextLayout/FontFileInfo.h>
#include <TextLayoutBackend/InspectFontFile.h>

// 글꼴 파일 임포터의 시험이다(Docs/Design/Font 14.4절): 만드는 에셋, 옵션, 경고, 거부, 재임포트.
// 실제 글꼴 파일을 메모리 파일 시스템의 임포트 장면에 넣는다.
using namespace rocks;
namespace font_face_importer_tests_file {

namespace {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::import_scene_test;
using reflection_text::TextDiagnostics;

#define ROCKS_GENERATED_FONTS "Engine/Source/ThirdParty/TestFontGenerated/generated-2026-11-24/"

constexpr const char* OpenTypePath = ROCKS_GENERATED_FONTS "Roboto-Ascii.otf";
constexpr const char* CollectionPath = ROCKS_GENERATED_FONTS "Roboto-NotoNaskhArabic.ttc";
constexpr const char* EmojiPath = ROCKS_GENERATED_FONTS "NotoColorEmoji-U1F600.ttf";
constexpr const char* WoffPath = ROCKS_GENERATED_FONTS "Roboto-Regular.woff";
constexpr const char* RobotoPath = "Engine/Source/ThirdParty/TestFontRoboto/"
                                   "roboto-3-classic-v3.016/hinted/static/Roboto-Regular.ttf";

#undef ROCKS_GENERATED_FONTS

// 글꼴 임포터를 등록한 임포트 장면이다.
struct FontImportScene {
    FontImportScene(AssetEnv& env, Sources& sources, const char* tag) noexcept
        : env(env), scene(env, sources, tag),
          service(env.allocator, scene.layout, scene.Config(env)), tokens(env.allocator),
          diagnostics(env.allocator), warnings(env.allocator), result(env.allocator),
          bytes(env.allocator), source(env.allocator) {
        importer.SetInspector(&text::InspectFontFile);
        ready = scene.ready && RegisterFontTypes(env.modules) &&
                RegisterFontFaceImporter(&importer, scene.importers, tokens) &&
                service.Initialize();
    }

    // fontPath의 글꼴을 원본 파일 name으로 둔다.
    bool Put(const char* fontPath, StringView name) noexcept {
        return textlayouttest::ReadTestFile(fontPath, bytes) && PutBytes(name);
    }

    // 지금 bytes를 원본 파일 name으로 둔다.
    bool PutBytes(StringView name) noexcept {
        source.Clear();
        if (!source.TryAppend("SourceArt/") || !source.TryAppend(name)) {
            return false;
        }

        scene.files.Remove(source.View());
        return scene.files.AddFile(source.View(), bytes.View());
    }

    // 마지막에 둔 원본을 path에 임포트한다. option은 "이름=값" 하나씩이다.
    ErrorCode Import(StringView path, StringView option = {}, StringView second = {}) noexcept {
        const String file = scene.Absolute(env.allocator, source.View());
        const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
        Assignments options(env.allocator);
        for (const StringView text : {option, second}) {
            if (!text.IsEmpty()) {
                options.Add(text);
            }
        }

        warnings.Clear();
        failure = AssetDiagnostic{};
        auto done = service.Import(scene.lock, path, inputs, {}, options.list.View(), diagnostics,
                                   result, &warnings, &failure);
        return done ? ErrorCode::None : done.Error();
    }

    // 마지막에 둔 원본의 임포트 창 내용이다.
    ErrorCode Preview(AssetImportOptionPreview& out) noexcept {
        const String file = scene.Absolute(env.allocator, source.View());
        failure = AssetDiagnostic{};
        auto done = service.PreviewImportOptions(file.View(), importer, {}, out, &failure);
        return done ? ErrorCode::None : done.Error();
    }

    ErrorCode Reimport(StringView path) noexcept {
        warnings.Clear();
        failure = AssetDiagnostic{};
        auto done =
            service.Reimport(scene.lock, path, {}, {}, diagnostics, result, &warnings, &failure);
        return done ? ErrorCode::None : done.Error();
    }

    // 경고가 이 하나뿐인지다.
    bool Warned(AssetDiagnosticCode code, uint64 detail) const noexcept {
        return warnings.Size() == 1 && warnings[0].diagnostic.code == code &&
               warnings[0].diagnostic.detail == detail;
    }

    // path의 에셋을 열어 fn(에셋, 패키지)을 부르고 닫는다. 타입이 다르면 거짓이다.
    template <class T, class Fn>
    bool With(StringView path, Fn&& fn) noexcept {
        auto parsed = scene.layout.ParsePath(path);
        if (!parsed) {
            return false;
        }

        auto entry = service.Index().FindByPath(parsed.Value());
        if (!entry) {
            return false;
        }

        const AssetId id = entry.Value()->id;
        EditorPackageSet& packages = service.Packages();
        Array<AssetId> before(env.allocator);
        if (!packages.CollectOpen(before) || !packages.Open(id)) {
            return false;
        }

        const ObjectHandle package = packages.Find(id)->package;
        auto asset = packages.Registry().FindChild(packages.Access(), package, "");
        T* value = asset ? Pointer<T>(packages.Registry(), asset.Value()) : nullptr;
        const bool passed =
            value != nullptr && fn(*value, *Pointer<Package>(packages.Registry(), package));
        return packages.CloseOpened(before.View()) && passed;
    }

    // path가 하위 face faceCount개와 지금 bytes를 든 FontFace인지다.
    bool IsFace(StringView path, int32 faceCount) noexcept {
        return With<FontFace>(path, [&](const FontFace& face, Package& package) noexcept {
            auto stored = package.BulkBytes(face.sourceData);
            return face.subFaceCount == faceCount && stored &&
                   SameBytes(stored.Value(), bytes.View());
        });
    }

    // path가 face를 names 순서대로 가리키는 OnDemand Font인지다.
    bool IsFont(StringView path, AssetId face, Span<const StringView> names) noexcept {
        return With<Font>(path, [&](const Font& font, Package&) noexcept {
            const auto& entries = font.compositeFont.defaultTypeface.entries;
            const EditorPackageInfo* target = service.Packages().Find(face);
            if (font.cacheType != FontCacheType::OnDemand || target == nullptr ||
                entries.Size() != names.Size()) {
                return false;
            }

            auto handle = service.Packages().Registry().FindChild(service.Packages().Access(),
                                                                  target->package, "");
            for (usize index = 0; index < names.Size(); ++index) {
                auto name = env.names.TryIntern(names[index]);
                if (!handle || !name || entries[index].face.Handle() != handle.Value() ||
                    !(entries[index].name == name.Value()) ||
                    entries[index].subFaceIndex != static_cast<int32>(index)) {
                    return false;
                }
            }

            return true;
        });
    }

    AssetEnv& env;
    ImportScene scene;
    FontFaceImporter importer;
    AssetService service;
    Array<AssetImporterRegistration> tokens;
    TextDiagnostics diagnostics;
    Array<EditorWarning> warnings;
    AssetImportResult result;
    AssetDiagnostic failure;
    Array<uint8> bytes;
    String source;
    bool ready = false;
};

constexpr StringView DefaultEntry[] = {"Default"};

// 원문 문맥으로 푼 문구가 expected인지다.
bool Shows(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

// 칸의 후보 값들이 values 순서인지다.
bool Offers(const AssetImportOptionPreview& preview, usize row,
            std::initializer_list<StringView> values) noexcept {
    const auto& choices = preview.choiceLists[preview.rows[row].choiceList].choices;
    usize at = 0;
    for (const StringView value : values) {
        if (at == choices.Size() || !(choices[at].value.View() == value) ||
            choices[at].label.IsEmpty()) {
            return false;
        }

        ++at;
    }

    return at == choices.Size();
}

} // namespace

TEST(FontFaceImporter_MakesAFaceAndAFont) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FontImportScene at(env, sources, "font-import");
    REQUIRE(at.ready);
    struct Row {
        const char* font;
        StringView file;
        StringView path;
        int32 faceCount;
    };
    // 확장자는 대소문자를 보지 않는다.
    for (const Row& row : {
             Row{RobotoPath, "Text.ttf", "/Game/Text", 1},
             Row{OpenTypePath, "Small.OTF", "/Game/Small", 1},
             Row{CollectionPath, "Many.ttc", "/Game/Many", 2},
             Row{CollectionPath, "Other.otc", "/Game/Other", 2},
         }) {
        REQUIRE(at.Put(row.font, row.file));
        REQUIRE(at.Import(row.path) == ErrorCode::None);
        CHECK(at.warnings.IsEmpty() && at.result.outputs.IsEmpty());
        REQUIRE(at.result.companions.Size() == 1);
        CHECK(at.IsFace(row.path, row.faceCount));
        // 하위 face가 여럿이어도 기본은 첫 face 하나다.
        CHECK(at.IsFont(at.result.companions[0].path.View(), at.result.id, DefaultEntry));
    }

    CHECK(at.scene.files.Has("Content/Text_Font.rasset") &&
          Matches(env, at.scene, at.service.Index()));
}

TEST(FontFaceImporter_Options) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FontImportScene at(env, sources, "font-options");
    REQUIRE(at.ready && at.Put(CollectionPath, "Many.ttc"));
    REQUIRE(at.Import("/Game/Plain", "createFont=No", "entryPerSubFace=true") == ErrorCode::None);
    CHECK(at.result.companions.IsEmpty() && at.IsFace("/Game/Plain", 2));

    // style이 같으므로 family를 붙인다.
    REQUIRE(at.Import("/Game/Many", "entryPerSubFace=true") == ErrorCode::None);
    REQUIRE(at.result.companions.Size() == 1);
    const StringView names[] = {"Roboto Regular", "Noto Naskh Arabic Regular"};
    CHECK(at.IsFont("/Game/Many_Font", at.result.id, names));

    // 하위 face가 하나면 켜도 이름이 Default다.
    REQUIRE(at.Put(OpenTypePath, "One.otf"));
    REQUIRE(at.Import("/Game/One", "entryPerSubFace=true") == ErrorCode::None);
    CHECK(at.IsFont("/Game/One_Font", at.result.id, DefaultEntry));

    // IfMissing: 이름이 비었으면 만들고, 찼으면 만들지 않는다. Yes는 다음 이름을 쓴다.
    REQUIRE(at.Import("/Game/New", "createFont=IfMissing") == ErrorCode::None);
    CHECK(at.result.companions.Size() == 1);
    AssetDeleteResult deleted(env.allocator);
    REQUIRE(at.service.Delete(at.scene.lock, "/Game/New", true, deleted));
    REQUIRE(at.Import("/Game/New", "createFont=IfMissing") == ErrorCode::None);
    CHECK(at.result.companions.IsEmpty());
    REQUIRE(at.service.Delete(at.scene.lock, "/Game/New", true, deleted));
    REQUIRE(at.Import("/Game/New", "createFont=Yes") == ErrorCode::None);
    REQUIRE(at.result.companions.Size() == 1);
    CHECK(at.result.companions[0].path.View() == "/Game/New_Font1");
}

// 내용을 따르고 경고만 남긴다. 규격이 허용하거나 널리 쓰는 짝은 경고하지 않는다.
TEST(FontFaceImporter_Warnings) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FontImportScene at(env, sources, "font-warnings");
    REQUIRE(at.ready);
    using text::FontFileKind;
    struct Row {
        const char* font;
        StringView file;
        FontFileKind kind;
        int32 faceCount;
    };
    uint32 count = 0;
    const auto path = [&]() noexcept {
        auto made = TryFormat(env.allocator, "/Game/Font{}", ++count);
        CHECK(made);
        return Move(made.Value());
    };
    for (const Row& row : {
             Row{OpenTypePath, "Wrong.ttf", FontFileKind::OpenType, 1},
             Row{CollectionPath, "Wrong.ttf", FontFileKind::TrueTypeCollection, 2},
             Row{CollectionPath, "Wrong.otf", FontFileKind::TrueTypeCollection, 2},
             Row{RobotoPath, "Wrong.ttc", FontFileKind::TrueType, 1},
             Row{OpenTypePath, "Wrong.otc", FontFileKind::OpenType, 1},
         }) {
        const String target = path();
        REQUIRE(at.Put(row.font, row.file) && at.Import(target.View()) == ErrorCode::None);
        CHECK(
            at.Warned(AssetDiagnosticCode::FontExtensionMismatch, static_cast<uint64>(row.kind)) &&
            at.IsFace(target.View(), row.faceCount));
    }

    const String allowed = path();
    REQUIRE(at.Put(RobotoPath, "Allowed.otf") && at.Import(allowed.View()) == ErrorCode::None);
    CHECK(at.warnings.IsEmpty());

    // 비트맵만 든 face도 받는다.
    const String emoji = path();
    REQUIRE(at.Put(EmojiPath, "Emoji.ttf") && at.Import(emoji.View()) == ErrorCode::None);
    CHECK(at.Warned(AssetDiagnosticCode::FontFaceNotScalable, 0) && at.IsFace(emoji.View(), 1) &&
          at.result.companions.Size() == 1);
}

// 거부는 아무 파일도 남기지 않는다.
TEST(FontFaceImporter_Refusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FontImportScene at(env, sources, "font-refusals");
    REQUIRE(at.ready);
    const usize files = PackageFiles(at.scene);
    const auto refuses = [&](ErrorCode error, AssetDiagnosticCode code, uint64 detail) noexcept {
        return at.Import("/Game/Bad") == error && at.failure.code == code &&
               at.failure.detail == detail && PackageFiles(at.scene) == files &&
               at.result.companions.IsEmpty();
    };

    REQUIRE(at.Put(WoffPath, "Bad.ttf"));
    CHECK(refuses(ErrorCode::Unsupported, AssetDiagnosticCode::UnsupportedSourceFormat, 0));
    at.bytes.Clear();
    REQUIRE(at.bytes.TryAppend(Bytes("This is not a font.")) && at.PutBytes("Bad.ttf"));
    CHECK(refuses(ErrorCode::Unsupported, AssetDiagnosticCode::UnsupportedSourceFormat, 0));

    // 뒤가 잘린 파일이다.
    REQUIRE(at.Put(OpenTypePath, "Bad.otf") && at.bytes.TryResize(at.bytes.Size() / 2) &&
            at.PutBytes("Bad.otf"));
    CHECK(refuses(ErrorCode::CorruptData, AssetDiagnosticCode::InvalidSource, 0));

    // 둘째 하위 face의 head 테이블 이름을 망가뜨린다. 머리만 보면 바르지만 열리지 않는다.
    REQUIRE(at.Put(CollectionPath, "Bad.ttc"));
    constexpr usize SecondFaceRecords = 463732 + 12;
    constexpr usize RecordBytes = 16;
    constexpr usize SecondFaceTables = 19;
    bool hidden = false;
    for (usize index = 0; index < SecondFaceTables && !hidden; ++index) {
        uint8* tag = at.bytes.Data() + SecondFaceRecords + index * RecordBytes;
        hidden = tag[0] == 'h' && tag[1] == 'e' && tag[2] == 'a' && tag[3] == 'd';
        tag[0] = hidden ? static_cast<uint8>('x') : tag[0];
    }

    REQUIRE(hidden && at.PutBytes("Bad.ttc"));
    CHECK(refuses(ErrorCode::CorruptData, AssetDiagnosticCode::InvalidSource, 1));

    // 검사 함수가 없으면 검사를 빼지 않고 거부한다.
    REQUIRE(at.Put(OpenTypePath, "Bad.otf"));
    at.importer.SetInspector(nullptr);
    CHECK(refuses(ErrorCode::Unsupported, AssetDiagnosticCode::None, 0));
    // 검사 함수가 다른 수를 주면 파일이 모순이다. 메모리 부족은 그대로 알린다.
    at.importer.SetInspector(
        [](Allocator&, Span<const uint8>, Array<text::FontFaceInfo>& out) noexcept {
            out.Clear();
            return Result<void>::Success();
        });
    CHECK(refuses(ErrorCode::CorruptData, AssetDiagnosticCode::InvalidSource, 0));
    at.importer.SetInspector(
        [](Allocator&, Span<const uint8>, Array<text::FontFaceInfo>&) noexcept {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        });
    CHECK(at.Import("/Game/Bad") == ErrorCode::OutOfMemory && PackageFiles(at.scene) == files);
}

// 재임포트는 원본만 바꾼다. 사용자의 설정과 Font는 그대로고, 실패하면 아무것도 바꾸지 않는다.
TEST(FontFaceImporter_Reimport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FontImportScene at(env, sources, "font-reimport");
    REQUIRE(at.ready && at.Put(CollectionPath, "Many.ttc"));
    REQUIRE(at.Import("/Game/Many", "entryPerSubFace=true") == ErrorCode::None);
    const AssetId face = at.result.id;
    Assignments settings(env.allocator);
    settings.Add("hinting=AutoLight").Add("loadingPolicy=Stream");
    REQUIRE(
        at.service.Set(at.scene.lock, "/Game/Many", settings.list.View(), false, at.diagnostics));
    // Set이 연 에셋을 닫는다. 열린 에셋의 재임포트는 Busy다.
    REQUIRE(at.service.Packages().Close(face));

    // 손상된 새 원본이면 파일이 그대로다.
    Array<uint8> before(env.allocator);
    REQUIRE(before.TryAppend(at.scene.files.Bytes("Content/Many.rasset")));
    at.bytes.Clear();
    REQUIRE(at.bytes.TryAppend(Bytes("This is not a font.")) && at.PutBytes("Many.ttc"));
    CHECK(at.Reimport("/Game/Many") == ErrorCode::Unsupported &&
          SameBytes(at.scene.files.Bytes("Content/Many.rasset"), before.View()));

    // 하위 face가 줄었다. 확장자도 어긋난다.
    REQUIRE(at.Put(RobotoPath, "Many.ttc"));
    REQUIRE(at.Reimport("/Game/Many") == ErrorCode::None);
    REQUIRE(at.warnings.Size() == 2);
    CHECK(at.warnings[0].diagnostic.code == AssetDiagnosticCode::FontExtensionMismatch &&
          at.warnings[1].diagnostic.code == AssetDiagnosticCode::FontFaceCountReduced &&
          at.warnings[1].diagnostic.detail == 1 && at.result.companions.IsEmpty());
    CHECK(at.IsFace("/Game/Many", 1));
    CHECK(at.With<FontFace>("/Game/Many", [](const FontFace& value, Package&) noexcept {
        return value.hinting == FontHinting::AutoLight &&
               value.loadingPolicy == FontLoadingPolicy::Stream;
    }));
    const StringView names[] = {"Roboto Regular", "Noto Naskh Arabic Regular"};
    CHECK(at.IsFont("/Game/Many_Font", face, names));

    // 늘어난 것은 알리지 않는다. 지운 Font는 되살아나지 않는다.
    AssetDeleteResult deleted(env.allocator);
    REQUIRE(at.service.Delete(at.scene.lock, "/Game/Many_Font", false, deleted));
    REQUIRE(at.Put(CollectionPath, "Many.ttc") && at.Reimport("/Game/Many") == ErrorCode::None);
    CHECK(at.warnings.IsEmpty() && at.IsFace("/Game/Many", 2) &&
          !at.scene.files.Has("Content/Many_Font.rasset"));
}

// 임포트 창의 내용이다(14.6절 1): 하위 face가 하나면 칸도 하나다. 처음 값은 옵션 없이 가져올 때와
// 같고, 창의 값을 그대로 옵션으로 써도 결과가 같다.
TEST(FontFaceImporter_PreviewsOptions) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FontImportScene at(env, sources, "font-preview");
    REQUIRE(at.ready && at.importer.Info().previewsOptions);
    CHECK(Shows(at.importer.OptionsHeading(), "Import font file"));

    AssetImportOptionPreview single(env.allocator);
    REQUIRE(at.Put(RobotoPath, "One.ttf") && at.Preview(single) == ErrorCode::None);
    REQUIRE(single.IsValid() && single.CanImport() && single.rows.Size() == 1 &&
            single.groups.Size() == 1 && single.table.RowCount() == 1);
    CHECK(Shows(single.title, "Font Face Import Options") &&
          Shows(single.applyToAllLabel, "Apply to All Font Files") &&
          Shows(single.groups[0].title, "Font Asset"));
    CHECK(single.rows[0].path.View() == "createFont" && single.rows[0].selected == 0 &&
          !single.rows[0].note.IsEmpty() && Offers(single, 0, {"Yes", "No", "IfMissing"}));
    CHECK(Shows(single.table.cells[0], "0.") && Shows(single.table.cells[1], "Roboto") &&
          Shows(single.table.cells[2], "Regular"));

    AssetImportOptionPreview many(env.allocator);
    REQUIRE(at.Put(CollectionPath, "Many.ttc") && at.Preview(many) == ErrorCode::None);
    REQUIRE(many.IsValid() && many.rows.Size() == 2 && many.groups[0].rowCount == 2 &&
            many.table.RowCount() == 2);
    CHECK(many.rows[1].path.View() == "entryPerSubFace" && many.rows[1].selected == 0 &&
          many.rows[1].note.IsEmpty() && Offers(many, 1, {"false", "true"}));
    CHECK(Shows(many.table.cells[3], "1.") && Shows(many.table.cells[4], "Noto Naskh Arabic") &&
          Shows(many.table.cells[5], "Regular"));

    // 창에서 고른 값이 그대로 옵션이다. 후보마다 임포트가 받는다.
    const String file = at.scene.Absolute(env.allocator, at.source.View());
    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
    for (usize create = 0; create < 3; ++create) {
        many.rows[0].selected = create;
        many.rows[1].selected = 1;
        Array<reflection_text::TextAssignment> chosen(env.allocator);
        REQUIRE(many.Assignments(chosen));
        auto path = TryFormat(env.allocator, "/Game/Chosen{}", create);
        REQUIRE(path && at.service.Import(at.scene.lock, path.Value().View(), inputs,
                                          at.importer.Info().name, chosen.View(), at.diagnostics,
                                          at.result, &at.warnings, &at.failure));
        const usize fonts = create == 1 ? 0 : 1;
        REQUIRE(at.result.companions.Size() == fonts);
        const StringView names[] = {"Roboto Regular", "Noto Naskh Arabic Regular"};
        CHECK(fonts == 0 || at.IsFont(at.result.companions[0].path.View(), at.result.id, names));
    }
}

// 가져올 수 없는 파일은 창 없이 임포트와 같은 까닭으로 거부한다. 실패는 out을 바꾸지 않는다.
TEST(FontFaceImporter_PreviewRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    FontImportScene at(env, sources, "font-preview-bad");
    REQUIRE(at.ready);
    AssetImportOptionPreview out(env.allocator);
    REQUIRE(at.Put(WoffPath, "Bad.ttf"));
    CHECK(at.Preview(out) == ErrorCode::Unsupported &&
          at.failure.code == AssetDiagnosticCode::UnsupportedSourceFormat && out.rows.IsEmpty());
    REQUIRE(at.Put(OpenTypePath, "Bad.otf") && at.bytes.TryResize(at.bytes.Size() / 2) &&
            at.PutBytes("Bad.otf"));
    CHECK(at.Preview(out) == ErrorCode::CorruptData &&
          at.failure.code == AssetDiagnosticCode::InvalidSource && out.rows.IsEmpty());

    REQUIRE(at.Put(OpenTypePath, "Bad.otf"));
    at.importer.SetInspector(nullptr);
    CHECK(at.Preview(out) == ErrorCode::Unsupported && out.rows.IsEmpty());
}

TEST(FontFaceImporter_PreviewAllocationFailures) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(textlayouttest::ReadTestFile(CollectionPath, bytes));
    FontFaceImporter importer;
    importer.SetInspector(&text::InspectFontFile);
    const AssetImportSource source{.path = "Many.ttc", .bytes = bytes.View()};
    test::NFailAllocator failing(allocator);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; !finished; ++attempt) {
        AssetImportOptionPreview out(failing);
        failing.FailOnAttempt(attempt);
        auto done = importer.PreviewOptions(source, out);
        finished = done.IsOk();
        failing.DisableFailure();
        CHECK(finished ? out.IsValid() && out.table.RowCount() == 2
                       : done.Error() == ErrorCode::OutOfMemory);
        failures += finished ? 0 : 1;
    }

    CHECK(failures > 0);
}

TEST(FontFaceImporter_Registration) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterTable table(env.allocator, env.types);
    Array<AssetImporterRegistration> tokens(env.allocator);
    CHECK(RegisterFontFaceImporter(nullptr, table, tokens).Error() == ErrorCode::InvalidArgument);
    // Font 모듈의 타입이 먼저다.
    FontFaceImporter importer;
    CHECK(RegisterFontFaceImporter(&importer, table, tokens).Error() == ErrorCode::NotFound &&
          tokens.IsEmpty());
    REQUIRE(RegisterFontTypes(env.modules));
    REQUIRE(RegisterFontFaceImporter(&importer, table, tokens));
    CHECK(tokens.Size() == 1);
}

} // namespace font_face_importer_tests_file
