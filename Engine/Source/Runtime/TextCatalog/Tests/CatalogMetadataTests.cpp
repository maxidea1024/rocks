#include "TextServiceTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/MetadataTextId.h>
#include <TextCatalog/CatalogInspection.h>

using namespace rocks;
namespace catalog_metadata_tests_file {

using namespace rocks::textcatalogtest;

// 메타데이터 catalog 읽기 시험이다(Docs/Design/Localization 7.2절 "LZ5a2b 구현 규칙"). Meta 하위
// 폴더의 키는 TextId 표준형이고, 원문은 source·context만 갖고, 번역은 글자 그대로 검사한다.
constexpr StringView LightKey = "3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7b";
constexpr StringView IntensityKey = "0a1b2c3d-4e5f-4a6b-8c7d-9e0f1a2b3c4d";
constexpr StringView NewKey = "11111111-2222-4333-8444-555555555555";
constexpr StringView BracesKey = "22222222-3333-4444-8555-666666666666";
constexpr StringView SpeedKey = "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee";

// relative 폴더(시험 폴더 기준)에 culture·domain 번역 파일을 쓴다.
bool WriteFile(const CatalogScratchDirectory& folder, StringView directory, StringView culture,
               StringView domain, StringView entries) noexcept {
    SystemAllocator allocator;
    StringBuilder<256> path(allocator);
    path.Append(directory).Append("/").Append(domain).Append(".json5");
    StringBuilder<2048> bytes(allocator);
    AppendCatalogFile(bytes, culture, domain, entries);
    return folder.MakeFolders(directory) && folder.Write(path.View(), bytes.View());
}

// 원문 항목 한 줄이다(key: { source: "source" }).
void AppendSource(StringBuilderBase& out, StringView key, StringView source) noexcept {
    out.Append("    \"").Append(key).Append("\": { source: \"").Append(source).Append("\" },\n");
}

// key(메타데이터 키)·source 문구를 context로 해석한다. 만들 수 없으면 Fatal이다.
ResolvedText ShowMetadataWith(const TextContextSnapshot& context, StringView key,
                              StringView source) noexcept {
    auto id = TryParseMetadataTextKey(key);
    if (!id) {
        platform::Fatal("The test metadata key is not valid");
    }

    auto text = Text::Metadata(id.Value(), source);
    if (!text) {
        platform::Fatal("The test text could not be created");
    }

    auto shown = ResolveText(text.Value(), context);
    if (!shown) {
        platform::Fatal("The test text could not be resolved");
    }

    return Move(shown.Value());
}

// key(메타데이터 키)·source 문구를 catalog 하나의 문맥으로 해석한다. 만들 수 없으면 Fatal이다.
ResolvedText ShowMetadata(const CatalogSnapshot& catalog, StringView key,
                          StringView source) noexcept {
    auto context = TextContextSnapshot::Create(CultureTag::Parse(catalog.Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog, 1));
    if (!context) {
        platform::Fatal("The test context could not be created");
    }

    return ShowMetadataWith(context.Value(), key, source);
}

// 검사용 읽기 결과에서 message에 needle이 있는 Error 진단의 수다.
usize CountInspectionErrors(const TextCatalogInspection& result, StringView needle) noexcept {
    usize count = 0;
    for (const TextCatalogDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == TextCatalogSeverity::Error &&
            diagnostic.message.View().Contains(needle, StringComparison::CaseSensitive)) {
            ++count;
        }
    }

    return count;
}

TEST(TextCatalogMeta_ReadsMetadataTranslations) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    // 코드 문구와 메타데이터 문구가 한 catalog에 들어간다.
    StringBuilder<256> codeSource(allocator);
    AppendSource(codeSource, "Edit.Copy", "Copy");
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit", codeSource.View()));
    StringBuilder<256> codeLanguage(allocator);
    AppendAcceptedEntry(codeLanguage, "Edit.Copy", "복사", "Copy");
    REQUIRE(WriteFile(folder, "Engine/ko", "ko", "Edit", codeLanguage.View()));

    StringBuilder<1024> metaSource(allocator);
    metaSource.Append("    \"").Append(LightKey).Append(
        "\": { source: \"Light brightness\", context: \"Light.Intensity\" },\n");
    AppendSource(metaSource, IntensityKey, "Intensity");
    AppendSource(metaSource, NewKey, "Radius");
    // 서식이 아니다: 중괄호는 글자이고 번역의 다른 중괄호도 오류가 아니다.
    AppendSource(metaSource, BracesKey, "Use {name} as is");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    StringBuilder<1024> metaLanguage(allocator);
    AppendAcceptedEntry(metaLanguage, LightKey, "빛 밝기", "Light brightness");
    // 낡은 확정 번역은 원문이 보인다.
    AppendAcceptedEntry(metaLanguage, IntensityKey, "세기", "Old intensity");
    metaLanguage.Append("    \"").Append(NewKey).Append("\": { state: \"new\" },\n");
    AppendAcceptedEntry(metaLanguage, BracesKey, "{이름}을 그대로 쓴다", "Use {name} as is");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));
    // Meta의 도구 파일은 읽지 않는다(대소문자 무시).
    REQUIRE(folder.Write("Engine/ko/Meta/Retired.json5", "{ broken"));
    REQUIRE(folder.Write("Engine/ko/Meta/waivers.json5", "{ broken"));

    // 다른 루트의 Meta도 같은 규칙이다.
    StringBuilder<256> gameSource(allocator);
    AppendSource(gameSource, SpeedKey, "Speed");
    REQUIRE(WriteFile(folder, "Game/en/Meta", "en", "Game", gameSource.View()));
    StringBuilder<256> gameLanguage(allocator);
    AppendAcceptedEntry(gameLanguage, SpeedKey, "속도", "Speed");
    REQUIRE(WriteFile(folder, "Game/ko/Meta", "ko", "Game", gameLanguage.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.diagnostics.IsEmpty());
    CHECK(result.errorCount == 0);
    REQUIRE(result.catalog.IsValid());
    CHECK(result.catalog.EntryCount() == 5);

    CHECK(ShowText(result.catalog, "Edit.Copy", "Copy").value.View() == "복사");
    CHECK(ShowMetadata(result.catalog, LightKey, "Light brightness").value.View() == "빛 밝기");
    CHECK(ShowMetadata(result.catalog, BracesKey, "Use {name} as is").value.View() ==
          "{이름}을 그대로 쓴다");
    CHECK(ShowMetadata(result.catalog, SpeedKey, "Speed").value.View() == "속도");
    const ResolvedText intensity = ShowMetadata(result.catalog, IntensityKey, "Intensity");
    CHECK(intensity.value.View() == "Intensity");
    CHECK(intensity.diagnostics.staleTranslations == 1);
    const ResolvedText radius = ShowMetadata(result.catalog, NewKey, "Radius");
    CHECK(radius.value.View() == "Radius");
    CHECK(radius.diagnostics.missingTranslations == 1);
}

TEST(TextCatalogMeta_KeySpacesStayApart) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    // 코드 문구 파일의 표준형 키는 거부하고 원문 거부 키로 남긴다.
    StringBuilder<512> codeSource(allocator);
    AppendSource(codeSource, "Edit.Copy", "Copy");
    AppendSource(codeSource, LightKey, "Light");
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit", codeSource.View()));
    // Meta 파일의 표준형이 아닌 키(코드 키·대문자·괄호)는 거부한다.
    StringBuilder<1024> metaSource(allocator);
    AppendSource(metaSource, "Edit.Paste", "Paste");
    AppendSource(metaSource, "3F2A9C1E-7B4D-4E8F-9A01-2C3D4E5F6A7B", "Upper");
    AppendSource(metaSource, "{0a1b2c3d-4e5f-4a6b-8c7d-9e0f1a2b3c4d}", "Braced");
    AppendSource(metaSource, "00000000-0000-0000-0000-000000000000", "Zero");
    AppendSource(metaSource, SpeedKey, "Speed");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));

    // 언어 쪽: 범위가 틀린 키는 거부하고 남기지 않는다(옳은 항목과 중복으로 묶지 않는다).
    StringBuilder<1024> codeLanguage(allocator);
    AppendAcceptedEntry(codeLanguage, "Edit.Copy", "복사", "Copy");
    AppendAcceptedEntry(codeLanguage, SpeedKey, "속도", "Speed");
    REQUIRE(WriteFile(folder, "Engine/ko", "ko", "Edit", codeLanguage.View()));
    StringBuilder<1024> metaLanguage(allocator);
    AppendAcceptedEntry(metaLanguage, "Edit.Copy", "복사하기", "Copy");
    AppendAcceptedEntry(metaLanguage, SpeedKey, "빠르기", "Speed");
    // 원문이 코드 파일에서 거부된 키다 — 진단이 원인을 가리킨다.
    AppendAcceptedEntry(metaLanguage, LightKey, "빛", "Light");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text key '3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7b' is a metadata text "
                           "id; metadata texts belong in the Meta folder") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text key 'aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee' is a metadata text "
                           "id") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "metadata text key 'Edit.Paste' is not a text id in the standard "
                           "form") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "metadata text key 'Edit.Copy' is not a text id") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "metadata text key '3F2A9C1E-") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "metadata text key '{0a1b2c3d-") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "metadata text key '00000000-") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7b' has no usable source "
                           "entry") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "is also in") == 0);
    CHECK(result.errorCount == 8);
    CHECK(result.diagnostics.Size() == 8);

    // 옳은 범위의 항목은 그대로 들어간다.
    CHECK(result.catalog.EntryCount() == 2);
    CHECK(ShowText(result.catalog, "Edit.Copy", "Copy").value.View() == "복사");
    CHECK(ShowMetadata(result.catalog, SpeedKey, "Speed").value.View() == "빠르기");
}

TEST(TextCatalogMeta_SourceEntriesHaveOnlySourceAndContext) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    constexpr StringView NoteKey = "11111111-0000-4000-8000-000000000001";
    constexpr StringView ArgsKey = "11111111-0000-4000-8000-000000000002";
    constexpr StringView LimitKey = "11111111-0000-4000-8000-000000000003";
    constexpr StringView EmptyKey = "11111111-0000-4000-8000-000000000004";
    constexpr StringView ContextKey = "11111111-0000-4000-8000-000000000005";
    constexpr StringView MissingKey = "11111111-0000-4000-8000-000000000006";
    constexpr StringView AssetKey = "11111111-0000-4000-8000-000000000007";
    StringBuilder<2048> metaSource(allocator);
    metaSource.Append("    \"").Append(NoteKey).Append("\": { source: \"A\", note: \"Help.\" },\n");
    metaSource.Append("    \"").Append(ArgsKey).Append(
        "\": { source: \"{Count}\", args: { Count: \"number\" } },\n");
    metaSource.Append("    \"").Append(LimitKey).Append("\": { source: \"B\", maxChars: 4 },\n");
    metaSource.Append("    \"").Append(EmptyKey).Append("\": { source: \"\" },\n");
    metaSource.Append("    \"").Append(ContextKey).Append("\": { source: \"C\", context: 3 },\n");
    metaSource.Append("    \"").Append(MissingKey).Append("\": { context: \"Light.Color\" },\n");
    metaSource.Append("    \"").Append(AssetKey).Append("\": { source: \"D\", asset: \"x\" },\n");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    // 코드 문구 원문에는 context가 없다.
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit",
                      "    \"Edit.Copy\": { source: \"Copy\", context: \"Edit\" },\n"));
    StringBuilder<512> metaLanguage(allocator);
    AppendAcceptedEntry(metaLanguage, NoteKey, "가", "A");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));
    // Meta 파일 머리의 culture는 바깥 언어 폴더 태그다.
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko-KR", "Other", ""));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "has unknown field 'note' (a metadata text has only 'source' and "
                           "'context')") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "has unknown field 'args'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "has unknown field 'maxChars'") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "has unknown field 'asset'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "has an empty 'source'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "has an invalid 'context' (a string)") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '11111111-0000-4000-8000-000000000006' has no 'source'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'Edit.Copy' has unknown field 'context'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "'culture' must name the folder culture 'ko'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '11111111-0000-4000-8000-000000000001' has no usable source "
                           "entry") == 1);
    CHECK(result.errorCount == 10);
    CHECK(result.catalog.EntryCount() == 0);
}

TEST(TextCatalogMeta_ItemCheckIsLiteral) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    constexpr StringView PluralKey = "33333333-0000-4000-8000-000000000001";
    constexpr StringView TagKey = "33333333-0000-4000-8000-000000000002";
    constexpr StringView SpaceKey = "33333333-0000-4000-8000-000000000003";
    constexpr StringView CopyKey = "33333333-0000-4000-8000-000000000004";
    constexpr StringView BrokenKey = "33333333-0000-4000-8000-000000000005";
    constexpr StringView Files = "{Count, plural, one {# file} other {# files}}";
    StringBuilder<1024> metaSource(allocator);
    AppendSource(metaSource, PluralKey, Files);
    AppendSource(metaSource, TagKey, "Press <b>Save</>");
    AppendSource(metaSource, SpaceKey, "Name: ");
    AppendSource(metaSource, CopyKey, "Rocks Engine");
    // 서식 문법에 어긋난 원문도 메타데이터에서는 글자다.
    AppendSource(metaSource, BrokenKey, "{Count");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    StringBuilder<1024> metaLanguage(allocator);
    // ru 복수 범주(few·many)가 없어도 서식이 아니므로 오류가 아니다.
    AppendAcceptedEntry(metaLanguage, PluralKey, "{Count, plural, one {# файл} other {# файлов}}",
                        Files);
    AppendAcceptedEntry(metaLanguage, TagKey, "Нажмите Сохранить", "Press <b>Save</>");
    AppendAcceptedEntry(metaLanguage, SpaceKey, "Имя:", "Name: ");
    AppendAcceptedEntry(metaLanguage, CopyKey, "Rocks Engine", "Rocks Engine");
    AppendAcceptedEntry(metaLanguage, BrokenKey, "{Число", "{Count");
    REQUIRE(WriteFile(folder, "Engine/ru/Meta", "ru", "Engine", metaLanguage.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ru", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '33333333-0000-4000-8000-000000000002' is missing or changes "
                           "rich text tag <b>") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Warning,
                           "text '33333333-0000-4000-8000-000000000003' has 0 leading") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Warning,
                           "text '33333333-0000-4000-8000-000000000004' is the same as the "
                           "source text") == 1);
    CHECK(result.errorCount == 1);
    CHECK(result.diagnostics.Size() == 3);
    CHECK(result.catalog.EntryCount() == 4);
    CHECK(ShowMetadata(result.catalog, PluralKey, Files).value.View() ==
          "{Count, plural, one {# файл} other {# файлов}}");
    CHECK(ShowMetadata(result.catalog, BrokenKey, "{Count").value.View() == "{Число");
    CHECK(ShowMetadata(result.catalog, TagKey, "Press <b>Save</>").value.View() ==
          "Press <b>Save</>");
}

// 코드 문구 등록부 읽기(ReadSourceTexts)는 Meta를 읽지 않는다(메타데이터는 등록부에 없다).
TEST(TextCatalogMeta_SourceTextsSkipMeta) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<256> codeSource(allocator);
    AppendSource(codeSource, "Edit.Copy", "Copy");
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit", codeSource.View()));
    REQUIRE(folder.MakeFolders("Engine/en/Meta"));
    REQUIRE(folder.Write("Engine/en/Meta/Broken.json5", "{ broken"));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(roots));
    REQUIRE(read);
    CHECK(read.Value().diagnostics.IsEmpty());
    CHECK(read.Value().sourceFiles == 1);
    REQUIRE(read.Value().texts.Size() == 1);
    CHECK(read.Value().texts[0].key == "Edit.Copy");
}

// 확정 전 메타데이터 번역은 읽기 방식을 따르고(Preview는 넣고 글자 그대로 검사), 원문이 없는
// 키는 UnknownKey, 다른 범위에서 거부된 원문 키는 SourceRejected다.
TEST(TextCatalogMeta_ReadModesAndUnknownKeys) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    StringBuilder<512> metaSource(allocator);
    AppendSource(metaSource, LightKey, "Light brightness");
    // 손으로 옮긴 코드 키: 원문 거부 키로 남아 같은 코드 키의 번역 진단이 원인을 가리킨다.
    AppendSource(metaSource, "Edit.Paste", "Paste");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    StringBuilder<1024> metaLanguage(allocator);
    // 서식이면 문법 오류인 번역도 글자라 검사를 통과한다.
    metaLanguage.Append("    \"").Append(LightKey).Append(
        "\": { text: \"{빛 밝기\", translatedFrom: \"Light brightness\" },\n");
    AppendAcceptedEntry(metaLanguage, IntensityKey, "세기", "Intensity");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));
    StringBuilder<512> codeLanguage(allocator);
    AppendAcceptedEntry(codeLanguage, "Edit.Paste", "붙여넣기", "Paste");
    REQUIRE(WriteFile(folder, "Engine/ko", "ko", "Edit", codeLanguage.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto preview = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Preview);
    REQUIRE(preview);
    CHECK(CountDiagnostics(preview.Value(), TextCatalogSeverity::Error,
                           "metadata text key 'Edit.Paste' is not a text id") == 1);
    CHECK(CountDiagnostics(preview.Value(), TextCatalogSeverity::Error,
                           "text '0a1b2c3d-4e5f-4a6b-8c7d-9e0f1a2b3c4d' is not in the source "
                           "language files") == 1);
    CHECK(CountDiagnostics(preview.Value(), TextCatalogSeverity::Error,
                           "text 'Edit.Paste' has no usable source entry") == 1);
    CHECK(preview.Value().errorCount == 3);
    CHECK(preview.Value().diagnostics.Size() == 3);
    CHECK(preview.Value().catalog.EntryCount() == 1);
    CHECK(ShowMetadata(preview.Value().catalog, LightKey, "Light brightness").value.View() ==
          "{빛 밝기");

    auto accepted = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(accepted);
    CHECK(accepted.Value().catalog.EntryCount() == 0);
    CHECK(CountDiagnostics(accepted.Value(), TextCatalogSeverity::Warning,
                           "text '3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7b' is not accepted (no "
                           "'accepted')") == 1);
    CHECK(accepted.Value().errorCount == 3);
}

// 루트 사이 Meta 원문은 같은 원문이면 합치고(context는 비교하지 않는다 — note처럼), 다르면 읽기
// 전체가 AlreadyExists다. 언어 Meta 파일 둘의 같은 키는 모두 거부한다.
TEST(TextCatalogMeta_RootsMergeAndConflict) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    StringBuilder<512> engineSource(allocator);
    engineSource.Append("    \"").Append(LightKey).Append(
        "\": { source: \"Light\", context: \"Light.Intensity\" },\n");
    AppendSource(engineSource, SpeedKey, "Speed");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", engineSource.View()));
    StringBuilder<512> gameSource(allocator);
    gameSource.Append("    \"").Append(LightKey).Append(
        "\": { source: \"Light\", context: \"Lamp.Intensity\" },\n");
    REQUIRE(WriteFile(folder, "Game/en/Meta", "en", "Game", gameSource.View()));
    StringBuilder<512> engineLanguage(allocator);
    AppendAcceptedEntry(engineLanguage, LightKey, "빛", "Light");
    AppendAcceptedEntry(engineLanguage, SpeedKey, "속도", "Speed");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", engineLanguage.View()));
    StringBuilder<512> gameLanguage(allocator);
    AppendAcceptedEntry(gameLanguage, SpeedKey, "빠르기", "Speed");
    REQUIRE(WriteFile(folder, "Game/ko/Meta", "ko", "Game", gameLanguage.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    CHECK(CountDiagnostics(read.Value(), TextCatalogSeverity::Error,
                           "text 'aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee' is also in") == 2);
    CHECK(read.Value().errorCount == 2);
    CHECK(read.Value().catalog.EntryCount() == 1);
    CHECK(ShowMetadata(read.Value().catalog, LightKey, "Light").value.View() == "빛");

    StringBuilder<512> conflict(allocator);
    AppendSource(conflict, LightKey, "Lamp");
    REQUIRE(WriteFile(folder, "Game/en/Meta", "en", "Game", conflict.View()));
    auto conflicted =
        ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(!conflicted);
    CHECK(conflicted.Error() == ErrorCode::AlreadyExists);
}

// Meta 파일도 파일 머리(domain)를 검사하고, 거부되면 기억한 이전 내용으로 읽는다.
TEST(TextCatalogMeta_FileRulesAndPreviousContent) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<512> metaSource(allocator);
    AppendSource(metaSource, LightKey, "Light");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    StringBuilder<512> metaLanguage(allocator);
    AppendAcceptedEntry(metaLanguage, LightKey, "빛", "Light");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));
    StringBuilder<512> renamed(allocator);
    AppendCatalogFile(renamed, "ko", "Other", "");
    REQUIRE(folder.Write("Engine/ko/Meta/Renamed.json5", renamed.View()));

    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    TextCatalogFileMemory memory;
    auto first = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                    ko.Value(), TextCatalogReadMode::Accepted, &memory);
    REQUIRE(first);
    CHECK(CountDiagnostics(first.Value(), TextCatalogSeverity::Error,
                           "'domain' must be the file name 'Renamed'") == 1);
    CHECK(first.Value().errorCount == 1);
    CHECK(ShowMetadata(first.Value().catalog, LightKey, "Light").value.View() == "빛");

    REQUIRE(folder.Write("Engine/ko/Meta/Engine.json5", "{ broken"));
    auto second = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                     ko.Value(), TextCatalogReadMode::Accepted, &memory);
    REQUIRE(second);
    CHECK(CountDiagnostics(second.Value(), TextCatalogSeverity::Warning,
                           "the previous content of the file is used") == 1);
    const TextCatalogDiagnostic* broken = FindDiagnostic(second.Value(), "invalid JSON5");
    REQUIRE(broken != nullptr);
    CHECK(broken->fileRejected);
    CHECK(broken->usedPreviousContent);
    CHECK(ShowMetadata(second.Value().catalog, LightKey, "Light").value.View() == "빛");
}

// 메타데이터 원문은 Text::Metadata가 받는 길이(MaxTextSourceBytes) 이하다. 더 긴 문자열이 든
// 파일은 JSON5 읽기의 문자열 한도에 걸려 파일째 거부된다.
TEST(TextCatalogMeta_RejectsOversizedSource) {
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(folder.MakeFolders("Engine/en/Meta"));
    char path[256]{};
    FixedStringBuilder builder{Span<char>(path)};
    REQUIRE(builder.TryAppendFormat("{}/Engine/en/Meta/Engine.json5", folder.View()));
    {
        platform::File file;
        REQUIRE(file.Open(platform::PhysicalFileSystem(), path, builder.ByteCount(),
                          platform::FileOpenMode::CreateAlways));
        SystemAllocator allocator;
        StringBuilder<256> prefix(allocator);
        prefix.Append("{ format: 1, culture: \"en\", domain: \"Engine\", texts: { \"")
            .Append(LightKey)
            .Append("\": { source: \"");
        REQUIRE(static_cast<bool>(file.WriteAll(prefix.View().Data(), prefix.ByteCount()).status));
        constexpr usize ChunkBytes = 1024 * 1024;
        static char chunk[ChunkBytes];
        for (usize index = 0; index < ChunkBytes; ++index) {
            chunk[index] = 'a';
        }

        for (usize written = 0; written < MaxTextSourceBytes; written += ChunkBytes) {
            REQUIRE(static_cast<bool>(file.WriteAll(chunk, ChunkBytes).status));
        }

        constexpr StringView Tail = "a\" } } }\n";
        REQUIRE(static_cast<bool>(file.WriteAll(Tail.Data(), Tail.ByteCount()).status));
        REQUIRE(file.Close());
    }

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogDiagnostic* rejected =
        FindDiagnostic(read.Value(), "invalid JSON5: string is longer than the read limit");
    REQUIRE(rejected != nullptr);
    CHECK(rejected->fileRejected);
    CHECK(read.Value().errorCount == 1);
}

// 검사용 읽기(InspectCultureFiles)도 Meta를 읽어 원문·항목에 metadata·context를 담고(LZ5a2c1),
// 메타데이터 항목은 글자 그대로 검사하며, 범위가 틀린 키는 Error이고 entries에 없다.
TEST(TextCatalogMeta_InspectionReadsMeta) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<512> codeSource(allocator);
    AppendSource(codeSource, "Edit.Copy", "Copy");
    AppendSource(codeSource, SpeedKey, "Speed");
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit", codeSource.View()));
    StringBuilder<512> codeLanguage(allocator);
    AppendAcceptedEntry(codeLanguage, "Edit.Copy", "복사", "Copy");
    AppendAcceptedEntry(codeLanguage, SpeedKey, "속도", "Speed");
    REQUIRE(WriteFile(folder, "Engine/ko", "ko", "Edit", codeLanguage.View()));
    StringBuilder<512> metaSource(allocator);
    metaSource.Append("    \"").Append(LightKey).Append(
        "\": { source: \"Use {name}\", context: \"Light.Intensity\" },\n");
    AppendSource(metaSource, IntensityKey, "Intensity");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    StringBuilder<512> metaLanguage(allocator);
    AppendAcceptedEntry(metaLanguage, LightKey, "{이름} 사용", "Use {name}");
    metaLanguage.Append("    \"")
        .Append(IntensityKey)
        .Append("\": { text: \"세기\", translatedFrom: \"Intensity\" },\n");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));

    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto inspected = InspectCultureFiles(platform::PhysicalFileSystem(),
                                         Span<const StringView>(roots), ko.Value());
    REQUIRE(inspected);
    const TextCatalogInspection& result = inspected.Value();
    CHECK(result.errorCount == 2);
    CHECK(CountInspectionErrors(
              result, "text key 'aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee' is a metadata text "
                      "id") == 2);
    CHECK(result.findings.IsEmpty());
    REQUIRE(result.files.Size() == 4);
    CHECK(result.files[1].View().EndsWith("Engine/en/Meta/Engine.json5",
                                          StringComparison::CaseSensitive));
    CHECK(result.files[3].View().EndsWith("Engine/ko/Meta/Engine.json5",
                                          StringComparison::CaseSensitive));

    REQUIRE(result.sources.Size() == 3);
    const TextSourceInspection& intensity = result.sources[0];
    CHECK(intensity.key == IntensityKey);
    CHECK(result.sources[1].key == LightKey);
    CHECK(result.sources[1].scope == TextCatalogScope::Metadata);
    CHECK(result.sources[1].context == "Light.Intensity");
    CHECK(result.sources[1].source == "Use {name}");
    CHECK(intensity.scope == TextCatalogScope::Metadata);
    CHECK(intensity.context.IsEmpty());
    CHECK(result.sources[2].key == "Edit.Copy");
    CHECK(result.sources[2].scope == TextCatalogScope::Code);

    REQUIRE(result.entries.Size() == 3);
    CHECK(result.entries[0].key == "Edit.Copy");
    CHECK(result.entries[0].scope == TextCatalogScope::Code);
    CHECK(result.entries[1].key == LightKey);
    CHECK(result.entries[1].scope == TextCatalogScope::Metadata);
    CHECK(result.entries[1].status == TextEntryStatus::Current);
    CHECK(result.entries[2].key == IntensityKey);
    CHECK(result.entries[2].status == TextEntryStatus::Unaccepted);
}

// Meta 파일 이름은 모듈 이름이다(아니면 파일 거부). 깨진 Meta 파일도 거부 파일이다. files는 루트
// 순으로 원문 언어 폴더와 그 Meta를 모두 읽은 다음, 루트 순으로 언어 폴더와 그 Meta다.
TEST(TextCatalogMeta_FileNamesAndOrder) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<256> codeSource(allocator);
    AppendSource(codeSource, "Edit.Copy", "Copy");
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit", codeSource.View()));
    StringBuilder<256> badName(allocator);
    AppendSource(badName, LightKey, "Light brightness");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "My-Mod", badName.View()));
    REQUIRE(folder.MakeFolders("Engine/ko/Meta"));
    REQUIRE(folder.Write("Engine/ko/Meta/Broken.json5", "{ broken"));
    StringBuilder<256> gameSource(allocator);
    AppendSource(gameSource, SpeedKey, "Speed");
    REQUIRE(WriteFile(folder, "Game/en/Meta", "en", "Game", gameSource.View()));
    REQUIRE(folder.MakeFolders("Game/ko"));

    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);
    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    auto inspected = InspectCultureFiles(platform::PhysicalFileSystem(),
                                         Span<const StringView>(roots), ko.Value());
    REQUIRE(inspected);
    const TextCatalogInspection& result = inspected.Value();
    CHECK(CountInspectionErrors(result, "the metadata file name 'My-Mod' is not a module name "
                                        "(letters, digits and '_')") == 1);
    CHECK(CountInspectionErrors(result, "invalid JSON5") == 1);
    REQUIRE(result.files.Size() == 4);
    CHECK(result.files[0].View().EndsWith("Engine/en/Edit.json5", StringComparison::CaseSensitive));
    CHECK(result.files[1].View().EndsWith("Engine/en/Meta/My-Mod.json5",
                                          StringComparison::CaseSensitive));
    CHECK(result.files[2].View().EndsWith("Game/en/Meta/Game.json5",
                                          StringComparison::CaseSensitive));
    CHECK(result.files[3].View().EndsWith("Engine/ko/Meta/Broken.json5",
                                          StringComparison::CaseSensitive));
    REQUIRE(result.rejectedFiles.Size() == 2);
    CHECK(result.rejectedFiles[0] == 1);
    CHECK(result.rejectedFiles[1] == 3);
    REQUIRE(result.sources.Size() == 2);
    CHECK(result.sources[0].key == "Edit.Copy");
    CHECK(result.sources[1].key == SpeedKey);
    CHECK(result.sources[1].scope == TextCatalogScope::Metadata);

    // 실행 중 읽기도 같은 규칙이다.
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    usize nameErrors = 0;
    for (const TextCatalogDiagnostic& diagnostic : read.Value().diagnostics) {
        nameErrors += diagnostic.severity == TextCatalogSeverity::Error &&
                              diagnostic.message.View().Contains("is not a module name",
                                                                 StringComparison::CaseSensitive)
                          ? 1
                          : 0;
    }

    CHECK(nameErrors == 1);
}

// TextService는 Meta 파일 변경을 다시 읽어 새 번역을 게시한다.
TEST(TextCatalogMeta_ServiceReloadsMetaChanges) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    StringBuilder<512> metaSource(allocator);
    AppendSource(metaSource, LightKey, "Light brightness");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    StringBuilder<512> metaLanguage(allocator);
    AppendAcceptedEntry(metaLanguage, LightKey, "빛 밝기", "Light brightness");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));

    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko"));
    CHECK(ShowMetadataWith(service->Acquire(), LightKey, "Light brightness").value.View() ==
          "빛 밝기");
    CHECK(ShowWith(service->Acquire(), "Edit.Copy", "Copy").View() == "복사");

    StringBuilder<512> changed(allocator);
    AppendAcceptedEntry(changed, LightKey, "빛의 밝기", "Light brightness");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", changed.View()));
    service->NoteFileChange(
        MakeChange(platform::DirectoryChangeKind::Modified, "ko/Meta/Engine.json5"));
    auto reloaded = service->ReloadChangedFiles();
    REQUIRE(reloaded);
    CHECK(reloaded.Value());
    CHECK(ShowMetadataWith(service->Acquire(), LightKey, "Light brightness").value.View() ==
          "빛의 밝기");
}

} // namespace catalog_metadata_tests_file
