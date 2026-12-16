#include <TestSupport/Test.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/MetadataTextId.h>
#include <Localization/Text.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/TextSync.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <TextCatalog/CatalogFiles.h>
#include <string.h>

// text-sync의 메타데이터 범위(Docs/Design/Localization 7.3절 "LZ5a2a 구현 규칙", 10.3절
// "메타데이터 동기화"): `en/Meta/<모듈>.json5` golden, 언어 `Meta` 파일의 새 키·원문 바뀜·id 바뀜
// 옮김·Retired와 되살림, 없어진 모듈 파일 지움, 코드 문구 범위와 섞이지 않음, 오류면 아무 파일도
// 쓰지 않음, Keep과 입력 계약.
using namespace rocks;

namespace text_sync_metadata_tests_file {

namespace {

constexpr StringView Today = "2026-12-15";
constexpr StringView Later = "2026-12-20";

constexpr StringView IdA = "0f000000-0000-0000-0000-00000000000a";
constexpr StringView IdB = "0f000000-0000-0000-0000-00000000000b";
constexpr StringView IdC = "0f000000-0000-0000-0000-00000000000c";
constexpr StringView IdD = "0f000000-0000-0000-0000-00000000000d";
constexpr StringView IdE = "0f000000-0000-0000-0000-00000000000e";
constexpr StringView IdF = "0f000000-0000-0000-0000-00000000000f";

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다).
struct MetaScratch {
    MetaScratch() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-textsync-meta-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        (void)platform::PhysicalFileSystem().MakeDirectory(root, length);
    }

    ~MetaScratch() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    String Path(StringView relative) const {
        String path(TextAllocator());
        CHECK(path.TryAssign(StringView(root, length)));
        CHECK(path.TryAppend("/"));
        CHECK(path.TryAppend(relative));
        return path;
    }

    void Write(StringView relative, StringView bytes) const {
        const String path = Path(relative);
        usize slash = 0;
        for (usize index = 0; index < path.View().ByteCount(); ++index) {
            slash = path.View().Data()[index] == '/' ? index : slash;
        }

        CHECK(
            platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.View().Data(), slash));
        platform::File file;
        CHECK(file.Open(platform::PhysicalFileSystem(), path.View().Data(), path.View().ByteCount(),
                        platform::FileOpenMode::CreateAlways));
        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.ByteCount());
        CHECK(written.status);
        CHECK(file.Close());
    }

    void MakeFolder(StringView relative) const {
        const String path = Path(relative);
        CHECK(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.View().Data(),
                                          path.View().ByteCount()));
    }

    // 파일 내용이다. 없으면 "<missing>"이다.
    String Read(StringView relative) const {
        Array<uint8> bytes(TextAllocator());
        bool existed = false;
        CHECK(ReadWholeFile(platform::PhysicalFileSystem(), Path(relative).View(), 1u << 20, bytes,
                            existed));
        String text(TextAllocator());
        CHECK(text.TryAssign(
            existed ? StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())
                    : StringView("<missing>")));
        return text;
    }

    char root[160]{};
    usize length = 0;
};

TextSyncDomain& AddDomainTo(Array<TextSyncDomain>& domains, StringView name) {
    TextSyncDomain domain;
    CHECK(domain.name.TryAssign(name));
    CHECK(domains.TryPushBack(Move(domain)));
    return domains[domains.Size() - 1];
}

void AddMeta(TextSyncDomain& domain, StringView key, StringView source, StringView context) {
    TextSyncText text;
    CHECK(text.key.TryAssign(key));
    CHECK(text.source.TryAssign(source));
    CHECK(text.context.TryAssign(context));
    CHECK(text.file.TryAssign("Source/Module/Public/Module/Type.h"));
    text.line = static_cast<uint32>(domain.texts.Size() + 1);
    CHECK(domain.texts.TryPushBack(Move(text)));
}

void AddCode(TextSyncDomain& domain, StringView key, StringView source) {
    TextSyncText text;
    CHECK(text.key.TryAssign(key));
    CHECK(text.source.TryAssign(source));
    CHECK(text.file.TryAssign("Source/Module/Private/Code.cpp"));
    text.line = static_cast<uint32>(domain.texts.Size() + 1);
    CHECK(domain.texts.TryPushBack(Move(text)));
}

TextSyncRoot MakeRoot(const MetaScratch& scratch) {
    TextSyncRoot root;
    CHECK(root.localizationFolder.TryAssign(scratch.Path("Loc").View()));
    return root;
}

TextSyncResult SyncMeta(const TextSyncRoot& root, StringView date = Today,
                        TextSyncMode mode = TextSyncMode::Write) {
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&root, 1), date,
                        result, mode, TextSyncMetadata::Sync));
    return result;
}

const TextSyncCultureSummary* FindSummary(const TextSyncResult& result, bool metadata) {
    for (const TextSyncCultureSummary& summary : result.cultures) {
        if ((summary.scope == TextSyncScope::Metadata) == metadata) {
            return &summary;
        }
    }

    return nullptr;
}

} // namespace

TEST(TryParseMetadataTextKey_AcceptsOnlyTheStandardForm) {
    auto parsed = TryParseMetadataTextKey("3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7b");
    CHECK(parsed);
    if (parsed) {
        CHECK(parsed.Value().high == 0x3f2a9c1e7b4d4e8full);
        CHECK(parsed.Value().low == 0x9a012c3d4e5f6a7bull);
    }

    CHECK(TryParseMetadataTextKey(IdA));
    const StringView rejected[] = {
        "",
        "3F2A9C1E-7B4D-4E8F-9A01-2C3D4E5F6A7B",
        "3f2a9c1e7b4d4e8f9a012c3d4e5f6a7b",
        "{3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7b}",
        "3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7",
        "3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7bb",
        "3f2a9c1e-7b4d4-e8f-9a01-2c3d4e5f6a7b",
        "3f2a9c1e-7b4d-4e8f-9a01-2c3d4e5f6a7g",
        "00000000-0000-0000-0000-000000000000",
    };
    for (const StringView key : rejected) {
        auto result = TryParseMetadataTextKey(key);
        CHECK(!result);
        if (!result) {
            CHECK(result.Error() == ErrorCode::InvalidArgument);
        }
    }
}

TEST(TextSyncMetadata_WritesTheSourceFileApartFromCodeTexts) {
    MetaScratch scratch;
    scratch.MakeFolder("Loc/ko");
    TextSyncRoot root = MakeRoot(scratch);
    AddCode(AddDomainTo(root.domains, "Animation"), "Anim.Play", "Play");
    TextSyncDomain& meta = AddDomainTo(root.metadataDomains, "Animation");
    AddMeta(meta, IdB, "Uses {Count} or none", "AnimationClip.additiveType.Help");
    AddMeta(meta, IdA, "Additive Type", "AnimationClip.additiveType.DisplayName");

    const TextSyncResult first = SyncMeta(root);
    CHECK(first.errorCount == 0);
    CHECK(first.changes.Size() == 4);
    const TextSyncCultureSummary* code = FindSummary(first, false);
    const TextSyncCultureSummary* metadata = FindSummary(first, true);
    CHECK(code != nullptr && metadata != nullptr);
    if (code != nullptr && metadata != nullptr) {
        CHECK(code->added == 1);
        CHECK(metadata->added == 2);
        CHECK(metadata->culture.View() == "ko");
    }

    // 원문 서식 검사·args가 없다(`{Count}`가 든 도움말도 글자 그대로).
    CHECK(scratch.Read("Loc/en/Meta/Animation.json5").View() ==
          "// Generated by RocksStrata --run=text-sync from the reflection metadata. Do not edit: "
          "change DisplayName, Help or Category in code and run it again.\n"
          "{\n"
          "  \"format\": 1,\n"
          "  \"culture\": \"en\",\n"
          "  \"domain\": \"Animation\",\n"
          "  \"texts\": {\n"
          "    \"0f000000-0000-0000-0000-00000000000a\": {\n"
          "      \"source\": \"Additive Type\",\n"
          "      \"context\": \"AnimationClip.additiveType.DisplayName\"\n"
          "    },\n"
          "    \"0f000000-0000-0000-0000-00000000000b\": {\n"
          "      \"source\": \"Uses {Count} or none\",\n"
          "      \"context\": \"AnimationClip.additiveType.Help\"\n"
          "    }\n"
          "  }\n"
          "}\n");
    CHECK(scratch.Read("Loc/ko/Meta/Animation.json5").View() ==
          "{\n"
          "  \"format\": 1,\n"
          "  \"culture\": \"ko\",\n"
          "  \"domain\": \"Animation\",\n"
          "  \"texts\": {\n"
          "    \"0f000000-0000-0000-0000-00000000000a\": {\n"
          "      \"state\": \"new\"\n"
          "    },\n"
          "    \"0f000000-0000-0000-0000-00000000000b\": {\n"
          "      \"state\": \"new\"\n"
          "    }\n"
          "  }\n"
          "}\n");
    // 코드 문구 파일에는 메타데이터 키가 없다.
    CHECK(!scratch.Read("Loc/en/Animation.json5").View().Contains(IdA));
    CHECK(!scratch.Read("Loc/ko/Animation.json5").View().Contains(IdA));
    CHECK(scratch.Read("Loc/ko/Animation.json5").View().Contains("Anim.Play"));

    // 같은 입력은 아무 파일도 바꾸지 않는다. Check도 바뀜이 없다.
    CHECK(SyncMeta(root).changes.IsEmpty());
    CHECK(SyncMeta(root, Today, TextSyncMode::Check).changes.IsEmpty());

    // Check는 메타데이터 바뀜을 알리기만 한다.
    AddMeta(meta, IdC, "Loop", "AnimationClip.loop.DisplayName");
    const TextSyncResult checked = SyncMeta(root, Today, TextSyncMode::Check);
    CHECK(checked.changes.Size() == 2);
    CHECK(!scratch.Read("Loc/en/Meta/Animation.json5").View().Contains(IdC));
}

TEST(TextSyncMetadata_ReconcilesRetiresAndRevivesTranslations) {
    MetaScratch scratch;
    scratch.MakeFolder("Loc/de");
    TextSyncRoot first = MakeRoot(scratch);
    TextSyncDomain& before = AddDomainTo(first.metadataDomains, "Animation");
    AddMeta(before, IdA, "Old", "Clip.a.DisplayName");
    AddMeta(before, IdB, "Gone", "Clip.b.DisplayName");
    AddMeta(before, IdC, "Moved", "Clip.c.DisplayName");
    CHECK(SyncMeta(first).errorCount == 0);
    scratch.Write("Loc/de/Meta/Animation.json5",
                  "{format: 1, culture: 'de', domain: 'Animation', texts: {"
                  "'0f000000-0000-0000-0000-00000000000a': {text: 'Alt', translatedFrom: 'Old', "
                  "state: 'translated'},"
                  "'0f000000-0000-0000-0000-00000000000b': {text: 'Weg', translatedFrom: 'Gone', "
                  "state: 'translated'},"
                  "'0f000000-0000-0000-0000-00000000000c': {text: 'Bewegt', translatedFrom: "
                  "'Moved', state: 'translated'}}}");
    // 메타데이터 Waivers는 예약 이름이라 언어 파일로 읽지 않는다.
    scratch.Write("Loc/de/Meta/Waivers.json5", "{not json");

    // A는 원문이 바뀌고, B는 없어지고, C는 같은 원문의 D로 id가 바뀌고, E는 새로 생긴다.
    TextSyncRoot second = MakeRoot(scratch);
    TextSyncDomain& after = AddDomainTo(second.metadataDomains, "Animation");
    AddMeta(after, IdA, "New", "Clip.a.DisplayName");
    AddMeta(after, IdD, "Moved", "Clip.d.DisplayName");
    AddMeta(after, IdE, "Fresh", "Clip.e.DisplayName");
    const TextSyncResult reconciled = SyncMeta(second);
    CHECK(reconciled.errorCount == 0);
    const TextSyncCultureSummary* summary = FindSummary(reconciled, true);
    CHECK(summary != nullptr);
    if (summary != nullptr) {
        CHECK(summary->needsReview == 1);
        CHECK(summary->renamed == 1);
        CHECK(summary->retired == 1);
        CHECK(summary->added == 1);
    }

    CHECK(scratch.Read("Loc/de/Meta/Animation.json5").View() ==
          "{\n"
          "  \"format\": 1,\n"
          "  \"culture\": \"de\",\n"
          "  \"domain\": \"Animation\",\n"
          "  \"texts\": {\n"
          "    \"0f000000-0000-0000-0000-00000000000a\": {\n"
          "      \"text\": \"Alt\",\n"
          "      \"translatedFrom\": \"Old\",\n"
          "      \"state\": \"needs-review\"\n"
          "    },\n"
          "    \"0f000000-0000-0000-0000-00000000000d\": {\n"
          "      \"text\": \"Bewegt\",\n"
          "      \"translatedFrom\": \"Moved\",\n"
          "      \"state\": \"needs-review\"\n"
          "    },\n"
          "    \"0f000000-0000-0000-0000-00000000000e\": {\n"
          "      \"state\": \"new\"\n"
          "    }\n"
          "  }\n"
          "}\n");
    CHECK(scratch.Read("Loc/de/Meta/Retired.json5").View() ==
          "{\n"
          "  \"format\": 1,\n"
          "  \"culture\": \"de\",\n"
          "  \"retired\": {\n"
          "    \"0f000000-0000-0000-0000-00000000000b\": {\n"
          "      \"source\": \"Gone\",\n"
          "      \"date\": \"2026-12-15\",\n"
          "      \"text\": \"Weg\",\n"
          "      \"translatedFrom\": \"Gone\",\n"
          "      \"state\": \"translated\"\n"
          "    }\n"
          "  }\n"
          "}\n");
    // 코드 문구 범위의 Retired와 섞이지 않는다.
    CHECK(scratch.Read("Loc/de/Retired.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/de/Meta/Waivers.json5").View() == "{not json");
    CHECK(SyncMeta(second).changes.IsEmpty());

    // 같은 원문의 id가 나중에 생기면 Retired에서 되살린다(Retired 파일은 비어 지운다).
    TextSyncRoot third = MakeRoot(scratch);
    TextSyncDomain& back = AddDomainTo(third.metadataDomains, "Animation");
    AddMeta(back, IdA, "New", "Clip.a.DisplayName");
    AddMeta(back, IdD, "Moved", "Clip.d.DisplayName");
    AddMeta(back, IdE, "Fresh", "Clip.e.DisplayName");
    AddMeta(back, IdF, "Gone", "Clip.f.DisplayName");
    const TextSyncResult revived = SyncMeta(third, Later);
    summary = FindSummary(revived, true);
    CHECK(summary != nullptr);
    if (summary != nullptr) {
        CHECK(summary->revived == 1);
        CHECK(summary->added == 0);
    }

    CHECK(scratch.Read("Loc/de/Meta/Retired.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/de/Meta/Animation.json5")
              .View()
              .Contains("\"0f000000-0000-0000-0000-00000000000f\": {\n"
                        "      \"text\": \"Weg\",\n"
                        "      \"translatedFrom\": \"Gone\",\n"
                        "      \"state\": \"needs-review\"\n"));
}

TEST(TextSyncMetadata_RemovesFilesOfMissingModulesAndKeepLeavesThem) {
    MetaScratch scratch;
    scratch.MakeFolder("Loc/ko");
    TextSyncRoot root = MakeRoot(scratch);
    AddMeta(AddDomainTo(root.metadataDomains, "Physics"), IdA, "Mass", "Body.mass.DisplayName");
    CHECK(SyncMeta(root).errorCount == 0);
    CHECK(scratch.Read("Loc/en/Meta/Physics.json5").View() != "<missing>");

    // Keep은 메타데이터 파일을 손대지 않는다(코드 문구만 맞춘다).
    TextSyncRoot codeOnly = MakeRoot(scratch);
    AddCode(AddDomainTo(codeOnly.domains, "Physics"), "Physics.Wake", "Wake");
    TextSyncResult kept;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&codeOnly, 1),
                        Today, kept));
    CHECK(kept.errorCount == 0);
    CHECK(scratch.Read("Loc/en/Meta/Physics.json5").View() != "<missing>");
    CHECK(scratch.Read("Loc/ko/Meta/Physics.json5").View() != "<missing>");
    for (const TextSyncCultureSummary& summary : kept.cultures) {
        CHECK(summary.scope == TextSyncScope::Code);
    }

    // Sync에서 모듈이 없으면 그 모듈의 Meta 파일을 지운다(코드 문구 파일은 그대로).
    const TextSyncResult removed = SyncMeta(codeOnly);
    CHECK(removed.errorCount == 0);
    CHECK(scratch.Read("Loc/en/Meta/Physics.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/ko/Meta/Physics.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/en/Physics.json5").View().Contains("Physics.Wake"));
}

TEST(TextSyncMetadata_CategoryOfSeveralModulesGoesToTheFirstModule) {
    MetaScratch scratch;
    TextSyncRoot root = MakeRoot(scratch);
    AddMeta(AddDomainTo(root.metadataDomains, "Zeta"), IdA, "Lighting",
            "Category.Rendering|Lighting");
    TextSyncDomain& alpha = AddDomainTo(root.metadataDomains, "Alpha");
    AddMeta(alpha, IdA, "Lighting", "Category.Rendering|Lighting");
    AddMeta(alpha, IdB, "Speed", "Mover.speed.DisplayName");
    AddMeta(AddDomainTo(root.metadataDomains, "Zeta2"), IdC, "Size", "Box.size.DisplayName");
    CHECK(SyncMeta(root).errorCount == 0);
    CHECK(scratch.Read("Loc/en/Meta/Alpha.json5").View().Contains(IdA));
    CHECK(scratch.Read("Loc/en/Meta/Zeta.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/en/Meta/Zeta2.json5").View().Contains(IdC));
}

TEST(TextSyncMetadata_InvalidTextsAreErrorsAndNothingIsWritten) {
    // MaxTextSourceBytes를 넘는 원문이다('a' 채움 — 크기만 어긋난다).
    Array<char> tooLongBytes(TextAllocator());
    REQUIRE(tooLongBytes.TryResize(MaxTextSourceBytes + 1));
    memset(tooLongBytes.Data(), 'a', tooLongBytes.Size());
    const StringView tooLong(tooLongBytes.Data(), tooLongBytes.Size());
    // 잘못된 UTF-8은 입력이 될 수 없다(String이 거부한다 — 동기화 핵심은 보지 않는다).
    constexpr char InvalidUtf8[] = {'B', 'a', 'd', static_cast<char>(0xC3), 0};
    String invalid(TextAllocator());
    CHECK(!invalid.TryAssign(StringView(InvalidUtf8)));
    const struct {
        StringView key;
        StringView source;
        StringView context;
    } cases[] = {
        {"0F000000-0000-0000-0000-00000000000A", "Upper", "Clip.a.DisplayName"},
        {"0f00000000000000000000000000000a", "Digits", "Clip.a.DisplayName"},
        {"00000000-0000-0000-0000-000000000000", "Zero", "Clip.a.DisplayName"},
        {IdA, "", "Clip.a.DisplayName"},
        {IdA, tooLong, "Clip.a.DisplayName"},
        {IdA, "Speed", ""},
    };
    for (const auto& entry : cases) {
        MetaScratch scratch;
        scratch.MakeFolder("Loc/ko");
        TextSyncRoot root = MakeRoot(scratch);
        AddCode(AddDomainTo(root.domains, "Mover"), "Mover.Go", "Go");
        TextSyncDomain& meta = AddDomainTo(root.metadataDomains, "Mover");
        AddMeta(meta, entry.key, entry.source, entry.context);
        AddMeta(meta, IdB, "Fine", "Mover.fine.DisplayName");
        const TextSyncResult result = SyncMeta(root);
        CHECK(result.errorCount == 1);
        CHECK(result.changes.IsEmpty());
        CHECK(scratch.Read("Loc/en/Meta/Mover.json5").View() == "<missing>");
        CHECK(scratch.Read("Loc/en/Mover.json5").View() == "<missing>");
    }

    // 같은 id의 다른 원문(같은 문맥)·다른 문맥(같은 원문)은 모든 자리를 적는다.
    const StringView contexts[] = {"Mover.a.DisplayName", "Other"};
    for (const StringView context : contexts) {
        MetaScratch scratch;
        TextSyncRoot root = MakeRoot(scratch);
        AddMeta(AddDomainTo(root.metadataDomains, "Mover"), IdA, "Speed", "Mover.a.DisplayName");
        AddMeta(AddDomainTo(root.metadataDomains, "Other"), IdA,
                context == "Other" ? StringView("Speed") : StringView("Velocity"), context);
        const TextSyncResult result = SyncMeta(root);
        CHECK(result.errorCount == 2);
        CHECK(result.changes.IsEmpty());
    }

    // 표준형이 아닌 키를 두 모듈이 쓰면 두 자리 모두 적는다.
    {
        MetaScratch scratch;
        TextSyncRoot root = MakeRoot(scratch);
        constexpr StringView Upper = "0F000000-0000-0000-0000-00000000000A";
        AddMeta(AddDomainTo(root.metadataDomains, "Mover"), Upper, "Speed", "Mover.a.DisplayName");
        AddMeta(AddDomainTo(root.metadataDomains, "Other"), Upper, "Speed", "Mover.a.DisplayName");
        const TextSyncResult result = SyncMeta(root);
        CHECK(result.errorCount == 2);
        CHECK(result.changes.IsEmpty());
    }

    // 코드 문구 범위의 오류도 메타데이터 파일을 쓰지 않는다.
    {
        MetaScratch scratch;
        TextSyncRoot root = MakeRoot(scratch);
        AddCode(AddDomainTo(root.domains, "Mover"), "bad key", "Go");
        AddMeta(AddDomainTo(root.metadataDomains, "Mover"), IdA, "Speed", "Mover.a.DisplayName");
        const TextSyncResult result = SyncMeta(root);
        CHECK(result.errorCount == 1);
        CHECK(result.changes.IsEmpty());
        CHECK(scratch.Read("Loc/en/Meta/Mover.json5").View() == "<missing>");
    }
}

TEST(TextSyncMetadata_SkippedCultureFoldersWarnOnce) {
    MetaScratch scratch;
    scratch.MakeFolder("Loc/KO");
    scratch.MakeFolder("Loc/en-XA");
    TextSyncRoot root = MakeRoot(scratch);
    AddMeta(AddDomainTo(root.metadataDomains, "Mover"), IdA, "Speed", "Mover.a.DisplayName");
    const TextSyncResult result = SyncMeta(root);
    CHECK(result.errorCount == 0);
    usize upperWarnings = 0;
    usize pseudoWarnings = 0;
    for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.file.View().EndsWith("/KO", StringComparison::CaseSensitive)) {
            ++upperWarnings;
        }

        if (diagnostic.file.View().EndsWith("/en-XA", StringComparison::CaseSensitive)) {
            ++pseudoWarnings;
        }
    }

    CHECK(upperWarnings == 1);
    CHECK(pseudoWarnings == 1);
    CHECK(result.cultures.IsEmpty());
    CHECK(scratch.Read("Loc/KO/Meta/Mover.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/en-XA/Meta/Mover.json5").View() == "<missing>");
}

TEST(TextSyncMetadata_HandEditedKeysOfTheOtherScopeStayApart) {
    MetaScratch scratch;
    TextSyncRoot root = MakeRoot(scratch);
    AddCode(AddDomainTo(root.domains, "Mover"), "Mover.Go", "Go");
    AddMeta(AddDomainTo(root.metadataDomains, "Mover"), IdA, "Speed", "Mover.a.DisplayName");
    scratch.MakeFolder("Loc/ko");
    CHECK(SyncMeta(root).errorCount == 0);

    // 코드 문구 언어 파일에 메타데이터 키를, 메타데이터 언어 파일에 코드 키를 손으로 넣는다.
    scratch.Write("Loc/ko/Mover.json5",
                  "{format: 1, culture: 'ko', domain: 'Mover', texts: {"
                  "'Mover.Go': {state: 'new'},"
                  "'0f000000-0000-0000-0000-00000000000a': {text: 'Code', translatedFrom: 'Speed', "
                  "state: 'translated'}}}");
    scratch.Write("Loc/ko/Meta/Mover.json5",
                  "{format: 1, culture: 'ko', domain: 'Mover', texts: {"
                  "'0f000000-0000-0000-0000-00000000000a': {text: 'Meta', translatedFrom: 'Speed', "
                  "state: 'translated'},"
                  "'Mover.Go': {text: 'Gehen', translatedFrom: 'Go', state: 'translated'}}}");
    const TextSyncResult result = SyncMeta(root);
    CHECK(result.errorCount == 0);

    // 각 범위는 다른 범위의 키를 없어진 키로 다룬다(번역은 그 범위의 Retired로).
    CHECK(scratch.Read("Loc/ko/Retired.json5").View().Contains(IdA));
    CHECK(!scratch.Read("Loc/ko/Retired.json5").View().Contains("Mover.Go"));
    CHECK(scratch.Read("Loc/ko/Meta/Retired.json5").View().Contains("Mover.Go"));
    CHECK(!scratch.Read("Loc/ko/Meta/Retired.json5").View().Contains(IdA));
    CHECK(scratch.Read("Loc/ko/Meta/Mover.json5").View().Contains("\"text\": \"Meta\""));
    CHECK(!scratch.Read("Loc/ko/Mover.json5").View().Contains(IdA));

    // 메타데이터 언어 파일의 표준형이 아닌 키는 Warning이다.
    usize warnings = 0;
    for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == TextSyncSeverity::Warning &&
            diagnostic.message.View().Contains("Mover.Go")) {
            ++warnings;
        }
    }

    CHECK(warnings == 1);
}

TEST(TextSyncMetadata_ContractViolationsAreInvalidArgument) {
    MetaScratch scratch;
    const auto failsWith = [&scratch](void (*fill)(TextSyncRoot&), TextSyncMetadata metadata) {
        TextSyncRoot root = MakeRoot(scratch);
        fill(root);
        TextSyncResult result;
        auto synced =
            SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&root, 1), Today,
                          result, TextSyncMode::Write, metadata);
        return !synced && synced.Error() == ErrorCode::InvalidArgument;
    };

    // Keep인데 메타데이터 문구가 있다.
    CHECK(failsWith(
        [](TextSyncRoot& root) {
            AddMeta(AddDomainTo(root.metadataDomains, "M"), IdA, "Speed", "M.a.DisplayName");
        },
        TextSyncMetadata::Keep));
    // 코드 문구에 context가 있다.
    CHECK(failsWith(
        [](TextSyncRoot& root) {
            TextSyncDomain& code = AddDomainTo(root.domains, "M");
            AddCode(code, "M.Go", "Go");
            CHECK(code.texts[0].context.TryAssign("M.go"));
        },
        TextSyncMetadata::Sync));
    // 메타데이터 문구에 note·maxChars가 있다.
    CHECK(failsWith(
        [](TextSyncRoot& root) {
            TextSyncDomain& meta = AddDomainTo(root.metadataDomains, "M");
            AddMeta(meta, IdA, "Speed", "M.a.DisplayName");
            CHECK(meta.texts[0].note.TryAssign("A note"));
        },
        TextSyncMetadata::Sync));
    CHECK(failsWith(
        [](TextSyncRoot& root) {
            TextSyncDomain& meta = AddDomainTo(root.metadataDomains, "M");
            AddMeta(meta, IdA, "Speed", "M.a.DisplayName");
            meta.texts[0].maxChars = 4;
        },
        TextSyncMetadata::Sync));
    CHECK(scratch.Read("Loc/en/Meta/M.json5").View() == "<missing>");
}

} // namespace text_sync_metadata_tests_file
