#include <TestSupport/Test.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CultureTag.h>
#include <Localization/TextMemory.h>
#include <LocalizationTools/TextSync.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <TextCatalog/CatalogFiles.h>

// text-sync 동기화 핵심(Docs/Design/Localization 7.3절 "LZ3h 구현 규칙", 10.3절 "text-sync"): 원문
// 언어 파일 golden, 새 키·원문 바뀜·이름 변경·Retired·모듈 옮김, 오류면 쓰지 않음, 결정성, 실행 중
// 읽기와의 호환.
using namespace rocks;

namespace text_sync_tests_file {

namespace {

constexpr StringView Today = "2026-12-15";
constexpr StringView Later = "2026-12-20";

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다).
struct SyncScratch {
    SyncScratch() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-textsync-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        (void)platform::PhysicalFileSystem().MakeDirectory(root, length);
    }

    ~SyncScratch() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    String Path(StringView relative) const {
        String path(TextAllocator());
        CHECK(path.TryAssign(View()));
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

void AddText(TextSyncDomain& domain, StringView key, StringView source, StringView note = {},
             uint32 maxChars = 0) {
    TextSyncText text;
    CHECK(text.key.TryAssign(key));
    CHECK(text.source.TryAssign(source));
    CHECK(text.note.TryAssign(note));
    text.maxChars = maxChars;
    CHECK(text.file.TryAssign("Source/Module/Private/Code.cpp"));
    text.line = static_cast<uint32>(domain.texts.Size() + 1);
    text.column = 5;
    CHECK(domain.texts.TryPushBack(Move(text)));
}

TextSyncDomain& AddDomain(TextSyncRoot& root, StringView name) {
    TextSyncDomain domain;
    CHECK(domain.name.TryAssign(name));
    CHECK(root.domains.TryPushBack(Move(domain)));
    return root.domains[root.domains.Size() - 1];
}

TextSyncRoot MakeRoot(const SyncScratch& scratch, StringView folder) {
    TextSyncRoot root;
    CHECK(root.localizationFolder.TryAssign(scratch.Path(folder).View()));
    return root;
}

TextSyncResult Sync(const TextSyncRoot& root, StringView date = Today) {
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&root, 1), date,
                        result));
    CHECK(result.errorCount == 0);
    return result;
}

} // namespace

TEST(TextSync_WritesSourceFileAndNewEntriesDeterministically) {
    SyncScratch scratch;
    scratch.MakeFolder("Loc/ko");
    TextSyncRoot root = MakeRoot(scratch, "Loc");
    TextSyncDomain& tools = AddDomain(root, "ToolElements");
    AddText(tools, "A.Pick", "{Gender, select, female {She} other {They}} left");
    AddText(tools, "A.Copy", "Copy");
    AddText(tools, "A.Delete", "Delete {Count, plural, one {# asset} other {# assets}}?",
            "Asks before deleting.", 40);
    AddText(tools, "A.Name", "Hello {Name} \"quoted\"");
    AddText(tools, "A.Copy", "Copy");

    const TextSyncResult first = Sync(root);
    CHECK(first.changes.Size() == 2);
    CHECK(first.cultures.Size() == 1);
    if (first.cultures.Size() == 1) {
        CHECK(first.cultures[0].culture.View() == "ko");
        CHECK(first.cultures[0].added == 4);
    }

    CHECK(scratch.Read("Loc/en/ToolElements.json5").View() ==
          "// Generated by RocksCommandlet text-sync. Do not edit: change the Loc calls in code "
          "and run text-sync.\n"
          "{\n"
          "  \"format\": 1,\n"
          "  \"culture\": \"en\",\n"
          "  \"domain\": \"ToolElements\",\n"
          "  \"texts\": {\n"
          "    \"A.Copy\": {\n"
          "      \"source\": \"Copy\"\n"
          "    },\n"
          "    \"A.Delete\": {\n"
          "      \"source\": \"Delete {Count, plural, one {# asset} other {# assets}}?\",\n"
          "      \"note\": \"Asks before deleting.\",\n"
          "      \"args\": {\n"
          "        \"Count\": \"number\"\n"
          "      },\n"
          "      \"maxChars\": 40\n"
          "    },\n"
          "    \"A.Name\": {\n"
          "      \"source\": \"Hello {Name} \\\"quoted\\\"\"\n"
          "    },\n"
          "    \"A.Pick\": {\n"
          "      \"source\": \"{Gender, select, female {She} other {They}} left\",\n"
          "      \"args\": {\n"
          "        \"Gender\": \"text\"\n"
          "      }\n"
          "    }\n"
          "  }\n"
          "}\n");
    CHECK(scratch.Read("Loc/ko/ToolElements.json5").View() == "{\n"
                                                              "  \"format\": 1,\n"
                                                              "  \"culture\": \"ko\",\n"
                                                              "  \"domain\": \"ToolElements\",\n"
                                                              "  \"texts\": {\n"
                                                              "    \"A.Copy\": {\n"
                                                              "      \"state\": \"new\"\n"
                                                              "    },\n"
                                                              "    \"A.Delete\": {\n"
                                                              "      \"state\": \"new\"\n"
                                                              "    },\n"
                                                              "    \"A.Name\": {\n"
                                                              "      \"state\": \"new\"\n"
                                                              "    },\n"
                                                              "    \"A.Pick\": {\n"
                                                              "      \"state\": \"new\"\n"
                                                              "    }\n"
                                                              "  }\n"
                                                              "}\n");

    // 같은 입력은 아무 파일도 바꾸지 않는다.
    const TextSyncResult second = Sync(root);
    CHECK(second.changes.IsEmpty());

    // 실행 중 읽기가 생성 파일을 진단 없이 받는다.
    const StringView roots[] = {root.localizationFolder.View()};
    auto read = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                   CultureTag::Parse("ko").Value(), TextCatalogReadMode::Accepted);
    CHECK(read);
    if (read) {
        CHECK(read.Value().diagnostics.IsEmpty());
        CHECK(read.Value().errorCount == 0);
    }
}

// 백분율 자리는 숫자, date·time 자리는 날짜 선언이다(형식 없는 자리는 선언하지 않는다).
TEST(TextSync_DeclaresPercentAndDateArguments) {
    SyncScratch scratch;
    TextSyncRoot root = MakeRoot(scratch, "Loc");
    TextSyncDomain& tools = AddDomain(root, "ToolElements");
    AddText(tools, "A.Ratio", "{Ratio, number, percent}");
    AddText(tools, "A.Saved", "{Name}: {When, date} {When, time, short}");
    Sync(root);
    const String written = scratch.Read("Loc/en/ToolElements.json5");
    CHECK(written.View().Contains("\"args\": {\n        \"Ratio\": \"number\"\n      }"));
    CHECK(written.View().Contains("\"args\": {\n        \"When\": \"date\"\n      }"));
    CHECK(Sync(root).changes.IsEmpty());
}

TEST(TextSync_ChangedSourceNeedsReviewAndKeepsFields) {
    SyncScratch scratch;
    scratch.Write(
        "Loc/ko/Shell.json5",
        "// hand comment\n"
        "{ format: 1, culture: 'ko', domain: 'Shell', texts: {\n"
        "  'Shell.Copy': { text: '복사', translatedFrom: 'Copy', state: 'translated',"
        " accepted: '9c2e41f0', memo: 12.50 },\n"
        "  'Shell.Same': { text: '같음', translatedFrom: 'Same', state: 'reviewed' },\n"
        "  'Shell.Flagged': { text: '표시', translatedFrom: 'Old', state: 'needs-review' },\n"
        "}}\n");
    TextSyncRoot root = MakeRoot(scratch, "Loc");
    TextSyncDomain& shell = AddDomain(root, "Shell");
    AddText(shell, "Shell.Copy", "Copy all");
    AddText(shell, "Shell.Same", "Same");
    AddText(shell, "Shell.Flagged", "New");

    const TextSyncResult result = Sync(root);
    CHECK(result.cultures.Size() == 1);
    if (result.cultures.Size() == 1) {
        CHECK(result.cultures[0].needsReview == 1);
        CHECK(result.cultures[0].added == 0);
    }

    CHECK(scratch.Read("Loc/ko/Shell.json5").View() == "{\n"
                                                       "  \"format\": 1,\n"
                                                       "  \"culture\": \"ko\",\n"
                                                       "  \"domain\": \"Shell\",\n"
                                                       "  \"texts\": {\n"
                                                       "    \"Shell.Copy\": {\n"
                                                       "      \"text\": \"복사\",\n"
                                                       "      \"translatedFrom\": \"Copy\",\n"
                                                       "      \"state\": \"needs-review\",\n"
                                                       "      \"accepted\": \"9c2e41f0\",\n"
                                                       "      \"memo\": 12.50\n"
                                                       "    },\n"
                                                       "    \"Shell.Flagged\": {\n"
                                                       "      \"text\": \"표시\",\n"
                                                       "      \"translatedFrom\": \"Old\",\n"
                                                       "      \"state\": \"needs-review\"\n"
                                                       "    },\n"
                                                       "    \"Shell.Same\": {\n"
                                                       "      \"text\": \"같음\",\n"
                                                       "      \"translatedFrom\": \"Same\",\n"
                                                       "      \"state\": \"reviewed\"\n"
                                                       "    }\n"
                                                       "  }\n"
                                                       "}\n");
}

TEST(TextSync_OneToOneRenameMovesTheTranslation) {
    SyncScratch scratch;
    TextSyncRoot before = MakeRoot(scratch, "Loc");
    TextSyncDomain& old = AddDomain(before, "Menu");
    AddText(old, "Menu.Open", "Open");
    AddText(old, "Menu.SaveA", "Save");
    AddText(old, "Menu.SaveB", "Save");
    scratch.MakeFolder("Loc/ja");
    (void)Sync(before);
    scratch.Write("Loc/ja/Menu.json5",
                  "{format: 1, culture: 'ja', domain: 'Menu', texts: {\n"
                  "  'Menu.Open': {text: '開く', translatedFrom: 'Open', state: 'translated'},\n"
                  "  'Menu.SaveA': {text: '保存A', translatedFrom: 'Save', state: 'translated'},\n"
                  "  'Menu.SaveB': {text: '保存B', translatedFrom: 'Save', state: 'translated'},\n"
                  "}}");

    // Open은 1:1 이름 변경, Save 둘은 다:다라 옮기지 않는다.
    TextSyncRoot after = MakeRoot(scratch, "Loc");
    TextSyncDomain& renamed = AddDomain(after, "Menu");
    AddText(renamed, "Menu.OpenFile", "Open");
    AddText(renamed, "Menu.SaveC", "Save");
    AddText(renamed, "Menu.SaveD", "Save");
    const TextSyncResult result = Sync(after);
    CHECK(result.cultures.Size() == 1);
    if (result.cultures.Size() == 1) {
        CHECK(result.cultures[0].renamed == 1);
        CHECK(result.cultures[0].retired == 2);
        CHECK(result.cultures[0].added == 2);
        CHECK(result.cultures[0].revived == 0);
    }

    CHECK(scratch.Read("Loc/ja/Menu.json5").View() == "{\n"
                                                      "  \"format\": 1,\n"
                                                      "  \"culture\": \"ja\",\n"
                                                      "  \"domain\": \"Menu\",\n"
                                                      "  \"texts\": {\n"
                                                      "    \"Menu.OpenFile\": {\n"
                                                      "      \"text\": \"開く\",\n"
                                                      "      \"translatedFrom\": \"Open\",\n"
                                                      "      \"state\": \"needs-review\"\n"
                                                      "    },\n"
                                                      "    \"Menu.SaveC\": {\n"
                                                      "      \"state\": \"new\"\n"
                                                      "    },\n"
                                                      "    \"Menu.SaveD\": {\n"
                                                      "      \"state\": \"new\"\n"
                                                      "    }\n"
                                                      "  }\n"
                                                      "}\n");
    CHECK(scratch.Read("Loc/ja/Retired.json5").View() == "{\n"
                                                         "  \"format\": 1,\n"
                                                         "  \"culture\": \"ja\",\n"
                                                         "  \"retired\": {\n"
                                                         "    \"Menu.SaveA\": {\n"
                                                         "      \"source\": \"Save\",\n"
                                                         "      \"date\": \"2026-12-15\",\n"
                                                         "      \"text\": \"保存A\",\n"
                                                         "      \"translatedFrom\": \"Save\",\n"
                                                         "      \"state\": \"translated\"\n"
                                                         "    },\n"
                                                         "    \"Menu.SaveB\": {\n"
                                                         "      \"source\": \"Save\",\n"
                                                         "      \"date\": \"2026-12-15\",\n"
                                                         "      \"text\": \"保存B\",\n"
                                                         "      \"translatedFrom\": \"Save\",\n"
                                                         "      \"state\": \"translated\"\n"
                                                         "    }\n"
                                                         "  }\n"
                                                         "}\n");

    // 두 번째 실행은 아무것도 바꾸지 않는다(Retired·이름 변경 뒤에도).
    CHECK(Sync(after).changes.IsEmpty());
}

TEST(TextSync_RetiresAndRevivesAUniqueSource) {
    SyncScratch scratch;
    TextSyncRoot first = MakeRoot(scratch, "Loc");
    TextSyncDomain& hud = AddDomain(first, "Hud");
    AddText(hud, "Hud.Gone", "Game over");
    AddText(hud, "Hud.Stay", "Stay");
    scratch.MakeFolder("Loc/de");
    (void)Sync(first);
    scratch.Write("Loc/de/Hud.json5",
                  "{format: 1, culture: 'de', domain: 'Hud', texts: {"
                  "'Hud.Gone': {text: 'Spiel vorbei', translatedFrom: 'Game over', state: "
                  "'reviewed', accepted: '01234567'}, 'Hud.Stay': {state: 'new'}}}");

    // 키를 지우면 번역이 Retired로 간다(다른 원문의 새 키와는 짝이 아니다).
    TextSyncRoot second = MakeRoot(scratch, "Loc");
    TextSyncDomain& stay = AddDomain(second, "Hud");
    AddText(stay, "Hud.Stay", "Stay");
    const TextSyncResult removed = Sync(second);
    CHECK(removed.cultures.Size() == 1);
    if (removed.cultures.Size() == 1) {
        CHECK(removed.cultures[0].retired == 1);
    }

    CHECK(scratch.Read("Loc/de/Retired.json5").View().Contains("\"date\": \"2026-12-15\""));
    CHECK(Sync(second).changes.IsEmpty());

    // 같은 원문의 키가 나중에 생기면 되살린다(needs-review, Retired 파일은 비어 지운다).
    TextSyncRoot third = MakeRoot(scratch, "Loc");
    TextSyncDomain& back = AddDomain(third, "Hud");
    AddText(back, "Hud.Stay", "Stay");
    AddText(back, "Hud.Ended", "Game over");
    const TextSyncResult revived = Sync(third, Later);
    CHECK(revived.cultures.Size() == 1);
    if (revived.cultures.Size() == 1) {
        CHECK(revived.cultures[0].revived == 1);
        CHECK(revived.cultures[0].added == 0);
    }

    CHECK(scratch.Read("Loc/de/Retired.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/de/Hud.json5").View() == "{\n"
                                                     "  \"format\": 1,\n"
                                                     "  \"culture\": \"de\",\n"
                                                     "  \"domain\": \"Hud\",\n"
                                                     "  \"texts\": {\n"
                                                     "    \"Hud.Ended\": {\n"
                                                     "      \"text\": \"Spiel vorbei\",\n"
                                                     "      \"translatedFrom\": \"Game over\",\n"
                                                     "      \"state\": \"needs-review\",\n"
                                                     "      \"accepted\": \"01234567\"\n"
                                                     "    },\n"
                                                     "    \"Hud.Stay\": {\n"
                                                     "      \"state\": \"new\"\n"
                                                     "    }\n"
                                                     "  }\n"
                                                     "}\n");
    CHECK(Sync(third, Later).changes.IsEmpty());
}

TEST(TextSync_RevivalNeedsOneRetiredEntryAndOneNewKey) {
    SyncScratch scratch;
    scratch.MakeFolder("Loc/de");
    TextSyncRoot first = MakeRoot(scratch, "Loc");
    AddText(AddDomain(first, "Hud"), "Old.K", "Single");
    (void)Sync(first);
    const StringView retired = "// hand-kept\n"
                               "{format: 1, culture: 'de', retired: {\n"
                               "  'X.1': {source: 'Twice', date: '2026-01-01', text: 'a'},\n"
                               "  'X.2': {source: 'Twice', date: '2026-01-01', text: 'b'},\n"
                               "  'X.3': {source: 'Once', date: '2026-01-01', text: 'c'},\n"
                               "  'X.4': {source: 'Single', date: '2026-01-01', text: 'd'},\n"
                               "}}\n";
    scratch.Write("Loc/de/Retired.json5", retired);

    // Twice는 Retired 후보가 둘, Once는 새 키가 둘, Single은 옛 en에 있던 키라 되살리지 않는다.
    TextSyncRoot second = MakeRoot(scratch, "Loc");
    TextSyncDomain& hud = AddDomain(second, "Hud");
    AddText(hud, "Old.K", "Single");
    AddText(hud, "N.A", "Twice");
    AddText(hud, "N.B", "Once");
    AddText(hud, "N.C", "Once");
    const TextSyncResult result = Sync(second);
    CHECK(result.cultures.Size() == 1);
    if (result.cultures.Size() == 1) {
        CHECK(result.cultures[0].revived == 0);
        CHECK(result.cultures[0].added == 3);
    }

    // 항목이 그대로인 Retired 파일은 다시 쓰지 않는다(손으로 쓴 주석이 남는다).
    CHECK(scratch.Read("Loc/de/Retired.json5").View() == retired);
    CHECK(result.changes.Size() == 2);
}

TEST(TextSync_RenameNeedsOneToOneAndKeepsUntranslatedNew) {
    SyncScratch scratch;
    scratch.MakeFolder("Loc/ja");
    TextSyncRoot before = MakeRoot(scratch, "Loc");
    TextSyncDomain& old = AddDomain(before, "Menu");
    AddText(old, "A.Solo", "Solo");
    AddText(old, "B.X", "Dup");
    AddText(old, "B.Y", "Dup");
    AddText(old, "C.Old", "Plain");
    (void)Sync(before);
    scratch.Write("Loc/ja/Menu.json5",
                  "{format: 1, culture: 'ja', domain: 'Menu', texts: {\n"
                  "  'A.Solo': {text: 'solo', translatedFrom: 'Solo', state: 'translated'},\n"
                  "  'B.X': {text: 'x', translatedFrom: 'Dup', state: 'translated'},\n"
                  "  'B.Y': {text: 'y', translatedFrom: 'Dup', state: 'translated'},\n"
                  "  'C.Old': {state: 'new', memo: 1},\n"
                  "}}");

    // 1:다(Solo)·다:1(Dup)은 짝이 아니다. 번역 없는 1:1 짝은 state new로 옮긴다.
    TextSyncRoot after = MakeRoot(scratch, "Loc");
    TextSyncDomain& menu = AddDomain(after, "Menu");
    AddText(menu, "A.SoloOne", "Solo");
    AddText(menu, "A.SoloTwo", "Solo");
    AddText(menu, "B.Z", "Dup");
    AddText(menu, "C.New", "Plain");
    const TextSyncResult result = Sync(after);
    CHECK(result.cultures.Size() == 1);
    if (result.cultures.Size() == 1) {
        CHECK(result.cultures[0].renamed == 1);
        CHECK(result.cultures[0].retired == 3);
        CHECK(result.cultures[0].added == 3);
    }

    CHECK(scratch.Read("Loc/ja/Menu.json5")
              .View()
              .Contains("    \"C.New\": {\n      \"state\": \"new\",\n      \"memo\": 1\n    }"));
    CHECK(Sync(after).changes.IsEmpty());
}

TEST(TextSync_RetiredKeepsFieldsAndRenewsAKeyRetiredAgain) {
    SyncScratch scratch;
    scratch.MakeFolder("Loc/fr");
    TextSyncRoot first = MakeRoot(scratch, "Loc");
    TextSyncDomain& hud = AddDomain(first, "Hud");
    AddText(hud, "H.Keep", "Keep");
    AddText(hud, "H.Gone", "Gone");
    AddText(hud, "H.Blank", "Blank");
    (void)Sync(first);
    scratch.Write("Loc/fr/Retired.json5",
                  "{format: 1, culture: 'fr', retired: {\n"
                  "  'H.Gone': {source: 'Gone', date: '2026-01-01', text: 'Vieux'},\n"
                  "  'H.Other': {weight: 1.50, text: 'Autre', date: '2026-01-02', source: "
                  "'Other', flag: true},\n"
                  "}}");
    scratch.Write("Loc/fr/Hud.json5",
                  "{format: 1, culture: 'fr', domain: 'Hud', texts: {\n"
                  "  'H.Keep': {state: 'new'},\n"
                  "  'H.Gone': {text: 'Parti', translatedFrom: 'Gone', state: 'translated'},\n"
                  "  'H.Blank': {state: 'new'},\n"
                  "}}");

    // H.Gone은 다시 없어져 새 날짜로 바뀌고, H.Other는 필드·숫자 표기를 지키고, 번역 없는 H.Blank는
    // 버린다.
    TextSyncRoot second = MakeRoot(scratch, "Loc");
    AddText(AddDomain(second, "Hud"), "H.Keep", "Keep");
    const TextSyncResult result = Sync(second, Later);
    CHECK(result.cultures.Size() == 1);
    if (result.cultures.Size() == 1) {
        CHECK(result.cultures[0].retired == 1);
        CHECK(result.cultures[0].dropped == 1);
    }

    CHECK(scratch.Read("Loc/fr/Retired.json5").View() == "{\n"
                                                         "  \"format\": 1,\n"
                                                         "  \"culture\": \"fr\",\n"
                                                         "  \"retired\": {\n"
                                                         "    \"H.Gone\": {\n"
                                                         "      \"source\": \"Gone\",\n"
                                                         "      \"date\": \"2026-12-20\",\n"
                                                         "      \"text\": \"Parti\",\n"
                                                         "      \"translatedFrom\": \"Gone\",\n"
                                                         "      \"state\": \"translated\"\n"
                                                         "    },\n"
                                                         "    \"H.Other\": {\n"
                                                         "      \"source\": \"Other\",\n"
                                                         "      \"date\": \"2026-01-02\",\n"
                                                         "      \"text\": \"Autre\",\n"
                                                         "      \"flag\": true,\n"
                                                         "      \"weight\": 1.50\n"
                                                         "    }\n"
                                                         "  }\n"
                                                         "}\n");
    CHECK(Sync(second, Later).changes.IsEmpty());
}

TEST(TextSync_UnchangedHandEditedFilesAreLeftAsTheyAre) {
    SyncScratch scratch;
    TextSyncRoot root = MakeRoot(scratch, "Loc");
    AddText(AddDomain(root, "Shell"), "S.A", "A");
    (void)Sync(root);

    // 머리의 culture는 정규화해 비교한다('KO').
    const StringView hand = "// keep me\n"
                            "{format: 1, culture: 'KO', domain: 'Shell', texts: {\n"
                            "  'S.A': {state: 'reviewed', text: 'ei', translatedFrom: 'A'}, // ok\n"
                            "}}\n";
    scratch.Write("Loc/ko/Shell.json5", hand);
    const TextSyncResult result = Sync(root);
    CHECK(result.changes.IsEmpty());
    CHECK(scratch.Read("Loc/ko/Shell.json5").View() == hand);
}

TEST(TextSync_RetiredEntryWithoutSourceGetsAnEmptySource) {
    SyncScratch scratch;
    scratch.MakeFolder("Loc/ko");
    TextSyncRoot root = MakeRoot(scratch, "Loc");
    AddText(AddDomain(root, "Shell"), "S.A", "A");
    (void)Sync(root);
    scratch.Write("Loc/ko/Shell.json5", "{format: 1, culture: 'ko', domain: 'Shell', texts: {"
                                        "'S.A': {state: 'new'}, 'S.Hand': {text: 'hand'}}}");

    // en에도 translatedFrom에도 원문이 없으면 빈 source다 — 다음 실행이 읽을 수 있다.
    const TextSyncResult result = Sync(root);
    CHECK(result.cultures.Size() == 1);
    if (result.cultures.Size() == 1) {
        CHECK(result.cultures[0].retired == 1);
    }

    CHECK(scratch.Read("Loc/ko/Retired.json5")
              .View()
              .Contains("\"S.Hand\": {\n      \"source\": \"\",\n      \"date\""));
    CHECK(Sync(root).changes.IsEmpty());
}

TEST(TextSync_TranslationsOfAnotherRootsKeysStay) {
    SyncScratch scratch;
    TextSyncRoot roots[2] = {MakeRoot(scratch, "Engine"), MakeRoot(scratch, "LangPack")};
    AddText(AddDomain(roots[0], "UiFramework"), "Common.Ok", "OK");
    scratch.Write("LangPack/ja/EngineJa.json5",
                  "{format: 1, culture: 'ja', domain: 'EngineJa', texts: {"
                  "'Common.Ok': {text: 'ok', translatedFrom: 'Old OK', state: 'translated'}, "
                  "'Gone.Key': {text: 'gone', translatedFrom: 'Gone'}}}");
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(roots), Today,
                        result));
    CHECK(result.errorCount == 0);
    CHECK(result.cultures.Size() == 1);
    if (result.cultures.Size() == 1) {
        CHECK(result.cultures[0].needsReview == 1);
        CHECK(result.cultures[0].retired == 1);
    }

    const String kept = scratch.Read("LangPack/ja/EngineJa.json5");
    CHECK(kept.View().Contains("\"state\": \"needs-review\""));
    CHECK(!kept.View().Contains("Gone.Key"));
    CHECK(scratch.Read("LangPack/ja/Retired.json5").View().Contains("Gone.Key"));
}

TEST(TextSync_InvalidSourcesAndModuleNamesAreErrors) {
    SyncScratch scratch;
    TextSyncRoot root = MakeRoot(scratch, "Loc");
    AddText(AddDomain(root, "Bad/Name"), "B.Key", "x");
    AddText(AddDomain(root, "Shell"), "S.Format", "{Unclosed");
    AddText(AddDomain(root, "Hud"), "bad key", "x");
    AddText(AddDomain(root, "hud"), "H.Key", "x");
    AddText(AddDomain(root, "retired"), "R.Key", "x");
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&root, 1), Today,
                        result));
    CHECK(result.errorCount == 5);
    CHECK(scratch.Read("Loc/en/Shell.json5").View() == "<missing>");
    usize formatErrors = 0;
    for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
        formatErrors +=
            diagnostic.message.View().StartsWith("the source text of 'S.Format' has a format error",
                                                 StringComparison::CaseSensitive)
                ? 1
                : 0;
    }

    CHECK(formatErrors == 1);
}

TEST(TextSync_CaseOnlyModuleRenameIsAnError) {
    SyncScratch scratch;
    TextSyncRoot first = MakeRoot(scratch, "Loc");
    AddText(AddDomain(first, "Uiframework"), "U.A", "A");
    (void)Sync(first);
    const String before = scratch.Read("Loc/en/Uiframework.json5");

    TextSyncRoot second = MakeRoot(scratch, "Loc");
    AddText(AddDomain(second, "UiFramework"), "U.A", "A");
    AddText(AddDomain(second, "Other"), "O.A", "Other");
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&second, 1), Today,
                        result));
    CHECK(result.errorCount == 1);
    CHECK(result.changes.IsEmpty());
    CHECK(scratch.Read("Loc/en/Uiframework.json5").View() == before.View());
}

TEST(TextSync_ErrorsInOneRootWriteNothingAnywhere) {
    SyncScratch scratch;
    TextSyncRoot roots[2] = {MakeRoot(scratch, "Engine"), MakeRoot(scratch, "Project")};
    AddText(AddDomain(roots[0], "UiFramework"), "Common.Ok", "OK");
    AddText(AddDomain(roots[1], "Game"), "G.T", "T");
    const auto run = [&roots]() {
        TextSyncResult result;
        CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(roots), Today,
                            result));
        return result;
    };

    // Retired 머리 위반(domain 필드).
    scratch.Write("Project/ko/Retired.json5",
                  "{format: 1, culture: 'ko', domain: 'Game', retired: {}}");
    CHECK(run().errorCount == 1);
    CHECK(scratch.Read("Engine/en/UiFramework.json5").View() == "<missing>");

    // 다시 쓸 수 없는 값(NaN).
    scratch.Write("Project/ko/Retired.json5", "{format: 1, culture: 'ko', retired: {}}");
    scratch.Write("Project/ko/Game.json5", "{format: 1, culture: 'ko', domain: 'Game', texts: {"
                                           "'G.T': {text: 't', score: NaN}}}");
    CHECK(run().errorCount == 1);

    // 대소문자만 다른 예약 파일 이름.
    scratch.Write("Project/ko/Game.json5",
                  "{format: 1, culture: 'ko', domain: 'Game', texts: {'G.T': {state: 'new'}}}");
    scratch.Write("Project/ko/waivers.json5", "{}");
    CHECK(run().errorCount == 1);
    CHECK(scratch.Read("Engine/en/UiFramework.json5").View() == "<missing>");

    // 빈 Localization 폴더 경로와 달력에 없는 날짜는 InvalidArgument다.
    TextSyncRoot empty;
    TextSyncResult rejected;
    auto noFolder = SyncTextFiles(platform::PhysicalFileSystem(),
                                  Span<const TextSyncRoot>(&empty, 1), Today, rejected);
    CHECK(!noFolder);
    CHECK(noFolder.Error() == ErrorCode::InvalidArgument);
    auto badDay = SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(roots),
                                "2026-02-29", rejected);
    CHECK(!badDay);
    auto leapDay = SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(roots),
                                 "2028-02-29", rejected);
    CHECK(leapDay);
}

TEST(TextSync_KeyMovedToAnotherModuleFollowsInLanguageFiles) {
    SyncScratch scratch;
    TextSyncRoot first = MakeRoot(scratch, "Loc");
    AddText(AddDomain(first, "OldModule"), "Common.Ok", "OK");
    scratch.MakeFolder("Loc/fr");
    (void)Sync(first);
    scratch.Write("Loc/fr/OldModule.json5",
                  "{format: 1, culture: 'fr', domain: 'OldModule', texts: {"
                  "'Common.Ok': {text: 'OK', translatedFrom: 'OK', state: 'reviewed'}}}");

    TextSyncRoot second = MakeRoot(scratch, "Loc");
    AddText(AddDomain(second, "NewModule"), "Common.Ok", "OK");
    const TextSyncResult result = Sync(second);
    CHECK(scratch.Read("Loc/en/OldModule.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/fr/OldModule.json5").View() == "<missing>");
    CHECK(scratch.Read("Loc/fr/NewModule.json5").View().Contains("\"state\": \"reviewed\""));
    usize removed = 0;
    for (const TextSyncChange& change : result.changes) {
        removed += change.kind == TextSyncChangeKind::Removed ? 1 : 0;
    }

    CHECK(removed == 2);
}

// 도구 domain의 파일 머리에만 use가 있고, 같은 키는 이름이 뒤인 게임 domain이 갖는다. 언어 항목은
// 게임 domain 파일로 따라간다(LZ5b2b).
TEST(TextSync_GameModulesOwnKeysSharedWithTools) {
    SyncScratch scratch;
    TextSyncRoot first = MakeRoot(scratch, "Loc");
    TextSyncDomain& onlyTool = AddDomain(first, "AEditor");
    onlyTool.use = TextDomainUse::Tools;
    AddText(onlyTool, "Common.Ok", "OK");
    AddText(onlyTool, "Editor.Title", "Editor");
    scratch.MakeFolder("Loc/fr");
    (void)Sync(first);
    CHECK(scratch.Read("Loc/en/AEditor.json5")
              .View()
              .Contains("\"domain\": \"AEditor\",\n  \"use\": \"tools\",\n  \"texts\": {"));
    CHECK(!scratch.Read("Loc/fr/AEditor.json5").View().Contains("\"use\""));
    scratch.Write("Loc/fr/AEditor.json5",
                  "{format: 1, culture: 'fr', domain: 'AEditor', texts: {"
                  "'Common.Ok': {text: 'Bien', translatedFrom: 'OK', state: 'reviewed'}}}");

    TextSyncRoot second = MakeRoot(scratch, "Loc");
    TextSyncDomain& tool = AddDomain(second, "AEditor");
    tool.use = TextDomainUse::Tools;
    AddText(tool, "Common.Ok", "OK");
    AddText(tool, "Editor.Title", "Editor");
    AddText(AddDomain(second, "ZRuntime"), "Common.Ok", "OK");
    const TextSyncResult result = Sync(second);
    CHECK(result.errorCount == 0);
    const String game = scratch.Read("Loc/en/ZRuntime.json5");
    CHECK(game.View().Contains("Common.Ok"));
    CHECK(!game.View().Contains("\"use\""));
    CHECK(!scratch.Read("Loc/en/AEditor.json5").View().Contains("Common.Ok"));
    CHECK(scratch.Read("Loc/fr/ZRuntime.json5").View().Contains("\"text\": \"Bien\""));
}

// 앞 루트의 도구 키를 뒤 루트의 게임 모듈이 쓰면 그 자리 오류이고, 뒤 루트의 도구 모듈이 쓰면
// 오류가 아니다. 메타데이터·에셋 domain에는 쓰임이 없다(LZ5b2b).
TEST(TextSync_GameModuleCannotUseAnEarlierRootsToolKey) {
    SyncScratch scratch;
    TextSyncRoot roots[2] = {MakeRoot(scratch, "Engine"), MakeRoot(scratch, "Project")};
    TextSyncDomain& editor = AddDomain(roots[0], "Inspector");
    editor.use = TextDomainUse::Tools;
    AddText(editor, "Inspector.None", "None");
    TextSyncDomain& projectEditor = AddDomain(roots[1], "GameEditor");
    projectEditor.use = TextDomainUse::Tools;
    AddText(projectEditor, "Inspector.None", "None");
    TextSyncResult allowed;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(roots), Today,
                        allowed));
    CHECK(allowed.errorCount == 0);

    AddText(AddDomain(roots[1], "Game"), "Inspector.None", "None");
    TextSyncResult rejected;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(roots), Today,
                        rejected));
    REQUIRE(rejected.errorCount == 1);
    CHECK(rejected.changes.IsEmpty());
    CHECK(rejected.diagnostics[0].line == 1);
    CHECK(rejected.diagnostics[0].message.View() ==
          "text key 'Inspector.None' belongs to a tool module of an earlier root, so a cooked game "
          "would not have its translation; use a key of this module");

    TextSyncRoot scoped = MakeRoot(scratch, "Scoped");
    TextSyncDomain metadata;
    CHECK(metadata.name.TryAssign("Alpha"));
    metadata.use = TextDomainUse::Tools;
    CHECK(scoped.metadataDomains.TryPushBack(Move(metadata)));
    TextSyncResult contract;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&scoped, 1), Today,
                        contract, TextSyncMode::Write, TextSyncMetadata::Sync)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(scoped.metadataDomains.TryRemoveAt(0));
    TextSyncDomain asset;
    CHECK(asset.name.TryAssign("Heroes"));
    asset.use = TextDomainUse::Tools;
    CHECK(scoped.assetDomains.TryPushBack(Move(asset)));
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&scoped, 1), Today,
                        contract, TextSyncMode::Write, TextSyncMetadata::Keep, TextSyncAssets::Sync)
              .Error() == ErrorCode::InvalidArgument);
}

TEST(TextSync_ConflictingSourcesWriteNothing) {
    SyncScratch scratch;
    TextSyncRoot root = MakeRoot(scratch, "Loc");
    AddText(AddDomain(root, "A"), "Same.Key", "One");
    AddText(AddDomain(root, "B"), "Same.Key", "Two");
    AddText(AddDomain(root, "Retired"), "Other.Key", "Fine");
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&root, 1), Today,
                        result));
    CHECK(result.errorCount == 3);
    CHECK(result.changes.IsEmpty());
    CHECK(scratch.Read("Loc/en/A.json5").View() == "<missing>");
    usize conflicts = 0;
    for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
        conflicts += diagnostic.message.View().StartsWith("text key 'Same.Key'") ? 1 : 0;
    }

    CHECK(conflicts == 2);

    TextSyncResult badDate;
    auto rejected = SyncTextFiles(platform::PhysicalFileSystem(),
                                  Span<const TextSyncRoot>(&root, 1), "2026-1-15", badDate);
    CHECK(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
}

TEST(TextSync_FirstRootOwnsASharedKey) {
    SyncScratch scratch;
    TextSyncRoot roots[2] = {MakeRoot(scratch, "Engine"), MakeRoot(scratch, "Project")};
    AddText(AddDomain(roots[0], "UiFramework"), "Common.Ok", "OK");
    TextSyncDomain& game = AddDomain(roots[1], "Game");
    AddText(game, "Common.Ok", "OK");
    AddText(game, "Game.Title", "Title");
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(roots), Today,
                        result));
    CHECK(result.errorCount == 0);
    CHECK(scratch.Read("Engine/en/UiFramework.json5").View().Contains("Common.Ok"));
    CHECK(!scratch.Read("Project/en/Game.json5").View().Contains("Common.Ok"));
    CHECK(scratch.Read("Project/en/Game.json5").View().Contains("Game.Title"));

    // 프로젝트가 엔진 키를 다른 원문으로 쓰면 오류다.
    AddText(game, "Common.Ok", "Okay");
    TextSyncResult conflict;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(roots), Today,
                        conflict));
    CHECK(conflict.errorCount == 3);

    // 원문이 같아도 메모나 maxChars가 루트 사이에 다르면 오류다.
    TextSyncRoot noted[2] = {MakeRoot(scratch, "EngineNote"), MakeRoot(scratch, "ProjectNote")};
    AddText(AddDomain(noted[0], "UiFramework"), "Common.Ok", "OK", "Button");
    AddText(AddDomain(noted[1], "Game"), "Common.Ok", "OK", "Dialog");
    TextSyncResult noteConflict;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(noted), Today,
                        noteConflict));
    CHECK(noteConflict.errorCount == 2);
    CHECK(scratch.Read("EngineNote/en/UiFramework.json5").View() == "<missing>");
    TextSyncRoot limited[2] = {MakeRoot(scratch, "EngineMax"), MakeRoot(scratch, "ProjectMax")};
    AddText(AddDomain(limited[0], "UiFramework"), "Common.Ok", "OK", {}, 8);
    AddText(AddDomain(limited[1], "Game"), "Common.Ok", "OK");
    TextSyncResult maxConflict;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(limited), Today,
                        maxConflict));
    CHECK(maxConflict.errorCount == 2);
}

TEST(TextSync_BrokenLanguageFilesAreErrorsAndLeftAlone) {
    SyncScratch scratch;
    const StringView broken = "{format: 1, culture: 'ko', domain: 'Shell', texts: {'A.B': }";
    scratch.Write("Loc/ko/Shell.json5", broken);
    scratch.Write("Loc/ja/Shell.json5", "{format: 1, culture: 'ko', domain: 'Shell', texts: {}}");
    scratch.Write("Loc/de/Shell.json5",
                  "{format: 1, culture: 'de', domain: 'Shell', texts: {'A.B': 'text'}}");
    scratch.Write("Loc/fr/Shell.json5",
                  "{format: 1, culture: 'fr', domain: 'Shell', texts: {'A.B': {state: 'new'}}}");
    scratch.Write("Loc/fr/Other.json5",
                  "{format: 1, culture: 'fr', domain: 'Other', texts: {'A.B': {state: 'new'}}}");
    scratch.Write("Loc/es/Retired.json5", "{format: 1, culture: 'es', retired: {'A.B': {}}}");
    scratch.MakeFolder("Loc/ko_KR");
    // 의사 culture 폴더는 읽지 않고 경고한다(LZ4d1 — 그 글은 원문에서 만든다).
    constexpr StringView pseudo = "{ not a catalog file }";
    scratch.Write("Loc/en-XA/Shell.json5", pseudo);
    TextSyncRoot root = MakeRoot(scratch, "Loc");
    AddText(AddDomain(root, "Shell"), "A.B", "Text");
    TextSyncResult result;
    CHECK(SyncTextFiles(platform::PhysicalFileSystem(), Span<const TextSyncRoot>(&root, 1), Today,
                        result));
    // ko 문법, ja 머리, de 객체 아닌 항목, fr 두 파일의 같은 키(둘), es Retired 항목.
    CHECK(result.errorCount == 6);
    CHECK(result.changes.IsEmpty());
    CHECK(scratch.Read("Loc/ko/Shell.json5").View() == broken);
    CHECK(scratch.Read("Loc/en-XA/Shell.json5").View() == pseudo);
    CHECK(scratch.Read("Loc/en/Shell.json5").View() == "<missing>");
    usize warnings = 0;
    for (const TextSyncDiagnostic& diagnostic : result.diagnostics) {
        warnings += diagnostic.severity == TextSyncSeverity::Warning ? 1 : 0;
    }

    CHECK(warnings == 2);
}

TEST(TextSync_RuntimeReadSkipsRetiredAndWaivers) {
    SyncScratch scratch;
    TextSyncRoot root = MakeRoot(scratch, "Loc");
    AddText(AddDomain(root, "Shell"), "Shell.Ok", "OK");
    scratch.Write("Loc/ko/Shell.json5",
                  "{format: 1, culture: 'ko', domain: 'Shell', texts: {"
                  "'Shell.Gone': {text: '사라짐', translatedFrom: 'Gone', state: 'translated'}}}");
    scratch.Write("Loc/ko/Waivers.json5", "{ not a catalog file }");
    (void)Sync(root);
    CHECK(scratch.Read("Loc/ko/Retired.json5").View().Contains("Shell.Gone"));
    CHECK(scratch.Read("Loc/ko/Waivers.json5").View() == "{ not a catalog file }");

    const StringView roots[] = {root.localizationFolder.View()};
    auto read = ReadCultureCatalog(platform::PhysicalFileSystem(), Span<const StringView>(roots),
                                   CultureTag::Parse("ko").Value(), TextCatalogReadMode::Preview);
    CHECK(read);
    if (read) {
        CHECK(read.Value().diagnostics.IsEmpty());
    }
}

} // namespace text_sync_tests_file
