#include "TextToolTestSupport.h"

#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <LocalizationTools/MetadataTextGather.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <Object/TypeRegistry.h>
#include <ReflectionTestFixtures/EditorMetaFixture.generated.h>

// text-sync 메타데이터 연결(Docs/Design/Localization 7.3절 "LZ5a2d2a 구현 규칙", 10장 "text-sync
// 메타데이터 연결"): 임시 저장소 꼴의 귀속 파일과 fixture 등록부 context로 루트마다 `en/Meta` 쓰기·
// 끝줄, 두 번째 실행·--check의 바뀜 없음, 없어진 모듈의 Meta 파일 지움, context 없으면 Keep,
// 등록부에 없는 타입·두 번 귀속된 타입·귀속 파일 꼴 오류의 진단과 종료 1, types가 null인 context.
using namespace rocks;

namespace text_sync_metadata_command_tests_file {

using namespace rocks::texttooltest;

namespace {

using reflection_fixture::EditorMetaChild;
using reflection_fixture::EditorMetaEntry;
using reflection_fixture::EditorMetaFeatures;
using reflection_fixture::EditorMetaHolder;
using reflection_fixture::EditorMetaMode;

constexpr StringView MetaToday = "--date=2026-12-16";
constexpr StringView HolderName = "rocks::reflection_fixture::EditorMetaHolder";
constexpr StringView ModeName = "rocks::reflection_fixture::EditorMetaMode";
constexpr StringView AlphaIds = "Core/Source/Runtime/Alpha/Alpha.rocksids.json";
constexpr StringView BetaIds = "Engine/Source/Runtime/Beta/Beta.rocksids.json";
constexpr StringView ZedIds = "Engine/Plugins/Zed/Source/ZedMod/ZedMod.rocksids.json";
// 등록부에 없는 타입의 id다(32자 16진).
constexpr StringView MissingHex = "4d495353494e47210000000000000001";
constexpr StringView EmptyIds = "{\n  \"schema\": 1,\n  \"entries\": []\n}\n";
// 명령이 Result 실패로 끝났을 때 RunMetaCommand가 돌려주는 값이다(종료 코드가 아니다).
constexpr int32 MetaCommandNotRun = -1;

// 편집 메타 fixture 타입을 등록한 등록부다.
struct MetaCommandRegistry {
    MetaCommandRegistry() : types(allocator) {
        CHECK(GeneratedType<EditorMetaMode>::Register(types));
        CHECK(GeneratedType<EditorMetaFeatures>::Register(types));
        CHECK(GeneratedType<EditorMetaEntry>::Register(types));
        CHECK(GeneratedType<EditorMetaHolder>::Register(types));
        CHECK(GeneratedType<EditorMetaChild>::Register(types));
    }

    SystemAllocator allocator;
    TypeRegistry types;
};

// ids 도구의 32자 16진 표기다(표준형에서 `-`를 뺀다).
String IdHex(Guid id) {
    auto formatted = TryFormat(TextAllocator(), "{}", id);
    CHECK(formatted);
    String hex(TextAllocator());
    const StringView text = formatted.Value().View();
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (text.Data()[index] != '-') {
            CHECK(hex.TryAppend(text.SliceBytes(index, 1)));
        }
    }

    return hex;
}

// 귀속 파일 항목 하나의 JSON이다.
String IdsEntry(StringView kind, StringView name, StringView id, bool retired) {
    auto entry =
        TryFormat(TextAllocator(),
                  "    {{\n      \"kind\": \"{}\",\n      \"name\": \"{}\",\n      \"id\": "
                  "\"{}\",\n      \"aliases\": [],\n      \"retired\": {}\n    }}",
                  kind, name, id, retired ? StringView("true") : StringView("false"));
    CHECK(entry);
    return Move(entry.Value());
}

// 항목들로 귀속 파일 전체를 짓는다.
String IdsFile(Span<const String> entries) {
    String file(TextAllocator());
    CHECK(file.TryAssign("{\n  \"schema\": 1,\n  \"entries\": [\n"));
    for (usize index = 0; index < entries.Size(); ++index) {
        CHECK(file.TryAppend(entries[index].View()));
        CHECK(file.TryAppend(index + 1 < entries.Size() ? StringView(",\n") : StringView("\n")));
    }

    CHECK(file.TryAppend("  ]\n}\n"));
    return file;
}

// 엔진 모듈 Alpha(EditorMetaHolder — field·retired 항목도), 귀속 파일 없는 Beta, 시험 전용 모듈
// AlphaTests(등록부에 없는 타입 — 걷지 않는다), 엔진 플러그인 모듈 ZedMod(EditorMetaMode)다.
void MakeMetaRepository(const CommandScratch& scratch) {
    const StringView rules = "// rules\n";
    scratch.MakeFolder("Engine/Config");
    scratch.Write("Core/Source/Runtime/Alpha/Alpha.Build.cs", rules);
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello\");\n");
    const String alpha[] = {
        IdsEntry("field", "rocks::reflection_fixture::EditorMetaHolder::count", MissingHex, false),
        IdsEntry("type", HolderName, IdHex(GeneratedType<EditorMetaHolder>::Id()).View(), false),
        IdsEntry("type", "rocks::reflection_fixture::OldType", MissingHex, true)};
    scratch.Write(AlphaIds, IdsFile(Span<const String>(alpha)).View());
    scratch.Write("Engine/Source/Runtime/Beta/Beta.Build.cs", rules);
    scratch.Write("Engine/Source/Runtime/AlphaTests/AlphaTests.Build.cs",
                  "    protected override bool TestOnly => true;\n");
    const String tests[] = {IdsEntry("type", "rocks::TestOnly", MissingHex, false)};
    scratch.Write("Engine/Source/Runtime/AlphaTests/AlphaTests.rocksids.json",
                  IdsFile(Span<const String>(tests)).View());
    // 모듈 안 `Tests` 폴더의 모듈도 걷지 않는다.
    scratch.Write("Core/Source/Runtime/Alpha/Tests/Inner/Inner.Build.cs", rules);
    scratch.Write("Core/Source/Runtime/Alpha/Tests/Inner/Inner.rocksids.json",
                  IdsFile(Span<const String>(tests)).View());
    scratch.Write("Engine/Plugins/Zed/Zed.rocksplugin", PluginDescriptorText);
    scratch.Write("Engine/Plugins/Zed/Source/ZedMod/ZedMod.Build.cs", rules);
    const String zed[] = {
        IdsEntry("type", ModeName, IdHex(GeneratedType<EditorMetaMode>::Id()).View(), false)};
    scratch.Write(ZedIds, IdsFile(Span<const String>(zed)).View());
}

// 모듈 하나(타입 typeIds)에서 모은 메타데이터 문구다(끝줄의 수와 파일 내용을 맞춰 본다).
TextSyncDomain GatherOne(TypeRegistry& types, StringView name, StringView ids,
                         Span<const Guid> typeIds) {
    MetadataGatherModule module;
    CHECK(module.name.TryAssign(name));
    CHECK(module.idsFile.TryAssign(ids));
    for (const Guid id : typeIds) {
        MetadataGatherType type;
        type.id = id;
        CHECK(type.name.TryAssign("fixture"));
        CHECK(module.types.TryPushBack(Move(type)));
    }

    Array<TextSyncDomain> domains(TextAllocator());
    Array<MetadataGatherProblem> problems(TextAllocator());
    CHECK(GatherMetadataTexts(types, Span<const MetadataGatherModule>(&module, 1), domains,
                              problems));
    CHECK(problems.IsEmpty());
    CHECK(domains.Size() == 1);
    return Move(domains[0]);
}

// 명령을 부르고 종료 코드를 돌려준다. types가 nullptr이면 context 없이 부른다.
int32 RunMetaCommand(TypeRegistry* types, Span<const StringView> args, CapturedOutput& captured) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    TextSyncCommandContext context{types};
    auto ran = RunTextSyncCommand(types != nullptr ? &context : nullptr, args, output);
    CHECK(ran);
    return ran ? ran.Value() : MetaCommandNotRun;
}

// Alpha 귀속 파일(EditorMetaHolder, 더하면 EditorMetaChild)이다. standardForm이면 id를 36자
// 표준형으로 적는다(읽기가 두 표기를 모두 받는다).
String AlphaIdsFile(bool withChild, bool standardForm) {
    auto holder = TryFormat(TextAllocator(), "{}", GeneratedType<EditorMetaHolder>::Id());
    CHECK(holder);
    const String holderId =
        standardForm ? Move(holder.Value()) : IdHex(GeneratedType<EditorMetaHolder>::Id());
    Array<String> entries(TextAllocator());
    CHECK(entries.TryPushBack(IdsEntry("type", HolderName, holderId.View(), false)));
    if (withChild) {
        CHECK(entries.TryPushBack(IdsEntry("type", "rocks::reflection_fixture::EditorMetaChild",
                                           IdHex(GeneratedType<EditorMetaChild>::Id()).View(),
                                           false)));
    }

    return IdsFile(entries.View());
}

// 시험 쪽 파일 하나를 지운다.
void DeleteScratchFile(const CommandScratch& scratch, StringView relative) {
    const String path = scratch.Path(relative);
    CHECK(platform::PhysicalFileSystem().Delete(path.View().Data(), path.View().ByteCount()));
}

// 끝줄이다(context가 있을 때).
String MetaSummary(usize texts, usize written, usize removed) {
    auto line =
        TryFormat(TextAllocator(),
                  "text-sync: 3 modules, 1 texts, {} metadata texts, {} written, {} removed\n",
                  texts, written, removed);
    CHECK(line);
    return Move(line.Value());
}

} // namespace

TEST(TextSyncMetadataCommand_WritesMetaFiles) {
    MetaCommandRegistry registry;
    CommandScratch scratch;
    MakeMetaRepository(scratch);
    const Guid holderIds[] = {GeneratedType<EditorMetaHolder>::Id()};
    const Guid childIds[] = {GeneratedType<EditorMetaHolder>::Id(),
                             GeneratedType<EditorMetaChild>::Id()};
    const Guid modeIds[] = {GeneratedType<EditorMetaMode>::Id()};
    const TextSyncDomain alpha =
        GatherOne(registry.types, "Alpha", AlphaIds, Span<const Guid>(holderIds));
    const TextSyncDomain alphaChild =
        GatherOne(registry.types, "Alpha", AlphaIds, Span<const Guid>(childIds));
    const TextSyncDomain zed =
        GatherOne(registry.types, "ZedMod", ZedIds, Span<const Guid>(modeIds));
    CHECK(!alpha.texts.IsEmpty());
    CHECK(!zed.texts.IsEmpty());
    CHECK(alphaChild.texts.Size() > alpha.texts.Size());
    const usize metadataTexts = alpha.texts.Size() + zed.texts.Size();

    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), MetaToday};
    CapturedOutput first;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), first) ==
          TextSyncCommandSuccess);
    CHECK(first.err.View().IsEmpty());
    String expected(TextAllocator());
    CHECK(
        expected.TryAssign("wrote Engine/Content/Localization/en/Alpha.json5\n"
                           "wrote Engine/Content/Localization/en/Meta/Alpha.json5\n"
                           "wrote Engine/Plugins/Zed/Content/Localization/en/Meta/ZedMod.json5\n"));
    CHECK(expected.TryAppend(MetaSummary(metadataTexts, 3, 0).View()));
    CHECK(first.out.View() == expected.View());

    // 원문 언어 파일은 메타데이터 머리 주석과 모은 문구의 문맥을 담는다(시험 모듈·귀속 파일 없는
    // 모듈의 Meta 파일은 없다).
    const String alphaMeta = scratch.Read("Engine/Content/Localization/en/Meta/Alpha.json5");
    CHECK(alphaMeta.View().StartsWith(TextSyncMetadataGeneratedComment,
                                      StringComparison::CaseSensitive));
    for (const TextSyncText& text : alpha.texts) {
        CHECK(alphaMeta.View().Contains(text.context.View()));
    }

    CHECK(scratch.Read("Engine/Content/Localization/en/Meta/Beta.json5").View() == "<missing>");
    CHECK(scratch.Read("Engine/Content/Localization/en/Meta/AlphaTests.json5").View() ==
          "<missing>");

    // 두 번째 실행과 --check는 바뀜이 없다.
    CapturedOutput second;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), second) ==
          TextSyncCommandSuccess);
    CHECK(second.err.View().IsEmpty());
    CHECK(second.out.View() == MetaSummary(metadataTexts, 0, 0).View());
    const StringView checkArgs[] = {root.View(), MetaToday, "--check"};
    CapturedOutput same;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(checkArgs), same) ==
          TextSyncCommandSuccess);
    CHECK(same.out.View() == MetaSummary(metadataTexts, 0, 0).View());

    // 36자 표준형 id도 같은 타입이다(바뀜 없음).
    scratch.Write(AlphaIds, AlphaIdsFile(false, true).View());
    CapturedOutput standard;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(checkArgs), standard) ==
          TextSyncCommandSuccess);
    CHECK(standard.err.View().IsEmpty());
    CHECK(standard.out.View() == MetaSummary(metadataTexts, 0, 0).View());

    // 타입을 더하면 --check는 Meta 파일을 쓸 것으로 알리고 1로 끝나며 파일은 그대로다.
    scratch.Write(AlphaIds, AlphaIdsFile(true, false).View());
    CapturedOutput grown;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(checkArgs), grown) ==
          TextSyncCommandFailed);
    String grownExpected(TextAllocator());
    CHECK(grownExpected.TryAssign("would write Engine/Content/Localization/en/Meta/Alpha.json5\n"));
    CHECK(grownExpected.TryAppend(
        MetaSummary(alphaChild.texts.Size() + zed.texts.Size(), 1, 0).View()));
    CHECK(grown.out.View() == grownExpected.View());
    CHECK(grown.err.View() ==
          "text-sync: the translation files do not match the code; run text-sync\n");
    CHECK(scratch.Read("Engine/Content/Localization/en/Meta/Alpha.json5").View() ==
          alphaMeta.View());
    scratch.Write(AlphaIds, AlphaIdsFile(false, false).View());

    // 모듈의 타입이 모두 없어지면 그 Meta 파일을 지운다.
    scratch.Write(ZedIds, EmptyIds);
    CapturedOutput removed;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), removed) ==
          TextSyncCommandSuccess);
    String removedExpected(TextAllocator());
    CHECK(removedExpected.TryAssign(
        "removed Engine/Plugins/Zed/Content/Localization/en/Meta/ZedMod.json5\n"));
    CHECK(removedExpected.TryAppend(MetaSummary(alpha.texts.Size(), 0, 1).View()));
    CHECK(removed.out.View() == removedExpected.View());

    // 귀속 파일이 없어진 모듈(메타데이터 모듈이 아니게 됨)의 Meta 파일도 지운다.
    const String zedIds[] = {
        IdsEntry("type", ModeName, IdHex(GeneratedType<EditorMetaMode>::Id()).View(), false)};
    scratch.Write(ZedIds, IdsFile(Span<const String>(zedIds)).View());
    CapturedOutput rewritten;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), rewritten) ==
          TextSyncCommandSuccess);
    CHECK(rewritten.out.View().StartsWith(
        "wrote Engine/Plugins/Zed/Content/Localization/en/Meta/ZedMod.json5\n",
        StringComparison::CaseSensitive));
    DeleteScratchFile(scratch, ZedIds);
    CapturedOutput gone;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), gone) ==
          TextSyncCommandSuccess);
    CHECK(gone.out.View() == removedExpected.View());

    // context가 없으면 메타데이터 범위를 손대지 않고 끝줄도 예전 꼴이다(귀속 파일이 틀려도 읽지
    // 않는다).
    scratch.Write(AlphaIds, "{");
    CapturedOutput kept;
    CHECK(RunMetaCommand(nullptr, Span<const StringView>(args), kept) == TextSyncCommandSuccess);
    CHECK(kept.err.View().IsEmpty());
    CHECK(kept.out.View() == "text-sync: 3 modules, 1 texts, 0 written, 0 removed\n");
    CHECK(scratch.Read("Engine/Content/Localization/en/Meta/Alpha.json5").View() ==
          alphaMeta.View());
}

TEST(TextSyncMetadataCommand_ProblemsChangeNothing) {
    MetaCommandRegistry registry;
    CommandScratch scratch;
    MakeMetaRepository(scratch);
    scratch.MakeFolder("Engine/Content/Localization/ko");
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), MetaToday};
    CapturedOutput first;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), first) ==
          TextSyncCommandSuccess);

    // 번역이 있는 메타데이터 항목은 problem이 있는 실행에서 Retired로 가지 않는다(아무 파일도 쓰지
    // 않는다).
    const Guid holderIds[] = {GeneratedType<EditorMetaHolder>::Id()};
    const TextSyncDomain holder =
        GatherOne(registry.types, "Alpha", AlphaIds, Span<const Guid>(holderIds));
    CHECK(!holder.texts.IsEmpty());
    auto korean =
        TryFormat(TextAllocator(),
                  "{{\n  \"format\": 1,\n  \"culture\": \"ko\",\n  \"domain\": \"Alpha\",\n"
                  "  \"texts\": {{\n    \"{}\": {{\n      \"text\": \"번역\",\n"
                  "      \"translatedFrom\": \"{}\"\n    }}\n  }}\n}}\n",
                  holder.texts[0].key.View(), holder.texts[0].source.View());
    CHECK(korean);
    scratch.Write("Engine/Content/Localization/ko/Meta/Alpha.json5", korean.Value().View());
    const String english = scratch.Read("Engine/Content/Localization/en/Meta/Alpha.json5");
    CHECK(english.View() != "<missing>");

    const String alpha[] = {
        IdsEntry("type", "rocks::Missing", MissingHex, false),
        IdsEntry("type", HolderName, IdHex(GeneratedType<EditorMetaHolder>::Id()).View(), false)};
    scratch.Write(AlphaIds, IdsFile(Span<const String>(alpha)).View());
    const String beta[] = {
        IdsEntry("type", HolderName, IdHex(GeneratedType<EditorMetaHolder>::Id()).View(), false)};
    scratch.Write(BetaIds, IdsFile(Span<const String>(beta)).View());

    CapturedOutput captured;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), captured) ==
          TextSyncCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    CHECK(captured.err.View() ==
          "Core/Source/Runtime/Alpha/Alpha.rocksids.json: error: type 'rocks::Missing' of module "
          "Alpha is not registered; the text-sync host must load every reflection module\n"
          "Engine/Source/Runtime/Beta/Beta.rocksids.json: error: type "
          "'rocks::reflection_fixture::EditorMetaHolder' is listed again in module Beta; a type "
          "belongs to one module\n"
          "text-sync: 2 errors in the reflection metadata; no file was changed\n");
    CHECK(scratch.Read("Engine/Content/Localization/en/Meta/Alpha.json5").View() == english.View());
    CHECK(scratch.Read("Engine/Content/Localization/ko/Meta/Alpha.json5").View() ==
          korean.Value().View());
    CHECK(scratch.Read("Engine/Content/Localization/ko/Meta/Retired.json5").View() == "<missing>");
}

// 시험 전용 모듈(TestOnly)은 호스트가 싣지 않으므로 코드 문구도 귀속 파일도 읽지 않는다(7.3절
// "루트와 모듈 찾기"). 선언이 없는 프로젝트의 같은 이름 모듈은 읽는다.
TEST(TextSyncMetadataCommand_SkipsTestOnlyModule) {
    MetaCommandRegistry registry;
    CommandScratch scratch;
    MakeMetaRepository(scratch);
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), MetaToday};
    CapturedOutput before;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), before) ==
          TextSyncCommandSuccess);

    const String load[] = {IdsEntry("type", "rocks::LoadMissing", MissingHex, false)};
    const String loadIds = IdsFile(Span<const String>(load));
    scratch.Write("Engine/Source/Developer/NetLoad/NetLoad.Build.cs",
                  "    protected override bool TestOnly => true;\n");
    scratch.Write("Engine/Source/Developer/NetLoad/NetLoad.rocksids.json", loadIds.View());
    scratch.Write("Engine/Source/Developer/NetLoad/Private/NetLoad.cpp",
                  "auto l = Loc(\"NetLoad.X\", \"X\");\n");
    const StringView checkArgs[] = {root.View(), MetaToday, "--check"};
    CapturedOutput skipped;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(checkArgs), skipped) ==
          TextSyncCommandSuccess);
    CHECK(skipped.err.View().IsEmpty());

    scratch.Write("Proj/Source/NetLoad/NetLoad.Build.cs", "// rules\n");
    scratch.Write("Proj/Source/NetLoad/NetLoad.rocksids.json", loadIds.View());
    const String project = RootArgument(scratch, "--project=", "Proj");
    const StringView projectArgs[] = {root.View(), project.View(), MetaToday};
    CapturedOutput read;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(projectArgs), read) ==
          TextSyncCommandFailed);
    CHECK(read.err.View() ==
          "Source/NetLoad/NetLoad.rocksids.json: error: type 'rocks::LoadMissing' of module "
          "NetLoad is not registered; the text-sync host must load every reflection module\n"
          "text-sync: 1 errors in the reflection metadata; no file was changed\n");
}

TEST(TextSyncMetadataCommand_LexerErrorsFirstAndProjectPaths) {
    MetaCommandRegistry registry;
    CommandScratch scratch;
    MakeMetaRepository(scratch);
    scratch.Write("Proj/Source/Game/Game.Build.cs", "// rules\n");
    const String game[] = {IdsEntry("type", "rocks::GameMissing", MissingHex, false)};
    scratch.Write("Proj/Source/Game/Game.rocksids.json", IdsFile(Span<const String>(game)).View());
    scratch.Write(AlphaIds, "{\n  \"schema\": 2,\n  \"entries\": []\n}\n");
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp", "auto b = Loc(name, \"x\");\n");

    // lexer 오류가 먼저다: 귀속 파일 진단은 보이지만 끝줄은 lexer 오류만 센다.
    const String root = RootArgument(scratch);
    const String project = RootArgument(scratch, "--project=", "Proj");
    const StringView args[] = {root.View(), project.View(), MetaToday};
    CapturedOutput scanned;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), scanned) ==
          TextSyncCommandFailed);
    CHECK(scanned.out.View().IsEmpty());
    CHECK(scanned.err.View() ==
          "Core/Source/Runtime/Alpha/Alpha.rocksids.json:2:13: error: the stable id file must be "
          "an object with schema 1 and an entries array\n"
          "Core/Source/Runtime/Alpha/Private/Alpha.cpp:1:14: error: argument 1 (key) of Loc is "
          "not a string literal\n"
          "text-sync: 1 errors in code texts or module descriptors; no file was changed\n");

    // 프로젝트 루트의 귀속 파일은 프로젝트 폴더 기준 경로로 알린다.
    scratch.Write(AlphaIds, AlphaIdsFile(false, false).View());
    scratch.Write("Core/Source/Runtime/Alpha/Private/Alpha.cpp",
                  "auto a = Loc(\"Alpha.Hello\", \"Hello\");\n");
    CapturedOutput missing;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), missing) ==
          TextSyncCommandFailed);
    CHECK(missing.out.View().IsEmpty());
    CHECK(missing.err.View() ==
          "Source/Game/Game.rocksids.json: error: type 'rocks::GameMissing' of module Game is not "
          "registered; the text-sync host must load every reflection module\n"
          "text-sync: 1 errors in the reflection metadata; no file was changed\n");
    CHECK(scratch.Read("Engine/Content/Localization/en/Alpha.json5").View() == "<missing>");
}

TEST(TextSyncMetadataCommand_IdsFileErrors) {
    MetaCommandRegistry registry;
    CommandScratch scratch;
    MakeMetaRepository(scratch);
    scratch.Write(AlphaIds, "{\n  \"schema\": 1,\n  \"entries\": [\n");
    scratch.Write(BetaIds, "{\n  \"schema\": 2,\n  \"entries\": []\n}\n");
    scratch.Write(ZedIds, "{\n  \"schema\": 1,\n  \"entries\": [\n    1,\n"
                          "    {\"kind\": \"type\", \"name\": \"rocks::Bad\", \"id\": \"ab\", "
                          "\"retired\": false},\n"
                          "    {\"kind\": \"type\", \"name\": \"rocks::Zero\", \"id\": "
                          "\"00000000000000000000000000000000\", \"retired\": false},\n"
                          "    {\"kind\": \"field\", \"name\": 3, \"id\": \"x\", \"retired\": "
                          "false}\n  ]\n}\n");

    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), MetaToday};
    CapturedOutput captured;
    CHECK(RunMetaCommand(&registry.types, Span<const StringView>(args), captured) ==
          TextSyncCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    CHECK(captured.err.View() ==
          "Core/Source/Runtime/Alpha/Alpha.rocksids.json:4:1: error: cannot parse the stable id "
          "file: unexpected end of input\n"
          "Engine/Source/Runtime/Beta/Beta.rocksids.json:2:13: error: the stable id file must be "
          "an object with schema 1 and an entries array\n"
          "Engine/Plugins/Zed/Source/ZedMod/ZedMod.rocksids.json:4:5: error: a stable id entry "
          "must be an object with string kind, name and id and a bool retired\n"
          "Engine/Plugins/Zed/Source/ZedMod/ZedMod.rocksids.json:5:50: error: the stable id 'ab' "
          "of type 'rocks::Bad' is not a valid id\n"
          "Engine/Plugins/Zed/Source/ZedMod/ZedMod.rocksids.json:6:51: error: the stable id "
          "'00000000000000000000000000000000' of type 'rocks::Zero' is not a valid id\n"
          "Engine/Plugins/Zed/Source/ZedMod/ZedMod.rocksids.json:7:5: error: a stable id entry "
          "must be an object with string kind, name and id and a bool retired\n"
          "text-sync: 6 errors in the reflection metadata; no file was changed\n");
    CHECK(scratch.Read("Engine/Content/Localization/en/Alpha.json5").View() == "<missing>");
}

TEST(TextSyncMetadataCommand_NullTypesIsInvalid) {
    CommandScratch scratch;
    MakeMetaRepository(scratch);
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), MetaToday};
    CapturedOutput captured;
    CommandletOutput output{&CapturedOutput::Write, &captured};
    TextSyncCommandContext context;
    auto ran = RunTextSyncCommand(&context, Span<const StringView>(args), output);
    CHECK(!ran);
    CHECK(!ran && ran.Error() == ErrorCode::InvalidArgument);
    CHECK(captured.out.View().IsEmpty());
    CHECK(captured.err.View().IsEmpty());
}

} // namespace text_sync_metadata_command_tests_file
