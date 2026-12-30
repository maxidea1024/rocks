#include "TextServiceTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Localization/MetadataTextId.h>
#include <TextCatalog/CatalogInspection.h>

using namespace rocks;
namespace catalog_assets_tests_file {

using namespace rocks::textcatalogtest;

// 에셋 문구 catalog 읽기 시험이다(Docs/Design/Localization 7.2절 "LZ5c3b1 구현 규칙"). Assets 하위
// 폴더의 키는 TextId 표준형이고, 원문은 source·args·asset·field만 갖고, 원문·번역은 서식이다.
constexpr StringView TitleKey = "5e1d2c3b-4a59-4687-9a01-2c3d4e5f6a7b";
constexpr StringView FilesKey = "6f2e3d4c-5b6a-4798-8b12-3d4e5f6a7b8c";
constexpr StringView StaleKey = "7a3f4e5d-6c7b-48a9-9c23-4e5f6a7b8c9d";
constexpr StringView NewKey = "8b4a5f6e-7d8c-49ba-8d34-5f6a7b8c9dae";
constexpr StringView HeroKey = "9c5b6a7f-8e9d-4acb-9e45-6a7b8c9daebf";
constexpr StringView LightKey = "3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7b";
constexpr StringView FilesSource = "{Count, plural, one {# file} other {# files}}";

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

// 에셋 원문 항목 한 줄이다(key: { source: "source", asset: "...", field: "Title" }).
void AppendAssetSource(StringBuilderBase& out, StringView key, StringView source) noexcept {
    out.Append("    \"")
        .Append(key)
        .Append("\": { source: \"")
        .Append(source)
        .Append("\", asset: \"/Game/UI/Menu 0a000000-0000-0000-0000-000000000001\", field: "
                "\"Title\" },\n");
}

// 코드 문구 원문 항목 한 줄이다(key: { source: "source" }).
void AppendSource(StringBuilderBase& out, StringView key, StringView source) noexcept {
    out.Append("    \"").Append(key).Append("\": { source: \"").Append(source).Append("\" },\n");
}

// key(에셋 문구 id)·source 문구를 catalog 하나의 문맥으로 해석한다(편집기가 만드는 에셋 Text와
// 같은 꼴 — sourceRevision은 CodeTextSourceRevision). 만들 수 없으면 Fatal이다.
ResolvedText ShowAssetWith(const TextContextSnapshot& context, StringView key,
                           StringView source) noexcept {
    auto id = TryParseMetadataTextKey(key);
    if (!id) {
        platform::Fatal("The test asset text key is not valid");
    }

    auto text = Text::Localized(id.Value(), CodeTextSourceRevision(source), source);
    if (!text) {
        platform::Fatal("The test text could not be created");
    }

    auto shown = ResolveText(text.Value(), context);
    if (!shown) {
        platform::Fatal("The test text could not be resolved");
    }

    return Move(shown.Value());
}

// key·source 에셋 문구를 catalog 하나의 문맥으로 해석한다. 만들 수 없으면 Fatal이다.
ResolvedText ShowAsset(const CatalogSnapshot& catalog, StringView key, StringView source) noexcept {
    auto context = TextContextSnapshot::Create(CultureTag::Parse(catalog.Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog, 1));
    if (!context) {
        platform::Fatal("The test context could not be created");
    }

    return ShowAssetWith(context.Value(), key, source);
}

// key·source 메타데이터 문구를 catalog 하나의 문맥으로 해석한다. 만들 수 없으면 Fatal이다.
ResolvedText ShowMetadata(const CatalogSnapshot& catalog, StringView key,
                          StringView source) noexcept {
    auto id = TryParseMetadataTextKey(key);
    auto context = TextContextSnapshot::Create(CultureTag::Parse(catalog.Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog, 1));
    if (!id || !context) {
        platform::Fatal("The test key or context is not valid");
    }

    auto text = Text::Metadata(id.Value(), source);
    if (!text) {
        platform::Fatal("The test text could not be created");
    }

    auto shown = ResolveText(text.Value(), context.Value());
    if (!shown) {
        platform::Fatal("The test text could not be resolved");
    }

    return Move(shown.Value());
}

TEST(TextCatalogAssets_ReadsAssetTranslations) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    // 코드·메타데이터·에셋 문구가 한 catalog에 들어간다.
    StringBuilder<256> codeSource(allocator);
    AppendSource(codeSource, "Edit.Copy", "Copy");
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit", codeSource.View()));
    StringBuilder<256> codeLanguage(allocator);
    AppendAcceptedEntry(codeLanguage, "Edit.Copy", "복사", "Copy");
    REQUIRE(WriteFile(folder, "Engine/ko", "ko", "Edit", codeLanguage.View()));
    StringBuilder<256> metaSource(allocator);
    AppendSource(metaSource, LightKey, "Light");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    StringBuilder<256> metaLanguage(allocator);
    AppendAcceptedEntry(metaLanguage, LightKey, "빛", "Light");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));

    StringBuilder<2048> assetSource(allocator);
    AppendAssetSource(assetSource, TitleKey, "Main menu");
    assetSource.Append("    \"").Append(FilesKey).Append("\": { source: \"").Append(FilesSource);
    assetSource.Append("\", args: { Count: \"number\" }, asset: \"/Game/UI/Menu "
                       "0a000000-0000-0000-0000-000000000001\", field: \"Hint\" },\n");
    AppendAssetSource(assetSource, StaleKey, "Options");
    AppendAssetSource(assetSource, NewKey, "Quit");
    REQUIRE(WriteFile(folder, "Engine/en/Assets", "en", "UI", assetSource.View()));
    StringBuilder<2048> assetLanguage(allocator);
    AppendAcceptedEntry(assetLanguage, TitleKey, "주 메뉴", "Main menu");
    AppendAcceptedEntry(assetLanguage, FilesKey, "{Count, plural, other {파일 #개}}", FilesSource);
    // 낡은 확정 번역은 원문이 보이고, 확정 전 새 키는 번역 없음이다.
    AppendAcceptedEntry(assetLanguage, StaleKey, "설정", "Settings");
    assetLanguage.Append("    \"").Append(NewKey).Append("\": { state: \"new\" },\n");
    REQUIRE(WriteFile(folder, "Engine/ko/Assets", "ko", "UI", assetLanguage.View()));
    // Assets의 도구 파일은 읽지 않는다(대소문자 무시).
    REQUIRE(folder.Write("Engine/ko/Assets/Retired.json5", "{ broken"));
    REQUIRE(folder.Write("Engine/ko/Assets/waivers.json5", "{ broken"));

    // 다른 루트의 Assets도 같은 규칙이다(마운트 바로 아래 에셋의 `_Root`).
    StringBuilder<256> gameSource(allocator);
    AppendAssetSource(gameSource, HeroKey, "Hero");
    REQUIRE(WriteFile(folder, "Game/en/Assets", "en", "_Root", gameSource.View()));
    StringBuilder<256> gameLanguage(allocator);
    AppendAcceptedEntry(gameLanguage, HeroKey, "영웅", "Hero");
    REQUIRE(WriteFile(folder, "Game/ko/Assets", "ko", "_Root", gameLanguage.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const String game = CatalogRootPath(folder, "Game");
    const StringView roots[] = {engine.View(), game.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(result.diagnostics.IsEmpty());
    CHECK(result.errorCount == 0);
    REQUIRE(result.catalog.IsValid());
    CHECK(result.catalog.EntryCount() == 6);

    CHECK(ShowText(result.catalog, "Edit.Copy", "Copy").value.View() == "복사");
    CHECK(ShowMetadata(result.catalog, LightKey, "Light").value.View() == "빛");
    CHECK(ShowAsset(result.catalog, TitleKey, "Main menu").value.View() == "주 메뉴");
    CHECK(ShowAsset(result.catalog, HeroKey, "Hero").value.View() == "영웅");
    const ResolvedText stale = ShowAsset(result.catalog, StaleKey, "Options");
    CHECK(stale.value.View() == "Options");
    CHECK(stale.diagnostics.staleTranslations == 1);
    const ResolvedText quit = ShowAsset(result.catalog, NewKey, "Quit");
    CHECK(quit.value.View() == "Quit");
    CHECK(quit.diagnostics.missingTranslations == 1);
    // 에셋 문구 번역은 서식이다(Format이 인자를 채운다).
    auto files = TryParseMetadataTextKey(FilesKey);
    REQUIRE(files);
    auto pattern = Text::Localized(files.Value(), CodeTextSourceRevision(FilesSource), FilesSource);
    REQUIRE(pattern);
    auto context = TextContextSnapshot::Create(CultureTag::Parse("ko").Value(),
                                               Span<const CatalogSnapshot>(&result.catalog, 1));
    REQUIRE(context);
    const Text formatted = Text::Format(pattern.Value(), {{"Count", 3}});
    auto shown = ResolveText(formatted, context.Value());
    REQUIRE(shown);
    CHECK(shown.Value().value.View() == "파일 3개");

    // 읽기 범위에서 Assets를 빼면 에셋 번역이 없다(코드·메타데이터는 그대로).
    TextCatalogReadScope scope;
    scope.assets = false;
    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);
    auto withoutAssets =
        ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                           ko.Value(), TextCatalogReadMode::Accepted, nullptr, scope);
    REQUIRE(withoutAssets);
    CHECK(withoutAssets.Value().diagnostics.IsEmpty());
    CHECK(withoutAssets.Value().catalog.EntryCount() == 2);
    CHECK(ShowAsset(withoutAssets.Value().catalog, TitleKey, "Main menu").value.View() ==
          "Main menu");

    // domain 고르기는 Assets 파일 이름에도 같다(`UI`·`_Root`만 — 코드 `Edit`·메타데이터 `Engine`
    // 파일은 열지 않는다).
    const StringView domains[] = {"UI", "_Root"};
    TextCatalogReadScope chosen;
    chosen.domains = Span<const StringView>(domains);
    auto onlyAssets =
        ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                           ko.Value(), TextCatalogReadMode::Accepted, nullptr, chosen);
    REQUIRE(onlyAssets);
    CHECK(onlyAssets.Value().diagnostics.IsEmpty());
    CHECK(onlyAssets.Value().catalog.EntryCount() == 4);
    CHECK(ShowAsset(onlyAssets.Value().catalog, HeroKey, "Hero").value.View() == "영웅");
    CHECK(ShowText(onlyAssets.Value().catalog, "Edit.Copy", "Copy").value.View() == "Copy");
}

TEST(TextCatalogAssets_KeySpacesAndSourceFields) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    constexpr StringView NoteKey = "44444444-0000-4000-8000-000000000001";
    constexpr StringView LimitKey = "44444444-0000-4000-8000-000000000002";
    constexpr StringView ContextKey = "44444444-0000-4000-8000-000000000003";
    constexpr StringView OtherKey = "44444444-0000-4000-8000-000000000004";
    constexpr StringView EmptyKey = "44444444-0000-4000-8000-000000000005";
    constexpr StringView BrokenKey = "44444444-0000-4000-8000-000000000006";
    constexpr StringView ArgsKey = "44444444-0000-4000-8000-000000000007";
    constexpr StringView AssetTypeKey = "44444444-0000-4000-8000-000000000008";
    constexpr StringView GoodKey = "44444444-0000-4000-8000-000000000009";
    StringBuilder<4096> assetSource(allocator);
    // 표준형이 아닌 키(코드 키·대문자)는 거부하고 원문 거부 키로 남긴다.
    AppendAssetSource(assetSource, "Edit.Paste", "Paste");
    AppendAssetSource(assetSource, "44444444-0000-4000-8000-00000000000A", "Upper");
    assetSource.Append("    \"").Append(NoteKey).Append("\": { source: \"A\", note: \"n\" },\n");
    assetSource.Append("    \"").Append(LimitKey).Append("\": { source: \"B\", maxChars: 4 },\n");
    assetSource.Append("    \"")
        .Append(ContextKey)
        .Append("\": { source: \"C\", context: \"c\" },\n");
    assetSource.Append("    \"").Append(OtherKey).Append("\": { source: \"D\", owner: \"o\" },\n");
    assetSource.Append("    \"").Append(EmptyKey).Append("\": { source: \"\" },\n");
    // 에셋 문구 원문은 서식이다: 문법 오류는 원문 거부다.
    assetSource.Append("    \"").Append(BrokenKey).Append("\": { source: \"{Count\" },\n");
    assetSource.Append("    \"").Append(ArgsKey).Append(
        "\": { source: \"{Count, plural, other {#}}\", args: { Count: \"text\" } },\n");
    assetSource.Append("    \"").Append(AssetTypeKey).Append("\": { source: \"E\", asset: 3 },\n");
    AppendAssetSource(assetSource, GoodKey, "Good");
    REQUIRE(WriteFile(folder, "Engine/en/Assets", "en", "UI", assetSource.View()));
    // 코드 문구 파일의 asset·field는 모르는 필드다.
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit",
                      "    \"Edit.Copy\": { source: \"Copy\", asset: \"a\", field: \"f\" },\n"));

    StringBuilder<1024> assetLanguage(allocator);
    AppendAcceptedEntry(assetLanguage, GoodKey, "좋음", "Good");
    // 원문이 거부된 키다 — 진단이 원인을 가리킨다.
    AppendAcceptedEntry(assetLanguage, "Edit.Paste", "붙여넣기", "Paste");
    AppendAcceptedEntry(assetLanguage, NoteKey, "가", "A");
    REQUIRE(WriteFile(folder, "Engine/ko/Assets", "ko", "UI", assetLanguage.View()));
    // 코드 언어 파일의 같은 키 번역은 원문 거부(Assets 파일의 키 공간 오류)를 원인으로 가리킨다.
    StringBuilder<512> codeLanguage(allocator);
    AppendAcceptedEntry(codeLanguage, "Edit.Paste", "붙여넣기", "Paste");
    REQUIRE(WriteFile(folder, "Engine/ko", "ko", "Edit", codeLanguage.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "asset text key 'Edit.Paste' is not a text id in the standard form") ==
          2);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "asset text key '44444444-0000-4000-8000-00000000000A' is not a text "
                           "id") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "asset text '44444444-0000-4000-8000-000000000001' has unknown field "
                           "'note' (an asset text has only 'source', 'args', 'asset' and "
                           "'field')") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "has unknown field 'maxChars'") ==
          1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "asset text '44444444-0000-4000-8000-000000000003' has unknown field "
                           "'context'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error, "has unknown field 'owner'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "asset text '44444444-0000-4000-8000-000000000005' has an empty "
                           "'source'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '44444444-0000-4000-8000-000000000006' has a source text pattern "
                           "error") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '44444444-0000-4000-8000-000000000007' declares argument "
                           "'Count' as \"text\"") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '44444444-0000-4000-8000-000000000008' has an invalid "
                           "'asset'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'Edit.Copy' has unknown field 'asset'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'Edit.Copy' has unknown field 'field'") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text 'Edit.Paste' has no usable source entry (the source entry was "
                           "rejected)") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '44444444-0000-4000-8000-000000000001' has no usable source "
                           "entry") == 1);
    CHECK(result.errorCount == 15);
    CHECK(result.diagnostics.Size() == 15);
    CHECK(result.catalog.EntryCount() == 1);
    CHECK(ShowAsset(result.catalog, GoodKey, "Good").value.View() == "좋음");
}

// 에셋 번역 항목 검사는 7.9절 전부다(서식 규칙 포함 — 메타데이터와 다르다).
TEST(TextCatalogAssets_ItemCheckUsesPatterns) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    constexpr StringView BrokenKey = "55555555-0000-4000-8000-000000000001";
    constexpr StringView TagKey = "55555555-0000-4000-8000-000000000002";
    constexpr StringView GoodKey = "55555555-0000-4000-8000-000000000003";
    StringBuilder<1024> assetSource(allocator);
    AppendAssetSource(assetSource, BrokenKey, "{Count} files");
    AppendAssetSource(assetSource, TagKey, "Press <b>Save</>");
    AppendAssetSource(assetSource, GoodKey, "{Count} files");
    REQUIRE(WriteFile(folder, "Engine/en/Assets", "en", "UI", assetSource.View()));
    StringBuilder<1024> assetLanguage(allocator);
    AppendAcceptedEntry(assetLanguage, BrokenKey, "{Число файлов", "{Count} files");
    AppendAcceptedEntry(assetLanguage, TagKey, "Нажмите Сохранить", "Press <b>Save</>");
    AppendAcceptedEntry(assetLanguage, GoodKey, "{Count} файлов", "{Count} files");
    REQUIRE(WriteFile(folder, "Engine/ru/Assets", "ru", "UI", assetLanguage.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ru", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '55555555-0000-4000-8000-000000000001' has a text pattern "
                           "error") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '55555555-0000-4000-8000-000000000002' is missing or changes "
                           "rich text tag <b>") == 1);
    CHECK(result.errorCount == 2);
    CHECK(result.catalog.EntryCount() == 1);
    CHECK(ShowAsset(result.catalog, BrokenKey, "{Count} files").value.View() == "{Count} files");
    CHECK(ShowAsset(result.catalog, TagKey, "Press <b>Save</>").value.View() == "Press <b>Save</>");
}

// Assets 파일 이름은 `_Root`이거나 논리 경로 구성 요소다(아니면 파일 거부).
TEST(TextCatalogAssets_FileNames) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);

    constexpr StringView UnicodeKey = "66666666-0000-4000-8000-000000000001";
    constexpr StringView SpaceKey = "66666666-0000-4000-8000-000000000002";
    constexpr StringView OtherKey = "66666666-0000-4000-8000-000000000003";
    StringBuilder<256> unicode(allocator);
    AppendAssetSource(unicode, UnicodeKey, "Anger");
    REQUIRE(WriteFile(folder, "Engine/en/Assets", "en", "Ärger", unicode.View()));
    StringBuilder<256> space(allocator);
    AppendAssetSource(space, SpaceKey, "Space");
    REQUIRE(WriteFile(folder, "Engine/en/Assets", "en", "My Folder", space.View()));
    StringBuilder<256> other(allocator);
    AppendAssetSource(other, OtherKey, "Other");
    REQUIRE(WriteFile(folder, "Engine/en/Assets", "en", "_Other", other.View()));
    StringBuilder<1024> language(allocator);
    AppendAcceptedEntry(language, UnicodeKey, "분노", "Anger");
    REQUIRE(WriteFile(folder, "Engine/ko/Assets", "ko", "Ärger", language.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "the asset file name 'My Folder' is not a content folder name (a "
                           "logical path component or _Root)") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "the asset file name '_Other' is not a content folder name") == 1);
    CHECK(result.errorCount == 2);
    const TextCatalogDiagnostic* rejected = FindDiagnostic(result, "'My Folder'");
    REQUIRE(rejected != nullptr);
    CHECK(rejected->fileRejected);
    CHECK(result.catalog.EntryCount() == 1);
    CHECK(ShowAsset(result.catalog, UnicodeKey, "Anger").value.View() == "분노");
}

// 코드 문구 등록부 읽기(ReadSourceTexts)는 Assets를 읽지 않는다(에셋 문구는 등록부에 없다).
TEST(TextCatalogAssets_SourceTextsSkipAssets) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<256> codeSource(allocator);
    AppendSource(codeSource, "Edit.Copy", "Copy");
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit", codeSource.View()));
    REQUIRE(folder.MakeFolders("Engine/en/Assets"));
    REQUIRE(folder.Write("Engine/en/Assets/Broken.json5", "{ broken"));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadSourceTexts(platform::PhysicalFileSystem(), Span<const StringView>(roots));
    REQUIRE(read);
    CHECK(read.Value().diagnostics.IsEmpty());
    CHECK(read.Value().sourceFiles == 1);
    REQUIRE(read.Value().texts.Size() == 1);
    CHECK(read.Value().texts[0].key == "Edit.Copy");
}

// 검사용 읽기(InspectCultureFiles)도 Assets를 읽는다(LZ5c3b2): files는 루트마다 언어 폴더 → Meta
// → Assets 차례이고, 에셋 원문·항목의 범위는 Assets이며 원문의 asset·field를 담는다(다른 범위는
// 빈 값). 에셋 항목 검사는 서식이다.
TEST(TextCatalogAssets_InspectionReadsAssets) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<256> codeSource(allocator);
    AppendSource(codeSource, "Edit.Copy", "Copy");
    REQUIRE(WriteFile(folder, "Engine/en", "en", "Edit", codeSource.View()));
    StringBuilder<256> metaSource(allocator);
    AppendSource(metaSource, LightKey, "Light brightness");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    StringBuilder<512> assetSource(allocator);
    AppendAssetSource(assetSource, TitleKey, "Main menu");
    AppendAssetSource(assetSource, FilesKey, "{Count} files");
    REQUIRE(WriteFile(folder, "Engine/en/Assets", "en", "UI", assetSource.View()));
    StringBuilder<256> codeLanguage(allocator);
    AppendAcceptedEntry(codeLanguage, "Edit.Copy", "복사", "Copy");
    REQUIRE(WriteFile(folder, "Engine/ko", "ko", "Edit", codeLanguage.View()));
    StringBuilder<256> metaLanguage(allocator);
    AppendAcceptedEntry(metaLanguage, LightKey, "빛 밝기", "Light brightness");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));
    StringBuilder<512> assetLanguage(allocator);
    AppendAcceptedEntry(assetLanguage, TitleKey, "주 메뉴", "Main menu");
    AppendAcceptedEntry(assetLanguage, FilesKey, "{Count 파일", "{Count} files");
    REQUIRE(WriteFile(folder, "Engine/ko/Assets", "ko", "UI", assetLanguage.View()));

    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);
    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto inspected = InspectCultureFiles(platform::PhysicalFileSystem(),
                                         Span<const StringView>(roots), ko.Value());
    REQUIRE(inspected);
    const TextCatalogInspection& result = inspected.Value();
    CHECK(result.errorCount == 0);
    CHECK(result.diagnostics.IsEmpty());
    REQUIRE(result.files.Size() == 6);
    const StringView files[] = {"Engine/en/Edit.json5",        "Engine/en/Meta/Engine.json5",
                                "Engine/en/Assets/UI.json5",   "Engine/ko/Edit.json5",
                                "Engine/ko/Meta/Engine.json5", "Engine/ko/Assets/UI.json5"};
    for (usize index = 0; index < sizeof(files) / sizeof(files[0]); ++index) {
        CHECK(result.files[index].View().EndsWith(files[index], StringComparison::CaseSensitive));
    }

    // 원문은 키 byte 순이다(TextId가 코드 문구 키보다 앞선다).
    REQUIRE(result.sources.Size() == 4);
    const TextSourceInspection& light = result.sources[0];
    CHECK(light.key == LightKey);
    CHECK(light.scope == TextCatalogScope::Metadata);
    CHECK(light.asset.IsEmpty());
    CHECK(light.field.IsEmpty());
    const TextSourceInspection& title = result.sources[1];
    CHECK(title.key == TitleKey);
    CHECK(title.scope == TextCatalogScope::Assets);
    CHECK(title.source == "Main menu");
    CHECK(title.asset == "/Game/UI/Menu 0a000000-0000-0000-0000-000000000001");
    CHECK(title.field == "Title");
    CHECK(title.context.IsEmpty());
    CHECK(result.sources[2].key == FilesKey);
    CHECK(result.sources[2].scope == TextCatalogScope::Assets);
    CHECK(result.sources[3].key == "Edit.Copy");
    CHECK(result.sources[3].scope == TextCatalogScope::Code);
    CHECK(result.sources[3].asset.IsEmpty());

    REQUIRE(result.entries.Size() == 4);
    CHECK(result.entries[0].key == "Edit.Copy");
    CHECK(result.entries[0].scope == TextCatalogScope::Code);
    CHECK(result.entries[1].key == LightKey);
    CHECK(result.entries[1].scope == TextCatalogScope::Metadata);
    CHECK(result.entries[2].key == TitleKey);
    CHECK(result.entries[2].scope == TextCatalogScope::Assets);
    CHECK(result.entries[2].status == TextEntryStatus::Current);
    CHECK(result.entries[2].findingCount == 0);

    // 서식 오류는 항목 검사 발견(Error)이다(진단이 아니다 — 메타데이터라면 글자 그대로라 발견이
    // 아니다).
    const TextEntryInspection& filesEntry = result.entries[3];
    CHECK(filesEntry.key == FilesKey);
    CHECK(filesEntry.scope == TextCatalogScope::Assets);
    REQUIRE(filesEntry.findingCount == 1);
    const TextFindingInspection& finding = result.findings[filesEntry.firstFinding];
    CHECK(finding.severity == TextCatalogSeverity::Error);
    CHECK(finding.message.View().Contains("has a text pattern error",
                                          StringComparison::CaseSensitive));
    CHECK(result.findingErrors == 1);
}

// 메타데이터·에셋 id는 꼴이 같아 키 공간 검사를 지나므로, 원문과 범위가 다른 폴더의 언어 항목
// (Meta의 에셋 id, Assets의 메타데이터 id)은 거부한다(실행 중 읽기는 원문, 검사용 읽기는
// Rejected — LZ5c3b2).
TEST(TextCatalogAssets_WrongFolderEntries) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    StringBuilder<256> metaSource(allocator);
    AppendSource(metaSource, LightKey, "Light brightness");
    REQUIRE(WriteFile(folder, "Engine/en/Meta", "en", "Engine", metaSource.View()));
    StringBuilder<512> assetSource(allocator);
    AppendAssetSource(assetSource, TitleKey, "Main menu");
    REQUIRE(WriteFile(folder, "Engine/en/Assets", "en", "UI", assetSource.View()));
    StringBuilder<256> metaLanguage(allocator);
    AppendAcceptedEntry(metaLanguage, TitleKey, "주 메뉴", "Main menu");
    REQUIRE(WriteFile(folder, "Engine/ko/Meta", "ko", "Engine", metaLanguage.View()));
    StringBuilder<256> assetLanguage(allocator);
    AppendAcceptedEntry(assetLanguage, LightKey, "빛 밝기", "Light brightness");
    REQUIRE(WriteFile(folder, "Engine/ko/Assets", "ko", "UI", assetLanguage.View()));

    const String engine = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {engine.View()};
    auto read = ReadCatalog(Span<const StringView>(roots), "ko", TextCatalogReadMode::Accepted);
    REQUIRE(read);
    const TextCatalogReadResult& result = read.Value();
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '5e1d2c3b-4a59-4687-9a01-2c3d4e5f6a7b' belongs in the Assets "
                           "folder, not the Meta folder") == 1);
    CHECK(CountDiagnostics(result, TextCatalogSeverity::Error,
                           "text '3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7b' belongs in the Meta "
                           "folder, not the Assets folder") == 1);
    CHECK(result.errorCount == 2);
    CHECK(result.catalog.EntryCount() == 0);
    CHECK(ShowAsset(result.catalog, TitleKey, "Main menu").value.View() == "Main menu");
    CHECK(ShowMetadata(result.catalog, LightKey, "Light brightness").value.View() ==
          "Light brightness");

    auto ko = CultureTag::Parse("ko");
    REQUIRE(ko);
    auto inspected = InspectCultureFiles(platform::PhysicalFileSystem(),
                                         Span<const StringView>(roots), ko.Value());
    REQUIRE(inspected);
    const TextCatalogInspection& inspection = inspected.Value();
    CHECK(inspection.errorCount == 2);
    REQUIRE(inspection.entries.Size() == 2);
    for (const TextEntryInspection& entry : inspection.entries) {
        CHECK(entry.status == TextEntryStatus::Rejected);
        CHECK(entry.findingCount == 0);
    }

    CHECK(inspection.entries[0].key == TitleKey);
    CHECK(inspection.entries[0].scope == TextCatalogScope::Metadata);
    CHECK(inspection.entries[1].key == LightKey);
    CHECK(inspection.entries[1].scope == TextCatalogScope::Assets);
}

// TextService는 Assets 파일 변경을 다시 읽어 새 번역을 게시한다.
TEST(TextCatalogAssets_ServiceReloadsAssetChanges) {
    SystemAllocator allocator;
    CatalogScratchDirectory folder;
    REQUIRE(folder.created);
    REQUIRE(WriteKorean(folder));
    StringBuilder<512> assetSource(allocator);
    AppendAssetSource(assetSource, TitleKey, "Main menu");
    REQUIRE(WriteFile(folder, "Engine/en/Assets", "en", "UI", assetSource.View()));
    StringBuilder<512> assetLanguage(allocator);
    AppendAcceptedEntry(assetLanguage, TitleKey, "주 메뉴", "Main menu");
    REQUIRE(WriteFile(folder, "Engine/ko/Assets", "ko", "UI", assetLanguage.View()));

    const String root = CatalogRootPath(folder, "Engine");
    const StringView roots[] = {root.View()};
    UniquePtr<TextService> service = MakeService(Span<const StringView>(roots));
    REQUIRE(service->SetCulture("ko"));
    CHECK(ShowAssetWith(service->Acquire(), TitleKey, "Main menu").value.View() == "주 메뉴");

    StringBuilder<512> changed(allocator);
    AppendAcceptedEntry(changed, TitleKey, "첫 메뉴", "Main menu");
    REQUIRE(WriteFile(folder, "Engine/ko/Assets", "ko", "UI", changed.View()));
    service->NoteFileChange(
        MakeChange(platform::DirectoryChangeKind::Modified, "ko/Assets/UI.json5"));
    auto reloaded = service->ReloadChangedFiles();
    REQUIRE(reloaded);
    CHECK(reloaded.Value());
    CHECK(ShowAssetWith(service->Acquire(), TitleKey, "Main menu").value.View() == "첫 메뉴");
}

} // namespace catalog_assets_tests_file
