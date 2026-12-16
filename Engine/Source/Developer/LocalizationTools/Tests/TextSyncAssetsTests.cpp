#include <TestSupport/Test.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/TextSync.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <string.h>

// text-sync의 에셋 범위(Docs/Design/Localization 7.3절 "LZ5c3a 구현 규칙", 10.3절 "에셋 문구
// 동기화"): `en/Assets/<폴더>.json5` golden, 언어 `Assets` 파일의 새 키·원문 바뀜·id 바뀜 옮김·
// Retired와 되살림, 없어진 폴더 파일 지움, 다른 범위와 섞이지 않음, 서로 다른 에셋의 같은 id 등
// 오류면 아무 파일도 쓰지 않음, 폴더 이름 규칙, Keep과 입력 계약.
using namespace rocks;

namespace text_sync_assets_tests_file {

namespace {

constexpr StringView Today = "2026-12-17";
constexpr StringView Later = "2026-12-20";

constexpr StringView IdA = "0e000000-0000-0000-0000-00000000000a";
constexpr StringView IdB = "0e000000-0000-0000-0000-00000000000b";
constexpr StringView IdC = "0e000000-0000-0000-0000-00000000000c";
constexpr StringView IdD = "0e000000-0000-0000-0000-00000000000d";
constexpr StringView IdE = "0e000000-0000-0000-0000-00000000000e";
constexpr StringView IdF = "0e000000-0000-0000-0000-00000000000f";

constexpr StringView MenuAsset = "/Game/UI/Menu 0a000000-0000-0000-0000-000000000001";
constexpr StringView HudAsset = "/Game/UI/Hud 0a000000-0000-0000-0000-000000000002";
constexpr StringView HeroAsset = "/Game/Hero 0a000000-0000-0000-0000-000000000003";
constexpr StringView MenuFile = "Content/UI/Menu.rasset";
constexpr StringView HudFile = "Content/UI/Hud.rasset";

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다).
struct AssetScratch {
    AssetScratch() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-textsync-assets-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        (void)platform::PhysicalFileSystem().MakeDirectory(root, length);
    }

    ~AssetScratch() noexcept {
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

void AddAsset(TextSyncDomain& domain, StringView key, StringView source, StringView asset,
              StringView field, StringView file = MenuFile) {
    TextSyncText text;
    CHECK(text.key.TryAssign(key));
    CHECK(text.source.TryAssign(source));
    CHECK(text.asset.TryAssign(asset));
    CHECK(text.field.TryAssign(field));
    CHECK(text.file.TryAssign(file));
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

TextSyncRoot MakeRoot(const AssetScratch& scratch, StringView folder = "Loc") {
    TextSyncRoot root;
    CHECK(root.localizationFolder.TryAssign(scratch.Path(folder).View()));
    return root;
}

TextSyncResult SyncRoots(Span<const TextSyncRoot> roots, StringView date = Today,
                         TextSyncMode mode = TextSyncMode::Write) {
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), roots, date, result, mode,
                        TextSyncMetadata::Keep, TextSyncAssets::Sync));
    return result;
}

TextSyncResult SyncAssets(const TextSyncRoot& root, StringView date = Today,
                          TextSyncMode mode = TextSyncMode::Write) {
    return SyncRoots(Span<const TextSyncRoot>(&root, 1), date, mode);
}

const TextSyncCultureSummary* FindSummary(const TextSyncResult& result, TextSyncScope scope) {
    for (const TextSyncCultureSummary& summary : result.cultures) {
        if (summary.scope == scope) {
            return &summary;
        }
    }

    return nullptr;
}

// 진단 가운데 message에 part가 든 Error의 수다.
usize CountErrors(const TextSyncResult& result, StringView part) {
    usize count = 0;
    for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == TextSyncSeverity::Error &&
            diagnostic.message.View().Contains(part)) {
            ++count;
        }
    }

    return count;
}

// 오류 실행 하나다: 그 결과와, 아무 파일도 쓰지 않았는지(코드 범위 파일 포함)를 본다.
TextSyncResult SyncExpectingErrors(const AssetScratch& scratch, const TextSyncRoot& root) {
    TextSyncResult result = SyncAssets(root);
    CHECK(result.errorCount != 0);
    CHECK(result.changes.IsEmpty());
    CHECK(scratch.Read("Loc/en/Game.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/en/Assets/UI.json5").View() == "<missing>");
    return result;
}

} // namespace

TEST(TextSyncAssets_WritesTheSourceFilesWithAssetAndField) {
    AssetScratch scratch;
    scratch.MakeFolder("Loc/ko");
    TextSyncRoot root = MakeRoot(scratch);
    AddCode(AddDomainTo(root.domains, "Game"), "Game.Start", "Start");
    TextSyncDomain& ui = AddDomainTo(root.assetDomains, "UI");
    AddAsset(ui, IdB, "{Count, plural, one {# coin} other {# coins}} for {Name}", HudAsset,
             "reward", HudFile);
    // 같은 에셋 같은 원문의 두 자리(같은 에셋 안 복사)는 항목 하나이고 byte 순 첫 자리를 적는다.
    AddAsset(ui, IdA, "Play", MenuAsset, "buttons[1].label");
    AddAsset(ui, IdA, "Play", MenuAsset, "buttons[0].label");
    AddAsset(AddDomainTo(root.assetDomains, TextSyncAssetsRootDomain), IdC, "Hero", HeroAsset,
             "displayName", "Content/Hero.rasset");
    AddAsset(AddDomainTo(root.assetDomains, "캐릭터"), IdD, "용사",
             "/Game/캐릭터/용사 "
             "0a000000-0000-0000-0000-000000000004",
             "title", "Content/캐릭터/용사.rasset");

    const TextSyncResult first = SyncAssets(root);
    CHECK(first.errorCount == 0);
    // 코드 en·ko, 에셋 en 셋·ko 셋.
    CHECK(first.changes.Size() == 8);
    const TextSyncCultureSummary* code = FindSummary(first, TextSyncScope::Code);
    const TextSyncCultureSummary* assets = FindSummary(first, TextSyncScope::Assets);
    CHECK(code != nullptr && assets != nullptr);
    CHECK(FindSummary(first, TextSyncScope::Metadata) == nullptr);
    if (code != nullptr && assets != nullptr) {
        CHECK(code->added == 1);
        CHECK(assets->added == 4);
        CHECK(assets->culture.View() == "ko");
    }

    // 원문은 패턴이라 이름·형식이 정해진 인자만 args에 적는다(`{Name}`은 형식이 없다).
    CHECK(scratch.Read("Loc/en/Assets/UI.json5").View() ==
          "// Generated by text-sync from the asset texts. Do not edit: change the texts in the "
          "editor and run text-sync again.\n"
          "{\n"
          "  \"format\": 1,\n"
          "  \"culture\": \"en\",\n"
          "  \"domain\": \"UI\",\n"
          "  \"texts\": {\n"
          "    \"0e000000-0000-0000-0000-00000000000a\": {\n"
          "      \"source\": \"Play\",\n"
          "      \"asset\": \"/Game/UI/Menu 0a000000-0000-0000-0000-000000000001\",\n"
          "      \"field\": \"buttons[0].label\"\n"
          "    },\n"
          "    \"0e000000-0000-0000-0000-00000000000b\": {\n"
          "      \"source\": \"{Count, plural, one {# coin} other {# coins}} for {Name}\",\n"
          "      \"args\": {\n"
          "        \"Count\": \"number\"\n"
          "      },\n"
          "      \"asset\": \"/Game/UI/Hud 0a000000-0000-0000-0000-000000000002\",\n"
          "      \"field\": \"reward\"\n"
          "    }\n"
          "  }\n"
          "}\n");
    CHECK(scratch.Read("Loc/ko/Assets/UI.json5").View() ==
          "{\n"
          "  \"format\": 1,\n"
          "  \"culture\": \"ko\",\n"
          "  \"domain\": \"UI\",\n"
          "  \"texts\": {\n"
          "    \"0e000000-0000-0000-0000-00000000000a\": {\n"
          "      \"state\": \"new\"\n"
          "    },\n"
          "    \"0e000000-0000-0000-0000-00000000000b\": {\n"
          "      \"state\": \"new\"\n"
          "    }\n"
          "  }\n"
          "}\n");
    CHECK(scratch.Read("Loc/en/Assets/_Root.json5").View().Contains("\"domain\": \"_Root\""));
    CHECK(scratch.Read("Loc/en/Assets/_Root.json5").View().Contains("\"field\": \"displayName\""));
    CHECK(scratch.Read("Loc/en/Assets/캐릭터.json5").View().Contains("\"domain\": \"캐릭터\""));
    CHECK(scratch.Read("Loc/ko/Assets/캐릭터.json5").View().Contains(IdD));
    // 코드 문구 파일에는 에셋 키가 없고, 메타데이터 폴더는 만들지 않는다.
    CHECK(!scratch.Read("Loc/en/Game.json5").View().Contains(IdA));
    CHECK(scratch.Read("Loc/ko/Game.json5").View().Contains("Game.Start"));
    CHECK(scratch.Read("Loc/en/Meta/UI.json5").View() == "<missing>");

    // 같은 입력은 아무 파일도 바꾸지 않는다. 모으는 순서를 바꿔도 같은 byte다.
    CHECK(SyncAssets(root).changes.IsEmpty());
    CHECK(SyncAssets(root, Today, TextSyncMode::Check).changes.IsEmpty());
    TextSyncRoot reordered = MakeRoot(scratch);
    AddCode(AddDomainTo(reordered.domains, "Game"), "Game.Start", "Start");
    AddAsset(AddDomainTo(reordered.assetDomains, "캐릭터"), IdD, "용사",
             "/Game/캐릭터/용사 0a000000-0000-0000-0000-000000000004", "title",
             "Content/캐릭터/용사.rasset");
    AddAsset(AddDomainTo(reordered.assetDomains, TextSyncAssetsRootDomain), IdC, "Hero", HeroAsset,
             "displayName", "Content/Hero.rasset");
    TextSyncDomain& again = AddDomainTo(reordered.assetDomains, "UI");
    AddAsset(again, IdA, "Play", MenuAsset, "buttons[0].label");
    AddAsset(again, IdA, "Play", MenuAsset, "buttons[1].label");
    AddAsset(again, IdB, "{Count, plural, one {# coin} other {# coins}} for {Name}", HudAsset,
             "reward", HudFile);
    CHECK(SyncAssets(reordered).changes.IsEmpty());

    // Check는 에셋 바뀜을 알리기만 한다.
    AddAsset(root.assetDomains[0], IdE, "Quit", MenuAsset, "buttons[2].label");
    const TextSyncResult checked = SyncAssets(root, Today, TextSyncMode::Check);
    CHECK(checked.changes.Size() == 2);
    CHECK(!scratch.Read("Loc/en/Assets/UI.json5").View().Contains(IdE));
}

TEST(TextSyncAssets_ReconcilesRetiresAndRevivesTranslations) {
    AssetScratch scratch;
    scratch.MakeFolder("Loc/de");
    TextSyncRoot first = MakeRoot(scratch);
    TextSyncDomain& before = AddDomainTo(first.assetDomains, "UI");
    AddAsset(before, IdA, "Old", MenuAsset, "a");
    AddAsset(before, IdB, "Gone", MenuAsset, "b");
    AddAsset(before, IdC, "Moved", MenuAsset, "c");
    CHECK(SyncAssets(first).errorCount == 0);
    scratch.Write("Loc/de/Assets/UI.json5",
                  "{format: 1, culture: 'de', domain: 'UI', texts: {"
                  "'0e000000-0000-0000-0000-00000000000a': {text: 'Alt', translatedFrom: 'Old', "
                  "state: 'translated'},"
                  "'0e000000-0000-0000-0000-00000000000b': {text: 'Weg', translatedFrom: 'Gone', "
                  "state: 'translated'},"
                  "'0e000000-0000-0000-0000-00000000000c': {text: 'Bewegt', translatedFrom: "
                  "'Moved', state: 'translated'},"
                  "'Hand.Key': {text: 'Hand', translatedFrom: 'Hand', state: 'translated'}}}");
    // 에셋 Waivers는 예약 이름이라 언어 파일로 읽지 않는다.
    scratch.Write("Loc/de/Assets/Waivers.json5", "{not json");

    // A는 원문이 바뀌고, B는 없어지고, C는 같은 원문의 D로 id가 바뀌고(지우고 다시 입력),
    // E는 새로 생긴다. 손으로 넣은 코드 키는 Warning 뒤 없어진 키다.
    TextSyncRoot second = MakeRoot(scratch);
    TextSyncDomain& after = AddDomainTo(second.assetDomains, "UI");
    AddAsset(after, IdA, "New", MenuAsset, "a");
    AddAsset(after, IdD, "Moved", MenuAsset, "d");
    AddAsset(after, IdE, "Fresh", MenuAsset, "e");
    const TextSyncResult reconciled = SyncAssets(second);
    CHECK(reconciled.errorCount == 0);
    usize warnings = 0;
    for (const TextSyncDiagnostic& diagnostic : reconciled.diagnostics) {
        warnings += diagnostic.severity == TextSyncSeverity::Warning &&
                            diagnostic.message.View().Contains(
                                "asset text key 'Hand.Key' is not a text id in the standard form")
                        ? 1
                        : 0;
    }

    CHECK(warnings == 1);
    const TextSyncCultureSummary* summary = FindSummary(reconciled, TextSyncScope::Assets);
    CHECK(summary != nullptr);
    if (summary != nullptr) {
        CHECK(summary->needsReview == 1);
        CHECK(summary->renamed == 1);
        CHECK(summary->retired == 2);
        CHECK(summary->added == 1);
    }

    CHECK(scratch.Read("Loc/de/Assets/UI.json5").View() ==
          "{\n"
          "  \"format\": 1,\n"
          "  \"culture\": \"de\",\n"
          "  \"domain\": \"UI\",\n"
          "  \"texts\": {\n"
          "    \"0e000000-0000-0000-0000-00000000000a\": {\n"
          "      \"text\": \"Alt\",\n"
          "      \"translatedFrom\": \"Old\",\n"
          "      \"state\": \"needs-review\"\n"
          "    },\n"
          "    \"0e000000-0000-0000-0000-00000000000d\": {\n"
          "      \"text\": \"Bewegt\",\n"
          "      \"translatedFrom\": \"Moved\",\n"
          "      \"state\": \"needs-review\"\n"
          "    },\n"
          "    \"0e000000-0000-0000-0000-00000000000e\": {\n"
          "      \"state\": \"new\"\n"
          "    }\n"
          "  }\n"
          "}\n");
    const String retired = scratch.Read("Loc/de/Assets/Retired.json5");
    CHECK(retired.View().Contains("\"0e000000-0000-0000-0000-00000000000b\": {\n"
                                  "      \"source\": \"Gone\",\n"
                                  "      \"date\": \"2026-12-17\",\n"
                                  "      \"text\": \"Weg\""));
    CHECK(retired.View().Contains("Hand.Key"));
    // 코드 문구 범위의 Retired와 섞이지 않는다.
    CHECK(scratch.Read("Loc/de/Retired.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/de/Assets/Waivers.json5").View() == "{not json");
    CHECK(SyncAssets(second).changes.IsEmpty());

    // 같은 원문의 id가 나중에 생기면 Retired에서 되살린다.
    TextSyncRoot third = MakeRoot(scratch);
    TextSyncDomain& back = AddDomainTo(third.assetDomains, "UI");
    AddAsset(back, IdA, "New", MenuAsset, "a");
    AddAsset(back, IdD, "Moved", MenuAsset, "d");
    AddAsset(back, IdE, "Fresh", MenuAsset, "e");
    AddAsset(back, IdF, "Gone", MenuAsset, "f");
    const TextSyncResult revived = SyncAssets(third, Later);
    CHECK(revived.errorCount == 0);
    const TextSyncCultureSummary* again = FindSummary(revived, TextSyncScope::Assets);
    CHECK(again != nullptr);
    if (again != nullptr) {
        CHECK(again->revived == 1);
    }

    CHECK(scratch.Read("Loc/de/Assets/UI.json5")
              .View()
              .Contains("\"0e000000-0000-0000-0000-00000000000f\": {\n"
                        "      \"text\": \"Weg\",\n"
                        "      \"translatedFrom\": \"Gone\",\n"
                        "      \"state\": \"needs-review\""));
    CHECK(!scratch.Read("Loc/de/Assets/Retired.json5").View().Contains(IdB));
}

TEST(TextSyncAssets_RemovesFilesOfMissingFoldersAndKeepLeavesThem) {
    AssetScratch scratch;
    scratch.MakeFolder("Loc/de");
    TextSyncRoot first = MakeRoot(scratch);
    AddAsset(AddDomainTo(first.assetDomains, "UI"), IdA, "Play", MenuAsset, "label");
    AddAsset(AddDomainTo(first.assetDomains, "Old"), IdB, "Gone",
             "/Game/Old/Thing "
             "0a000000-0000-0000-0000-000000000005",
             "label", "Content/Old/Thing.rasset");
    CHECK(SyncAssets(first).errorCount == 0);
    CHECK(scratch.Read("Loc/en/Assets/Old.json5").View() != "<missing>");
    CHECK(scratch.Read("Loc/de/Assets/Old.json5").View() != "<missing>");

    // Keep(에셋을 모으지 않은 호출)은 에셋 파일을 그대로 둔다.
    TextSyncRoot codeOnly = MakeRoot(scratch);
    AddCode(AddDomainTo(codeOnly.domains, "Game"), "Game.Start", "Start");
    TextSyncResult kept;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&codeOnly, 1),
                        Today, kept));
    CHECK(kept.errorCount == 0);
    for (const TextSyncChange& change : kept.changes) {
        CHECK(!change.path.View().Contains("/Assets/"));
    }

    for (const TextSyncCultureSummary& summary : kept.cultures) {
        CHECK(summary.scope == TextSyncScope::Code);
    }

    CHECK(scratch.Read("Loc/en/Assets/Old.json5").View() != "<missing>");
    CHECK(scratch.Read("Loc/de/Assets/Old.json5").View() != "<missing>");

    // Sync에서 없어진 폴더의 원문·언어 파일을 지운다.
    TextSyncRoot second = MakeRoot(scratch);
    AddAsset(AddDomainTo(second.assetDomains, "UI"), IdA, "Play", MenuAsset, "label");
    const TextSyncResult removed = SyncAssets(second);
    CHECK(removed.errorCount == 0);
    CHECK(scratch.Read("Loc/en/Assets/Old.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/de/Assets/Old.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/en/Assets/UI.json5").View() != "<missing>");
}

TEST(TextSyncAssets_InvalidTextsAreErrorsAndNothingIsWritten) {
    AssetScratch scratch;
    scratch.MakeFolder("Loc/de");

    // 같은 id를 두 에셋이 쓰면 원문이 같아도 모든 자리 Error다.
    {
        TextSyncRoot root = MakeRoot(scratch);
        AddCode(AddDomainTo(root.domains, "Game"), "Game.Start", "Start");
        TextSyncDomain& ui = AddDomainTo(root.assetDomains, "UI");
        AddAsset(ui, IdA, "Play", MenuAsset, "label");
        AddAsset(ui, IdA, "Play", HudAsset, "label", HudFile);
        AddAsset(ui, IdB, "Fine", MenuAsset, "other");
        const TextSyncResult result = SyncExpectingErrors(scratch, root);
        CHECK(CountErrors(result, "asset text id '0e000000-0000-0000-0000-00000000000a' is used "
                                  "by more than one asset (2 uses") == 2);
        CHECK(result.errorCount == 2);
        bool hud = false;
        for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
            hud = hud || diagnostic.file.View() == HudFile;
        }

        CHECK(hud);
    }

    // 루트가 달라도 같은 id는 한 문구다.
    {
        TextSyncRoot roots[2] = {MakeRoot(scratch), MakeRoot(scratch, "Plugin/Loc")};
        AddCode(AddDomainTo(roots[0].domains, "Game"), "Game.Start", "Start");
        AddAsset(AddDomainTo(roots[0].assetDomains, "UI"), IdA, "Play", MenuAsset, "label");
        AddAsset(AddDomainTo(roots[1].assetDomains, "UI"), IdA, "Play",
                 "/Engine/UI/Menu 0a000000-0000-0000-0000-000000000009", "label");
        const TextSyncResult result = SyncRoots(Span<const TextSyncRoot>(roots, 2));
        CHECK(result.errorCount == 2);
        CHECK(CountErrors(result, "is used by more than one asset") == 2);
        CHECK(result.changes.IsEmpty());
        CHECK(scratch.Read("Plugin/Loc/en/Assets/UI.json5").View() == "<missing>");
    }

    // 같은 에셋 안 같은 id의 다른 원문.
    {
        TextSyncRoot root = MakeRoot(scratch);
        TextSyncDomain& ui = AddDomainTo(root.assetDomains, "UI");
        AddAsset(ui, IdA, "Play", MenuAsset, "a");
        AddAsset(ui, IdA, "Start", MenuAsset, "b");
        const TextSyncResult result = SyncExpectingErrors(scratch, root);
        CHECK(CountErrors(result, "asset text '0e000000-0000-0000-0000-00000000000a' has "
                                  "different source texts in /Game/UI/Menu") == 2);
    }

    // 표준형이 아닌 키·0 id, 빈 원문, 서식 오류.
    {
        TextSyncRoot root = MakeRoot(scratch);
        TextSyncDomain& ui = AddDomainTo(root.assetDomains, "UI");
        AddAsset(ui, "0E000000-0000-0000-0000-00000000000A", "Upper", MenuAsset, "a");
        AddAsset(ui, "00000000-0000-0000-0000-000000000000", "Zero", MenuAsset, "b");
        AddAsset(ui, IdB, "", MenuAsset, "c");
        AddAsset(ui, IdC, "Broken {", MenuAsset, "d");
        const TextSyncResult result = SyncExpectingErrors(scratch, root);
        CHECK(CountErrors(result, "is not a non-zero text id in the standard form") == 2);
        CHECK(CountErrors(result, "(/Game/UI/Menu 0a000000-0000-0000-0000-000000000001 c) is "
                                  "empty") == 1);
        CHECK(CountErrors(result, "(/Game/UI/Menu 0a000000-0000-0000-0000-000000000001 d) has a "
                                  "format error") == 1);
        CHECK(result.errorCount == 4);
    }

    // MaxTextSourceBytes 초과는 Error이고 정확히 그 크기는 받는다(Check — 쓰지 않고 계획만).
    {
        Array<char> longBytes(TextAllocator());
        REQUIRE(longBytes.TryResize(MaxTextSourceBytes + 1));
        memset(longBytes.Data(), 'a', longBytes.Size());
        TextSyncRoot root = MakeRoot(scratch);
        AddAsset(AddDomainTo(root.assetDomains, "UI"), IdA,
                 StringView(longBytes.Data(), longBytes.Size()), MenuAsset, "a");
        const TextSyncResult result = SyncExpectingErrors(scratch, root);
        CHECK(CountErrors(result, "is longer than") == 1);

        TextSyncRoot exact = MakeRoot(scratch);
        AddAsset(AddDomainTo(exact.assetDomains, "UI"), IdA,
                 StringView(longBytes.Data(), MaxTextSourceBytes), MenuAsset, "a");
        const TextSyncResult accepted = SyncAssets(exact, Today, TextSyncMode::Check);
        CHECK(accepted.errorCount == 0);
        CHECK(!accepted.changes.IsEmpty());
    }

    // 같은 에셋이 두 폴더에 모이면 모으는 쪽의 잘못이라 Error다(하나로 고르지 않는다).
    {
        TextSyncRoot root = MakeRoot(scratch);
        AddAsset(AddDomainTo(root.assetDomains, "UI"), IdA, "Play", MenuAsset, "a");
        AddAsset(AddDomainTo(root.assetDomains, "Other"), IdA, "Play", MenuAsset, "b");
        const TextSyncResult result = SyncExpectingErrors(scratch, root);
        CHECK(CountErrors(result, "is collected in more than one content folder or root (2 "
                                  "uses") == 2);
        CHECK(result.errorCount == 2);
    }

    // 검사 순서: 처음 걸린 검사 하나만 낸다(키 → 에셋 → 폴더·루트 → 원문).
    {
        TextSyncRoot root = MakeRoot(scratch);
        TextSyncDomain& ui = AddDomainTo(root.assetDomains, "UI");
        AddAsset(ui, "BAD", "Play", MenuAsset, "a");
        AddAsset(ui, "BAD", "Start", HudAsset, "a", HudFile);
        AddAsset(ui, IdB, "Play", MenuAsset, "b");
        AddAsset(ui, IdB, "Start", HudAsset, "b", HudFile);
        const TextSyncResult result = SyncExpectingErrors(scratch, root);
        CHECK(CountErrors(result, "asset text id 'BAD' is not a non-zero text id") == 2);
        CHECK(CountErrors(result, "is used by more than one asset") == 2);
        CHECK(CountErrors(result, "has different source texts") == 0);
        CHECK(result.errorCount == 4);
    }

    // 코드 범위의 오류도 에셋 파일을 쓰지 않는다.
    {
        TextSyncRoot root = MakeRoot(scratch);
        AddCode(AddDomainTo(root.domains, "Game"), "bad key", "Start");
        AddAsset(AddDomainTo(root.assetDomains, "UI"), IdA, "Play", MenuAsset, "a");
        const TextSyncResult result = SyncExpectingErrors(scratch, root);
        CHECK(result.errorCount == 1);
    }
}

TEST(TextSyncAssets_FolderNamesFollowTheLogicalPathRules) {
    AssetScratch scratch;
    struct Case {
        StringView first;
        StringView second;
        StringView message;
    };

    const Case cases[] = {
        {"Bad Name", StringView(), "cannot be an asset translation file name"},
        {"_Other", StringView(), "cannot be an asset translation file name"},
        {"Retired", StringView(), "is reserved for a tool file"},
        {"waivers", StringView(), "is reserved for a tool file"},
        {"UI", "UI", "is listed twice"},
        {"UI", "ui", "differ only in letter case"},
        {"Ärger", "ärger", "differ only in letter case"},
        {"_Root", "_Root", "is listed twice"},
    };
    for (const Case& entry : cases) {
        TextSyncRoot root = MakeRoot(scratch);
        AddAsset(AddDomainTo(root.assetDomains, entry.first), IdA, "Play", MenuAsset, "a");
        if (!entry.second.IsEmpty()) {
            AddAsset(AddDomainTo(root.assetDomains, entry.second), IdB, "Quit", HudAsset, "a",
                     HudFile);
        }

        const TextSyncResult result = SyncAssets(root);
        CHECK(result.errorCount == 1);
        CHECK(CountErrors(result, entry.message) == 1);
        CHECK(result.changes.IsEmpty());
    }

    // 다른 비ASCII 이름·_Root·ASCII 이름은 함께 받는다. 규칙을 어긴 앞 이름은 다시 견주지 않는다.
    {
        TextSyncRoot invalid = MakeRoot(scratch);
        AddAsset(AddDomainTo(invalid.assetDomains, "Bad Name"), IdA, "Play", MenuAsset, "a");
        AddAsset(AddDomainTo(invalid.assetDomains, "bad Name"), IdB, "Quit", HudAsset, "a",
                 HudFile);
        const TextSyncResult result = SyncAssets(invalid);
        CHECK(result.errorCount == 2);
        CHECK(CountErrors(result, "cannot be an asset translation file name") == 2);
    }

    TextSyncRoot root = MakeRoot(scratch);
    AddAsset(AddDomainTo(root.assetDomains, "Ärger"), IdA, "Play", MenuAsset, "a");
    AddAsset(AddDomainTo(root.assetDomains, "Ölung"), IdB, "Quit", HudAsset, "a", HudFile);
    AddAsset(AddDomainTo(root.assetDomains, TextSyncAssetsRootDomain), IdC, "Hero", HeroAsset, "a");
    CHECK(SyncAssets(root).errorCount == 0);
}

TEST(TextSyncAssets_ContractViolationsAreInvalidArgument) {
    AssetScratch scratch;
    const auto expectInvalid = [](const TextSyncRoot& root, TextSyncMetadata metadata,
                                  TextSyncAssets assets) {
        TextSyncResult result;
        auto synced =
            SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&root, 1), Today,
                          result, TextSyncMode::Write, metadata, assets);
        CHECK(!synced);
        if (!synced) {
            CHECK(synced.Error() == ErrorCode::InvalidArgument);
        }
    };

    // Keep인데 에셋 문구가 있다.
    {
        TextSyncRoot root = MakeRoot(scratch);
        AddAsset(AddDomainTo(root.assetDomains, "UI"), IdA, "Play", MenuAsset, "a");
        expectInvalid(root, TextSyncMetadata::Keep, TextSyncAssets::Keep);
    }

    // 에셋 문구의 note·maxChars·context, 빈 asset·field.
    enum class Violation : uint8 {
        Note,
        MaxChars,
        Context,
        EmptyAsset,
        EmptyField
    };

    const Violation violations[] = {Violation::Note, Violation::MaxChars, Violation::Context,
                                    Violation::EmptyAsset, Violation::EmptyField};
    for (const Violation violation : violations) {
        TextSyncRoot root = MakeRoot(scratch);
        TextSyncDomain& ui = AddDomainTo(root.assetDomains, "UI");
        AddAsset(ui, IdA, "Play", MenuAsset, "a");
        TextSyncText& text = ui.texts[0];
        if (violation == Violation::Note) {
            CHECK(text.note.TryAssign("note"));
        } else if (violation == Violation::MaxChars) {
            text.maxChars = 4;
        } else if (violation == Violation::Context) {
            CHECK(text.context.TryAssign("context"));
        } else if (violation == Violation::EmptyAsset) {
            text.asset.Clear();
        } else {
            text.field.Clear();
        }

        expectInvalid(root, TextSyncMetadata::Keep, TextSyncAssets::Sync);
    }

    // 코드·메타데이터 문구의 asset·field.
    {
        TextSyncRoot root = MakeRoot(scratch);
        TextSyncDomain& game = AddDomainTo(root.domains, "Game");
        AddCode(game, "Game.Start", "Start");
        CHECK(game.texts[0].asset.TryAssign(MenuAsset));
        expectInvalid(root, TextSyncMetadata::Keep, TextSyncAssets::Sync);
    }

    {
        TextSyncRoot root = MakeRoot(scratch);
        TextSyncDomain& game = AddDomainTo(root.domains, "Game");
        AddCode(game, "Game.Start", "Start");
        CHECK(game.texts[0].field.TryAssign("a"));
        expectInvalid(root, TextSyncMetadata::Keep, TextSyncAssets::Sync);
    }

    const bool assetCases[] = {true, false};
    for (const bool asset : assetCases) {
        TextSyncRoot root = MakeRoot(scratch);
        TextSyncDomain& meta = AddDomainTo(root.metadataDomains, "Game");
        TextSyncText text;
        CHECK(text.key.TryAssign(IdA));
        CHECK(text.source.TryAssign("Name"));
        CHECK(text.context.TryAssign("Game::Type DisplayName"));
        CHECK((asset ? text.asset : text.field).TryAssign("a"));
        CHECK(meta.texts.TryPushBack(Move(text)));
        expectInvalid(root, TextSyncMetadata::Sync, TextSyncAssets::Sync);
    }

    CHECK(scratch.Read("Loc/en/Assets/UI.json5").View() == "<missing>");
}

TEST(TextSyncAssets_RenamedFolderLettersKeepTheFiles) {
    // 폴더 이름을 대소문자만 바꿔 다시 맞추면 남은 파일 지우기가 방금 쓴 파일을 지울 수 있다
    // (대소문자를 가리지 않는 파일 시스템) — Error이고 파일은 그대로다.
    struct Rename {
        StringView before;
        StringView after;
    };

    const Rename renames[] = {{"UI", "Ui"}, {"Ärger", "ärger"}};
    for (const Rename& rename : renames) {
        AssetScratch scratch;
        scratch.MakeFolder("Loc/de");
        TextSyncRoot first = MakeRoot(scratch);
        AddAsset(AddDomainTo(first.assetDomains, rename.before), IdA, "Play", MenuAsset, "a");
        CHECK(SyncAssets(first).errorCount == 0);
        String enPath(TextAllocator());
        CHECK(enPath.TryAssign("Loc/en/Assets/"));
        CHECK(enPath.TryAppend(rename.before));
        CHECK(enPath.TryAppend(".json5"));
        const String before = scratch.Read(enPath.View());
        CHECK(before.View() != "<missing>");

        TextSyncRoot second = MakeRoot(scratch);
        AddAsset(AddDomainTo(second.assetDomains, rename.after), IdA, "Play", MenuAsset, "a");
        const TextSyncResult result = SyncAssets(second);
        CHECK(result.errorCount == 2);
        CHECK(CountErrors(result, "differs from content folder") == 2);
        CHECK(result.changes.IsEmpty());
        CHECK(scratch.Read(enPath.View()).View() == before.View());
    }
}

// 메타데이터 문구 text를 domain에 더한다.
void AddMetadata(TextSyncDomain& domain, StringView key, StringView source) {
    TextSyncText text;
    CHECK(text.key.TryAssign(key));
    CHECK(text.source.TryAssign(source));
    CHECK(text.context.TryAssign("Game::Type DisplayName"));
    CHECK(domain.texts.TryPushBack(Move(text)));
}

TEST(TextSyncAssets_MetadataAndAssetsSyncTogetherApart) {
    // 메타데이터·에셋을 함께 Sync하면 범위마다 자기 폴더에만 쓴다.
    AssetScratch scratch;
    scratch.MakeFolder("Loc/ko");
    TextSyncRoot root = MakeRoot(scratch);
    AddMetadata(AddDomainTo(root.metadataDomains, "Game"), IdA, "Name");
    AddAsset(AddDomainTo(root.assetDomains, "UI"), IdB, "Play", MenuAsset, "a");
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&root, 1), Today,
                        result, TextSyncMode::Write, TextSyncMetadata::Sync, TextSyncAssets::Sync));
    CHECK(result.errorCount == 0);
    CHECK(result.changes.Size() == 4);
    CHECK(FindSummary(result, TextSyncScope::Metadata) != nullptr);
    CHECK(FindSummary(result, TextSyncScope::Assets) != nullptr);
    CHECK(scratch.Read("Loc/en/Meta/Game.json5").View().Contains("\"source\": \"Name\""));
    CHECK(!scratch.Read("Loc/en/Meta/Game.json5").View().Contains(IdB));
    CHECK(scratch.Read("Loc/en/Assets/UI.json5").View().Contains("\"source\": \"Play\""));
    CHECK(!scratch.Read("Loc/en/Assets/UI.json5").View().Contains(IdA));
    CHECK(scratch.Read("Loc/ko/Meta/Game.json5").View().Contains(IdA));
    CHECK(scratch.Read("Loc/ko/Assets/UI.json5").View().Contains(IdB));

    // 실행 중 catalog는 두 범위를 한 표에 넣으므로 메타데이터 문구와 같은 id의 에셋 문구는 모든
    // 자리 Error이고 아무 파일도 쓰지 않는다(다른 루트의 메타데이터여도, 원문이 같아도 —
    // 7.2절 "LZ5c3b1 구현 규칙").
    AssetScratch shared;
    TextSyncRoot both[2] = {MakeRoot(shared), MakeRoot(shared, "Game/Loc")};
    AddMetadata(AddDomainTo(both[0].metadataDomains, "Engine"), IdC, "Play");
    TextSyncDomain& ui = AddDomainTo(both[1].assetDomains, "UI");
    AddAsset(ui, IdC, "Play", MenuAsset, "a");
    AddAsset(ui, IdC, "Play", MenuAsset, "b");
    TextSyncResult collided;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(both, 2), Today,
                        collided, TextSyncMode::Write, TextSyncMetadata::Sync,
                        TextSyncAssets::Sync));
    CHECK(CountErrors(collided, "asset text id '0e000000-0000-0000-0000-00000000000c' of "
                                "/Game/UI/Menu") == 2);
    CHECK(CountErrors(collided, "is also a metadata text id; run text-fix-ids") == 2);
    CHECK(collided.errorCount == 2);
    CHECK(collided.changes.IsEmpty());
    CHECK(shared.Read("Loc/en/Meta/Engine.json5").View() == "<missing>");

    // 한 범위를 비우면 그 범위 파일만 지운다.
    TextSyncRoot assetsOnly = MakeRoot(scratch);
    AddAsset(AddDomainTo(assetsOnly.assetDomains, "UI"), IdB, "Play", MenuAsset, "a");
    TextSyncResult removed;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&assetsOnly, 1),
                        Today, removed, TextSyncMode::Write, TextSyncMetadata::Sync,
                        TextSyncAssets::Sync));
    CHECK(removed.errorCount == 0);
    CHECK(scratch.Read("Loc/en/Meta/Game.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/en/Assets/UI.json5").View() != "<missing>");
}

} // namespace text_sync_assets_tests_file
