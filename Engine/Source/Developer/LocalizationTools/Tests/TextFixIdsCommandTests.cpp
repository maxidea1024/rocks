#include "TextAssetSourceTestSupport.h"
#include "TextCheckTestSupport.h"
#include "TextExportTestSupport.h"
#include "TextToolTestSupport.h"

#include <AssetRuntime/DuplicatedTextId.h>
#include <Core/Guid.h>
#include <LocalizationTools/MetadataTextGather.h>
#include <LocalizationTools/TextFixIdsCommandlet.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <LocalizationTools/TextSyncAssetWriter.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <Object/AssetId.h>
#include <Object/TypeRegistry.h>
#include <ReflectionTestFixtures/EditorMetaFixture.generated.h>

// text-fix-ids 미리보기(Docs/Design/Localization 7.3절 "LZ5c3e2a 구현 규칙", 10장 "text-fix-ids
// 미리보기"): 겹침 없음, 같은 id 묶음의 첫 에셋 남김과 새 id(DeriveDuplicatedTextId), 한 에셋의 두
// 자리, `--keep`, `--keep`·인자 오류, 묶음 둘의 id 순, 메타데이터 id 겹침, 표준형이 아닌 id·같은
// AssetId·모으기 실패·lexer 오류·메타데이터 오류의 계획 없음, context·출력 계약.
namespace text_fix_ids_command_tests_file {

using namespace rocks;
using namespace rocks::texttooltest;
using namespace rocks::textassetsourcetest;
using rocks::textchecktest::Show;
using rocks::textexporttest::FolderExists;

namespace {

constexpr StringView FixProject = "Proj";
// 명령이 Result 실패로 끝났을 때 돌려주는 값이다(종료 코드가 아니다).
constexpr int32 FixNotRun = -1;

constexpr StringView MenuId = "0b000000-0000-0000-0000-000000000021";
constexpr StringView CopyId = "0b000000-0000-0000-0000-000000000022";
constexpr StringView ShopId = "0b000000-0000-0000-0000-000000000023";
constexpr StringView TextA = "0c000000-0000-0000-0000-0000000000a2";
constexpr StringView TextB = "0c000000-0000-0000-0000-0000000000b2";

constexpr StringView MenuFile = "Engine/Content/UI/Menu.rasset";
constexpr StringView CopyFile = "Engine/Content/UI/MenuCopy.rasset";
constexpr StringView ShopFile = "Proj/Content/Shop.rasset";
// 명령이 보이는 에셋 파일 경로다(엔진은 저장소, 게임은 프로젝트 기준).
constexpr StringView ShownCopyFile = "Engine/Content/UI/MenuCopy.rasset";
constexpr StringView ShownMenuFile = "Engine/Content/UI/Menu.rasset";
constexpr StringView ShownShopFile = "Content/Shop.rasset";

constexpr FakeText MenuTexts[] = {{TextA, "Welcome", "title"}};
// 같은 id의 두 자리다(바뀜 줄은 하나).
constexpr FakeText CopyTexts[] = {{TextA, "Welcome", "title"}, {TextA, "Welcome", "subtitle"}};
constexpr FakeText SharedShopTexts[] = {{TextA, "Welcome", "caption"}};
constexpr FakeText OwnShopTexts[] = {{TextB, "Shop", "caption"}};

constexpr StringView NoChanges =
    "text-fix-ids: 0 text ids, 0 changes (preview; nothing was saved)\n";

// 엔진 폴더와 프로젝트 폴더다(코드 문구 없음).
void MakeFixRepository(const CommandScratch& scratch) {
    scratch.MakeFolder("Engine/Config");
    scratch.MakeFolder("Proj/Content");
}

// 루트·프로젝트 인자다.
struct FixArgs {
    explicit FixArgs(const CommandScratch& scratch)
        : root(RootArgument(scratch)), project(RootArgument(scratch, "--project=", FixProject)) {
    }

    String root;
    String project;
};

// text-fix-ids를 돌리고 종료 코드를 돌려준다. Result 실패면 FixNotRun이고 error에 둔다(error가
// null이면 Result 실패는 시험 실패다).
int32 RunFix(TextSyncCommandContext* context, Span<const StringView> args, CapturedOutput& captured,
             ErrorCode* error = nullptr) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    auto ran = RunTextFixIdsCommand(context, args, output);
    if (error != nullptr) {
        *error = ran ? ErrorCode::None : ran.Error();
    } else {
        CHECK(ran);
    }

    return ran ? ran.Value() : FixNotRun;
}

// 가짜 writer가 받은 저장 한 번이다.
struct FixWrite {
    String path{TextAllocator()};
    Guid id;
    String file{TextAllocator()};
    Array<Guid> ids{TextAllocator()};
};

// 받은 entry·id 목록을 적고, failPath 에셋(failAll이면 모든 에셋)이면 failure와 failReason으로
// 실패하는 writer다.
class FakeAssetWriter final : public TextSyncAssetWriter {
public:
    Result<void> ReissueTextIds(const TextSyncAssetEntry& entry, Span<const Guid> oldIds,
                                String& reason) noexcept override {
        FixWrite write;
        CHECK(write.path.TryAssign(entry.path.View()));
        write.id = entry.id;
        CHECK(write.file.TryAssign(entry.file.View()));
        for (const Guid& old : oldIds) {
            CHECK(write.ids.TryPushBack(old));
        }

        CHECK(writes.TryPushBack(Move(write)));
        if (failAll || entry.path.View() == failPath) {
            CHECK(reason.TryAssign(failReason));
            return Result<void>::Failure(failure);
        }

        return Result<void>::Success();
    }

    Array<FixWrite> writes{TextAllocator()};
    // 모든 에셋을 실패시킨다(failPath는 보지 않는다).
    bool failAll = false;
    StringView failPath;
    ErrorCode failure = ErrorCode::None;
    StringView failReason;
};

// 루트·프로젝트와 extra 인자로 돌린다(writer는 context의 writer — null 가능).
int32 RunFixWith(TypeRegistry& types, TextSyncAssetSource& source, const FixArgs& args,
                 Span<const StringView> extra, CapturedOutput& captured,
                 TextSyncAssetWriter* writer = nullptr) {
    constexpr usize MaxArgs = 5;
    StringView all[MaxArgs] = {args.root.View(), args.project.View()};
    CHECK(extra.Size() <= MaxArgs - 2);
    usize count = 2;
    for (const StringView arg : extra) {
        if (count < MaxArgs) {
            all[count] = arg;
            ++count;
        }
    }

    TextSyncCommandContext context{&types, &source, writer};
    return RunFix(&context, Span<const StringView>(all, count), captured);
}

// 새 id다(DeriveDuplicatedTextId(asset, id)).
Guid FreshId(StringView id, StringView asset) {
    auto assetId = TryParseGuid(asset);
    auto old = TryParseGuid(id);
    CHECK(assetId && old);
    return assetId && old ? DeriveDuplicatedTextId(AssetId{assetId.Value()}, old.Value()) : Guid{};
}

// 바뀜 줄 하나다(verb는 미리보기 "would change"·저장 "changed").
String ChangeLine(StringView file, StringView id, StringView path, StringView asset,
                  StringView reason, StringView verb = "would change") {
    auto line = TryFormat(TextAllocator(), "{}: {} text id {} of {} to {} ({})\n", file, verb, id,
                          path, FreshId(id, asset), reason);
    CHECK(line);
    return line ? Move(line.Value()) : String(TextAllocator());
}

// id 표준형의 Guid다.
Guid FixGuid(StringView id) {
    auto parsed = TryParseGuid(id);
    CHECK(parsed);
    return parsed ? parsed.Value() : Guid{};
}

// 줄들을 잇는다.
String Lines(Span<const StringView> lines) {
    String all(TextAllocator());
    for (const StringView line : lines) {
        CHECK(all.TryAppend(line));
    }

    return all;
}

// 편집 메타 fixture enum(EditorMetaMode)을 등록한 등록부다.
struct FixMetaRegistry {
    FixMetaRegistry() : types(allocator) {
        CHECK(GeneratedType<reflection_fixture::EditorMetaMode>::Register(types));
    }

    SystemAllocator allocator;
    TypeRegistry types;
};

constexpr StringView ModeName = "rocks::reflection_fixture::EditorMetaMode";
constexpr StringView BetaIds = "Engine/Source/Runtime/Beta/Beta.rocksids.json";

// ids 도구의 32자 16진 표기다(표준형에서 `-`를 뺀다).
String FixIdHex(Guid id) {
    auto formatted = TryFormat(TextAllocator(), "{}", id);
    CHECK(formatted);
    String hex(TextAllocator());
    const StringView text = formatted ? formatted.Value().View() : StringView();
    for (usize index = 0; index < text.ByteCount(); ++index) {
        if (text.Data()[index] != '-') {
            CHECK(hex.TryAppend(text.SliceBytes(index, 1)));
        }
    }

    return hex;
}

// 엔진 모듈 Beta가 EditorMetaMode를 귀속한다.
void AddMetaModule(const CommandScratch& scratch) {
    scratch.Write("Engine/Source/Runtime/Beta/Beta.Build.cs", "// rules\n");
    const String hex = FixIdHex(GeneratedType<reflection_fixture::EditorMetaMode>::Id());
    auto ids = TryFormat(TextAllocator(),
                         "{{\n  \"schema\": 1,\n  \"entries\": [\n    {{\n      \"kind\": "
                         "\"type\",\n      \"name\": \"{}\",\n      \"id\": \"{}\",\n      "
                         "\"aliases\": [],\n      \"retired\": false\n    }}\n  ]\n}}\n",
                         ModeName, hex.View());
    CHECK(ids);
    if (ids) {
        scratch.Write(BetaIds, ids.Value().View());
    }
}

// EditorMetaMode의 첫 메타데이터 문구 id다(명령과 같은 모으기로 센다).
String FirstMetadataId(TypeRegistry& types) {
    MetadataGatherModule module;
    CHECK(module.name.TryAssign("Beta"));
    CHECK(module.idsFile.TryAssign(BetaIds));
    MetadataGatherType type;
    type.id = GeneratedType<reflection_fixture::EditorMetaMode>::Id();
    CHECK(type.name.TryAssign(ModeName));
    CHECK(module.types.TryPushBack(Move(type)));
    Array<TextSyncDomain> domains(TextAllocator());
    Array<MetadataGatherProblem> problems(TextAllocator());
    CHECK(GatherMetadataTexts(types, Span<const MetadataGatherModule>(&module, 1), domains,
                              problems));
    CHECK(problems.IsEmpty());
    String id(TextAllocator());
    if (!domains.IsEmpty() && !domains[0].texts.IsEmpty()) {
        CHECK(id.TryAssign(domains[0].texts[0].key.View()));
    }

    CHECK(!id.View().IsEmpty());
    return id;
}

} // namespace

// 같은 id를 쓰는 에셋이 없으면 끝줄만이고 종료 0이다.
TEST(TextFixIdsCommand_NoSharedIdsPrintsTheEndLine) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(MenuTexts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile,
         Span<const FakeText>(OwnShopTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const FixArgs args(scratch);
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(), captured) ==
          TextFixIdsCommandSuccess);
    CHECK(captured.out.View() == NoChanges);
    CHECK(captured.err.View().IsEmpty());
    CHECK(source.gathered.Size() == 2);
}

// 같은 id 묶음은 asset 글자 순 첫 에셋(/Engine/UI/Menu)을 남기고 나머지에 결정적 새 id를 준다.
// 한 에셋의 같은 id 두 자리는 한 줄이다. 두 번 돌려도 같은 출력이고 파일을 쓰지 않는다.
TEST(TextFixIdsCommand_SharedIdKeepsTheFirstAsset) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile,
         Span<const FakeText>(SharedShopTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", CopyId, CopyFile,
         Span<const FakeText>(CopyTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(MenuTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const FixArgs args(scratch);
    const String copy = ChangeLine(ShownCopyFile, TextA, "/Engine/UI/MenuCopy", CopyId,
                                   "shared with /Engine/UI/Menu");
    const String shop =
        ChangeLine(ShownShopFile, TextA, "/Game/Shop", ShopId, "shared with /Engine/UI/Menu");
    const StringView lines[] = {copy.View(), shop.View(),
                                "text-fix-ids: 1 text ids, 2 changes (preview; nothing was "
                                "saved)\n"};
    const String expected = Lines(Span<const StringView>(lines));

    CapturedOutput first;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(), first) ==
          TextFixIdsCommandSuccess);
    CHECK(first.out.View() == expected.View());
    CHECK(first.err.View().IsEmpty());
    if (first.out.View() != expected.View()) {
        Show(first);
    }

    CapturedOutput second;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(), second) ==
          TextFixIdsCommandSuccess);
    CHECK(second.out.View() == expected.View());
    CHECK(!FolderExists(scratch, "Engine/Content/Localization"));
    CHECK(!FolderExists(scratch, "Proj/Content/Localization"));
}

// 묶음 둘은 id 순이고(열거 차례와 달라도), `--keep`은 그 에셋이 든 묶음에만 든다 — TextA 묶음은
// /Game/Shop을 남기고 TextB 묶음은 첫 에셋 /Engine/UI/Menu를 남긴다.
TEST(TextFixIdsCommand_GroupsFollowTheIdOrder) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    constexpr FakeText menuTexts[] = {{TextB, "Shop", "caption"}};
    constexpr FakeText copyTexts[] = {{TextB, "Shop", "caption"}, {TextA, "Welcome", "title"}};
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(menuTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", CopyId, CopyFile,
         Span<const FakeText>(copyTexts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile,
         Span<const FakeText>(SharedShopTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const FixArgs args(scratch);
    const String first =
        ChangeLine(ShownCopyFile, TextA, "/Engine/UI/MenuCopy", CopyId, "shared with /Game/Shop");
    const String second = ChangeLine(ShownCopyFile, TextB, "/Engine/UI/MenuCopy", CopyId,
                                     "shared with /Engine/UI/Menu");
    const StringView lines[] = {first.View(), second.View(),
                                "text-fix-ids: 2 text ids, 2 changes (preview; nothing was "
                                "saved)\n"};
    const String expected = Lines(Span<const StringView>(lines));
    const StringView keep[] = {"--keep=/Game/Shop"};
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(keep), captured) ==
          TextFixIdsCommandSuccess);
    CHECK(captured.out.View() == expected.View());
    if (captured.out.View() != expected.View()) {
        Show(captured);
    }
}

// --keep은 그 에셋을 남긴다(게임 에셋을 남기면 엔진 에셋 둘이 바뀐다).
TEST(TextFixIdsCommand_KeepChoosesTheAsset) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(MenuTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", CopyId, CopyFile,
         Span<const FakeText>(CopyTexts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile,
         Span<const FakeText>(SharedShopTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const FixArgs args(scratch);
    const String menu =
        ChangeLine(ShownMenuFile, TextA, "/Engine/UI/Menu", MenuId, "shared with /Game/Shop");
    const String copy =
        ChangeLine(ShownCopyFile, TextA, "/Engine/UI/MenuCopy", CopyId, "shared with /Game/Shop");
    const StringView lines[] = {menu.View(), copy.View(),
                                "text-fix-ids: 1 text ids, 2 changes (preview; nothing was "
                                "saved)\n"};
    const String expected = Lines(Span<const StringView>(lines));
    const StringView keep[] = {"--keep=/Game/Shop"};
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(keep), captured) ==
          TextFixIdsCommandSuccess);
    CHECK(captured.out.View() == expected.View());
    if (captured.out.View() != expected.View()) {
        Show(captured);
    }
}

// --keep 오류: 같은 id 묶음에 없는 에셋(같은 id를 쓰지 않는 에셋·없는 경로), 한 묶음에 둘, 같은
// 값 두 번은 사용법 오류이고 바뀜 줄이 없다.
TEST(TextFixIdsCommand_KeepErrorsAreUsage) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(MenuTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", CopyId, CopyFile,
         Span<const FakeText>(CopyTexts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile,
         Span<const FakeText>(OwnShopTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const FixArgs args(scratch);

    constexpr StringView Outside[] = {"--keep=/Game/Shop", "--keep=/Engine/Gone"};
    for (const StringView keep : Outside) {
        const StringView one[] = {keep};
        CapturedOutput captured;
        CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(one), captured) ==
              TextFixIdsCommandUsage);
        auto expected =
            TryFormat(TextAllocator(),
                      "text-fix-ids: '{}' does not name an asset that shares a text id\n", keep);
        CHECK(expected);
        if (expected) {
            CHECK(captured.err.View().StartsWith(expected.Value().View(),
                                                 StringComparison::CaseSensitive));
        }

        CHECK(captured.out.View().IsEmpty());
    }

    const StringView two[] = {"--keep=/Engine/UI/Menu", "--keep=/Engine/UI/MenuCopy"};
    CapturedOutput both;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(two), both) ==
          TextFixIdsCommandUsage);
    CHECK(both.err.View().StartsWith("text-fix-ids: --keep names two assets that share text id "
                                     "'0c000000-0000-0000-0000-0000000000a2': /Engine/UI/Menu and "
                                     "/Engine/UI/MenuCopy\n",
                                     StringComparison::CaseSensitive));
    CHECK(both.out.View().IsEmpty());

    // 같은 값 두 번은 인자를 읽을 때 걸린다(에셋을 열거하지 않는다).
    const usize listed = source.lists;
    const StringView twice[] = {"--keep=/Engine/UI/Menu", "--keep=/Engine/UI/Menu"};
    CapturedOutput repeated;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(twice), repeated) ==
          TextFixIdsCommandUsage);
    CHECK(repeated.err.View().StartsWith("text-fix-ids: the same --keep is given twice\n",
                                         StringComparison::CaseSensitive));
    CHECK(source.lists == listed);

    // 빈 값과 writer 없는 `--apply`도 인자를 읽을 때 걸린다(에셋을 열거하지 않는다).
    struct BadArgument {
        StringView arg;
        StringView reason;
    };
    constexpr BadArgument bad[] = {
        {"--keep=", "text-fix-ids: an option has an empty value\n"},
        {"--apply", "text-fix-ids: this host cannot save assets\n"},
        {"--force", "text-fix-ids: unknown argument\n"},
    };
    for (const BadArgument& given : bad) {
        const StringView one[] = {given.arg};
        CapturedOutput captured;
        CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(one), captured) ==
              TextFixIdsCommandUsage);
        CHECK(captured.err.View().StartsWith(given.reason, StringComparison::CaseSensitive));
        CHECK(captured.out.View().IsEmpty());
    }

    CHECK(source.lists == listed);
}

// 메타데이터 문구 id와 겹친 에셋 문구 id는 그 id를 쓰는 모든 에셋이 바뀐다(남기는 에셋 없음).
TEST(TextFixIdsCommand_MetadataOverlapChangesEveryAsset) {
    FixMetaRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    AddMetaModule(scratch);
    const String metadataId = FirstMetadataId(registry.types);
    const FakeText texts[] = {{metadataId.View(), "Mode", "label"}};
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(texts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile, Span<const FakeText>(texts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const FixArgs args(scratch);
    const String menu = ChangeLine(ShownMenuFile, metadataId.View(), "/Engine/UI/Menu", MenuId,
                                   "also a metadata text id");
    const String shop = ChangeLine(ShownShopFile, metadataId.View(), "/Game/Shop", ShopId,
                                   "also a metadata text id");
    const StringView lines[] = {menu.View(), shop.View(),
                                "text-fix-ids: 1 text ids, 2 changes (preview; nothing was "
                                "saved)\n"};
    const String expected = Lines(Span<const StringView>(lines));
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(), captured) ==
          TextFixIdsCommandSuccess);
    CHECK(captured.out.View() == expected.View());
    if (captured.out.View() != expected.View()) {
        Show(captured);
    }

    // --apply면 두 에셋을 모두 저장한다(바뀜 줄은 "changed"에 같은 꼬리, 에셋 차례).
    FakeAssetWriter writer;
    const StringView apply[] = {"--apply"};
    CapturedOutput applied;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(apply), applied,
                     &writer) == TextFixIdsCommandSuccess);
    const String savedMenu = ChangeLine(ShownMenuFile, metadataId.View(), "/Engine/UI/Menu", MenuId,
                                        "also a metadata text id", "changed");
    const String savedShop = ChangeLine(ShownShopFile, metadataId.View(), "/Game/Shop", ShopId,
                                        "also a metadata text id", "changed");
    const StringView savedLines[] = {savedMenu.View(), savedShop.View(),
                                     "text-fix-ids: 1 text ids, 2 changes saved in 2 assets; run "
                                     "text-sync to update the source files\n"};
    const String savedExpected = Lines(Span<const StringView>(savedLines));
    CHECK(applied.out.View() == savedExpected.View());
    if (applied.out.View() != savedExpected.View()) {
        Show(applied);
    }

    const Guid oldId = FixGuid(metadataId.View());
    CHECK(writer.writes.Size() == 2);
    if (writer.writes.Size() == 2) {
        CHECK(writer.writes[0].path.View() == "/Engine/UI/Menu");
        CHECK(writer.writes[0].id == FixGuid(MenuId));
        CHECK(writer.writes[0].ids.Size() == 1 && writer.writes[0].ids[0] == oldId);
        CHECK(writer.writes[1].path.View() == "/Game/Shop");
        CHECK(writer.writes[1].id == FixGuid(ShopId));
        CHECK(writer.writes[1].ids.Size() == 1 && writer.writes[1].ids[0] == oldId);
    }
}

// 메타데이터 id와 겹친 id는 쓰는 에셋이 하나뿐이어도 바뀐다. 그 에셋만 가리킨 `--keep`은 전용
// 사용법 오류다(그 에셋도 바뀌므로 남길 수 없다).
TEST(TextFixIdsCommand_MetadataOverlapWithOneAsset) {
    FixMetaRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    AddMetaModule(scratch);
    const String metadataId = FirstMetadataId(registry.types);
    const FakeText texts[] = {{metadataId.View(), "Mode", "label"}};
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(texts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile,
         Span<const FakeText>(OwnShopTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const FixArgs args(scratch);
    const String menu = ChangeLine(ShownMenuFile, metadataId.View(), "/Engine/UI/Menu", MenuId,
                                   "also a metadata text id");
    const StringView lines[] = {menu.View(),
                                "text-fix-ids: 1 text ids, 1 changes (preview; nothing was "
                                "saved)\n"};
    const String expected = Lines(Span<const StringView>(lines));
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(), captured) ==
          TextFixIdsCommandSuccess);
    CHECK(captured.out.View() == expected.View());
    if (captured.out.View() != expected.View()) {
        Show(captured);
    }

    const StringView keep[] = {"--keep=/Engine/UI/Menu"};
    CapturedOutput kept;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(keep), kept) ==
          TextFixIdsCommandUsage);
    CHECK(kept.err.View().StartsWith(
        "text-fix-ids: '--keep=/Engine/UI/Menu' only shares text ids that are also metadata text "
        "ids; --keep does not apply\n",
        StringComparison::CaseSensitive));
    CHECK(kept.out.View().IsEmpty());
}

// 표준형이 아닌 에셋 문구 id(0 포함)는 (id, 에셋) 쌍마다 진단하고 계획을 내지 않는다(종료 1).
TEST(TextFixIdsCommand_BadIdsMakeNoPlan) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    constexpr StringView ZeroId = "00000000-0000-0000-0000-000000000000";
    constexpr FakeText bad[] = {{"Not.An.Id", "Welcome", "title"}};
    constexpr FakeText zero[] = {{ZeroId, "Welcome", "title"}};
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(bad)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", CopyId, CopyFile,
         Span<const FakeText>(zero)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile, Span<const FakeText>(bad)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const FixArgs args(scratch);
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(), captured) ==
          TextFixIdsCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    constexpr StringView expected =
        "Engine/Content/UI/MenuCopy.rasset: error: asset text id "
        "'00000000-0000-0000-0000-000000000000' of /Engine/UI/MenuCopy is not a non-zero text id "
        "in the standard form (36 lowercase characters with hyphens)\n"
        "Engine/Content/UI/Menu.rasset: error: asset text id 'Not.An.Id' of /Engine/UI/Menu is not "
        "a non-zero text id in the standard form (36 lowercase characters with hyphens)\n"
        "Content/Shop.rasset: error: asset text id 'Not.An.Id' of /Game/Shop is not a non-zero "
        "text id in the standard form (36 lowercase characters with hyphens)\n"
        "text-fix-ids: 3 errors in the asset texts; no plan was made\n";
    CHECK(captured.err.View() == expected);
    if (captured.err.View() != expected) {
        Show(captured);
    }
}

// 한 묶음에서 바뀔 두 에셋이 같은 AssetId(파일 복사본)면 새 id가 다시 같아지므로 뒤 에셋 자리를
// 진단하고 계획을 내지 않는다. 남는 에셋과 같은 AssetId는 괜찮다.
TEST(TextFixIdsCommand_SameAssetIdMakesNoPlan) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    const FakeAsset copies[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(MenuTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", CopyId, CopyFile,
         Span<const FakeText>(CopyTexts)},
        {TextSyncAssetMount::Game, "/Game/Shop", CopyId, ShopFile,
         Span<const FakeText>(SharedShopTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(copies));
    const FixArgs args(scratch);
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(), captured) ==
          TextFixIdsCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    constexpr StringView expected =
        "Content/Shop.rasset: error: /Game/Shop has the same AssetId "
        "0b000000-0000-0000-0000-000000000022 as /Engine/UI/MenuCopy; run asset-fix-duplicate-id "
        "on one of them first (it also gives its asset texts new ids)\n"
        "text-fix-ids: 1 errors in the asset texts; no plan was made\n";
    CHECK(captured.err.View() == expected);
    if (captured.err.View() != expected) {
        Show(captured);
    }

    // 남는 /Engine/UI/Menu와 같은 AssetId인 복사본은 계획에 든다.
    const FakeAsset keptCopy[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(MenuTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", MenuId, CopyFile,
         Span<const FakeText>(CopyTexts)},
    };
    FakeAssetSource keptSource(scratch, Span<const FakeAsset>(keptCopy));
    const String copy = ChangeLine(ShownCopyFile, TextA, "/Engine/UI/MenuCopy", MenuId,
                                   "shared with /Engine/UI/Menu");
    const StringView lines[] = {copy.View(),
                                "text-fix-ids: 1 text ids, 1 changes (preview; nothing was "
                                "saved)\n"};
    const String planned = Lines(Span<const StringView>(lines));
    CapturedOutput kept;
    CHECK(RunFixWith(registry.types, keptSource, args, Span<const StringView>(), kept) ==
          TextFixIdsCommandSuccess);
    CHECK(kept.out.View() == planned.View());
}

// 메타데이터 모으기 오류(등록되지 않은 type)면 진단(text-fix-ids host)과 계획 없음이고 에셋을
// 열거하지 않는다.
TEST(TextFixIdsCommand_MetadataErrorsMakeNoPlan) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    AddMetaModule(scratch);
    FakeAssetSource source(scratch, Span<const FakeAsset>());
    const FixArgs args(scratch);
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(), captured) ==
          TextFixIdsCommandFailed);
    CHECK(captured.out.View().IsEmpty());
    constexpr StringView expected =
        "Engine/Source/Runtime/Beta/Beta.rocksids.json: error: type "
        "'rocks::reflection_fixture::EditorMetaMode' of module Beta is not registered; the "
        "text-fix-ids host must load every reflection module\n"
        "text-fix-ids: 1 errors in the reflection metadata; no plan was made\n";
    CHECK(captured.err.View() == expected);
    if (captured.err.View() != expected) {
        Show(captured);
    }

    CHECK(source.lists == 0);
}

// 모으지 못한 에셋이 있거나 코드 문구 lexer 오류면 계획을 내지 않는다(종료 1).
TEST(TextFixIdsCommand_FailuresMakeNoPlan) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    const FakeAsset broken[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(MenuTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", CopyId, CopyFile,
         Span<const FakeText>(CopyTexts), ErrorCode::CorruptData, "bad body"},
    };
    FakeAssetSource failing(scratch, Span<const FakeAsset>(broken));
    const FixArgs args(scratch);
    CapturedOutput gathered;
    CHECK(RunFixWith(registry.types, failing, args, Span<const StringView>(), gathered) ==
          TextFixIdsCommandFailed);
    CHECK(gathered.err.View().EndsWith(
        "text-fix-ids: 1 assets could not be gathered; no plan was made\n",
        StringComparison::CaseSensitive));
    CHECK(gathered.err.View().Contains("could not be gathered (CorruptData): bad body\n"));
    CHECK(gathered.out.View().IsEmpty());

    scratch.Write("Engine/Source/Runtime/Ui/Ui.Build.cs", "// rules\n");
    scratch.Write("Engine/Source/Runtime/Ui/Private/Bad.cpp", "auto b = Loc(name, \"x\");\n");
    FakeAssetSource listing(scratch, Span<const FakeAsset>(broken));
    CapturedOutput scanned;
    CHECK(RunFixWith(registry.types, listing, args, Span<const StringView>(), scanned) ==
          TextFixIdsCommandFailed);
    CHECK(scanned.err.View().EndsWith(
        "text-fix-ids: 1 errors in code texts or module descriptors; no plan was made\n",
        StringComparison::CaseSensitive));
    CHECK(listing.lists == 0);
}

// context는 types와 assets가 둘 다 있는 TextSyncCommandContext여야 한다(아니면 InvalidArgument).
TEST(TextFixIdsCommand_ContextNeedsTypesAndAssets) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    FakeAssetSource source(scratch, Span<const FakeAsset>());
    const FixArgs args(scratch);
    const StringView rootOnly[] = {args.root.View()};
    TextSyncCommandContext noAssets{&registry.types, nullptr};
    TextSyncCommandContext noTypes{nullptr, &source};
    TextSyncCommandContext* const contexts[] = {nullptr, &noAssets, &noTypes};
    for (TextSyncCommandContext* context : contexts) {
        CapturedOutput captured;
        ErrorCode error = ErrorCode::None;
        CHECK(RunFix(context, Span<const StringView>(rootOnly), captured, &error) == FixNotRun);
        CHECK(error == ErrorCode::InvalidArgument);
        CHECK(captured.out.View().IsEmpty());
        CHECK(captured.err.View().IsEmpty());
    }

    // 출력 함수가 없으면 InvalidArgument다.
    TextSyncCommandContext context{&registry.types, &source};
    CommandletOutput silent{nullptr, nullptr};
    auto ran = RunTextFixIdsCommand(&context, Span<const StringView>(rootOnly), silent);
    CHECK(!ran);
    CHECK(!ran && ran.Error() == ErrorCode::InvalidArgument);
    CHECK(source.lists == 0);
}

// --apply 시험의 에셋이다: TextA는 MenuCopy·Shop, TextB는 Menu·MenuCopy가 쓴다.
constexpr FakeText ApplyMenuTexts[] = {{TextB, "Shop", "caption"}};
constexpr FakeText ApplyCopyTexts[] = {{TextB, "Shop", "caption"}, {TextA, "Welcome", "title"}};

struct ApplyAssets {
    const FakeAsset assets[3] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(ApplyMenuTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/MenuCopy", CopyId, CopyFile,
         Span<const FakeText>(ApplyCopyTexts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile,
         Span<const FakeText>(SharedShopTexts)},
    };
};

// --apply는 에셋마다 writer를 한 번 부른다(에셋 차례, entry는 공급의 경로·id·파일, id 목록은
// GuidLess 순). 저장한 바뀜 줄은 "changed"이고 끝줄은 저장 수다. `--keep`으로 한 에셋에 두 id가
// 모이면 한 번에 둘을 넘긴다.
TEST(TextFixIdsCommand_ApplySavesEachAsset) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    const ApplyAssets fixture;
    FakeAssetSource source(scratch, Span<const FakeAsset>(fixture.assets));
    const FixArgs args(scratch);

    // writer가 있어도 --apply가 없으면 미리보기다(writer를 부르지 않는다).
    FakeAssetWriter idle;
    CapturedOutput preview;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(), preview, &idle) ==
          TextFixIdsCommandSuccess);
    const String previewCopy = ChangeLine(ShownCopyFile, TextB, "/Engine/UI/MenuCopy", CopyId,
                                          "shared with /Engine/UI/Menu");
    const String previewShop =
        ChangeLine(ShownShopFile, TextA, "/Game/Shop", ShopId, "shared with /Engine/UI/MenuCopy");
    const StringView previewLines[] = {previewShop.View(), previewCopy.View(),
                                       "text-fix-ids: 2 text ids, 2 changes (preview; nothing was "
                                       "saved)\n"};
    const String previewExpected = Lines(Span<const StringView>(previewLines));
    CHECK(preview.out.View() == previewExpected.View());
    if (preview.out.View() != previewExpected.View()) {
        Show(preview);
    }

    CHECK(idle.writes.IsEmpty());

    FakeAssetWriter writer;
    const StringView apply[] = {"--apply"};
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(apply), captured,
                     &writer) == TextFixIdsCommandSuccess);
    const String copy = ChangeLine(ShownCopyFile, TextB, "/Engine/UI/MenuCopy", CopyId,
                                   "shared with /Engine/UI/Menu", "changed");
    const String shop = ChangeLine(ShownShopFile, TextA, "/Game/Shop", ShopId,
                                   "shared with /Engine/UI/MenuCopy", "changed");
    const StringView lines[] = {copy.View(), shop.View(),
                                "text-fix-ids: 2 text ids, 2 changes saved in 2 assets; run "
                                "text-sync to update the source files\n"};
    const String expected = Lines(Span<const StringView>(lines));
    CHECK(captured.out.View() == expected.View());
    CHECK(captured.err.View().IsEmpty());
    if (captured.out.View() != expected.View()) {
        Show(captured);
    }

    CHECK(writer.writes.Size() == 2);
    if (writer.writes.Size() == 2) {
        const String copyFile = scratch.Path(CopyFile);
        CHECK(writer.writes[0].path.View() == "/Engine/UI/MenuCopy");
        CHECK(writer.writes[0].id == FixGuid(CopyId));
        CHECK(writer.writes[0].file.View() == copyFile.View());
        CHECK(writer.writes[0].ids.Size() == 1);
        CHECK(!writer.writes[0].ids.IsEmpty() && writer.writes[0].ids[0] == FixGuid(TextB));
        const String shopFile = scratch.Path(ShopFile);
        CHECK(writer.writes[1].path.View() == "/Game/Shop");
        CHECK(writer.writes[1].id == FixGuid(ShopId));
        CHECK(writer.writes[1].file.View() == shopFile.View());
        CHECK(writer.writes[1].ids.Size() == 1);
        CHECK(!writer.writes[1].ids.IsEmpty() && writer.writes[1].ids[0] == FixGuid(TextA));
    }

    // /Game/Shop을 남기면 MenuCopy 한 에셋에 TextA·TextB가 모인다(한 번, GuidLess 순).
    FakeAssetWriter together;
    const StringView keep[] = {"--apply", "--keep=/Game/Shop"};
    CapturedOutput kept;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(keep), kept, &together) ==
          TextFixIdsCommandSuccess);
    const String first = ChangeLine(ShownCopyFile, TextA, "/Engine/UI/MenuCopy", CopyId,
                                    "shared with /Game/Shop", "changed");
    const String second = ChangeLine(ShownCopyFile, TextB, "/Engine/UI/MenuCopy", CopyId,
                                     "shared with /Engine/UI/Menu", "changed");
    const StringView keptLines[] = {first.View(), second.View(),
                                    "text-fix-ids: 2 text ids, 2 changes saved in 1 assets; run "
                                    "text-sync to update the source files\n"};
    const String keptExpected = Lines(Span<const StringView>(keptLines));
    CHECK(kept.out.View() == keptExpected.View());
    if (kept.out.View() != keptExpected.View()) {
        Show(kept);
    }

    CHECK(together.writes.Size() == 1);
    if (together.writes.Size() == 1) {
        const Array<Guid>& ids = together.writes[0].ids;
        CHECK(ids.Size() == 2);
        CHECK(ids.Size() == 2 && GuidLess(ids[0], ids[1]));
        CHECK(ids.Size() == 2 && ids[0] == FixGuid(TextA) && ids[1] == FixGuid(TextB));
    }
}

// 바뀜이 없으면 writer를 부르지 않고 저장 끝줄이다. `--apply` 두 번은 사용법 오류다.
TEST(TextFixIdsCommand_ApplyWithoutChanges) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(MenuTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const FixArgs args(scratch);
    FakeAssetWriter writer;
    const StringView apply[] = {"--apply"};
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(apply), captured,
                     &writer) == TextFixIdsCommandSuccess);
    CHECK(captured.out.View() == "text-fix-ids: 0 text ids, 0 changes saved in 0 assets; run "
                                 "text-sync to update the source files\n");
    CHECK(writer.writes.IsEmpty());

    const StringView twice[] = {"--apply", "--apply"};
    CapturedOutput repeated;
    const usize listed = source.lists;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(twice), repeated,
                     &writer) == TextFixIdsCommandUsage);
    CHECK(repeated.err.View().StartsWith("text-fix-ids: the same --apply is given twice\n",
                                         StringComparison::CaseSensitive));
    CHECK(source.lists == listed);
}

// 못 쓴 에셋은 진단하고 남은 에셋을 계속 쓴다(실패 끝줄, 종료 1 — 이유가 비면 `: ` 꼬리가 없다).
// OutOfMemory는 명령 실패이고 남은 에셋을 쓰지 않는다(앞서 저장한 에셋의 줄은 남는다).
TEST(TextFixIdsCommand_ApplyContinuesAfterAFailure) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    const ApplyAssets fixture;
    FakeAssetSource source(scratch, Span<const FakeAsset>(fixture.assets));
    const FixArgs args(scratch);
    const StringView apply[] = {"--apply"};

    FakeAssetWriter writer;
    writer.failPath = "/Engine/UI/MenuCopy";
    writer.failure = ErrorCode::Busy;
    writer.failReason = "the package has unsaved edits";
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(apply), captured,
                     &writer) == TextFixIdsCommandFailed);
    const String shop = ChangeLine(ShownShopFile, TextA, "/Game/Shop", ShopId,
                                   "shared with /Engine/UI/MenuCopy", "changed");
    CHECK(captured.out.View() == shop.View());
    constexpr StringView expected =
        "Engine/Content/UI/MenuCopy.rasset: error: the text ids of asset /Engine/UI/MenuCopy could "
        "not be saved (Busy): the package has unsaved edits\n"
        "text-fix-ids: 1 assets could not be saved; 1 assets were saved\n";
    CHECK(captured.err.View() == expected);
    if (captured.err.View() != expected) {
        Show(captured);
    }

    // 실패 뒤 둘째 에셋도 entry를 그대로 받는다.
    CHECK(writer.writes.Size() == 2);
    if (writer.writes.Size() == 2) {
        const String shopFile = scratch.Path(ShopFile);
        CHECK(writer.writes[1].path.View() == "/Game/Shop");
        CHECK(writer.writes[1].id == FixGuid(ShopId));
        CHECK(writer.writes[1].file.View() == shopFile.View());
        CHECK(writer.writes[1].ids.Size() == 1 && writer.writes[1].ids[0] == FixGuid(TextA));
    }

    // 모두 실패하고 이유가 비면 진단에 `: ` 꼬리가 없다.
    FakeAssetWriter refusing;
    refusing.failAll = true;
    refusing.failure = ErrorCode::IoError;
    CapturedOutput refused;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(apply), refused,
                     &refusing) == TextFixIdsCommandFailed);
    CHECK(refused.out.View().IsEmpty());
    constexpr StringView refusedExpected =
        "Engine/Content/UI/MenuCopy.rasset: error: the text ids of asset /Engine/UI/MenuCopy could "
        "not be saved (IoError)\n"
        "Content/Shop.rasset: error: the text ids of asset /Game/Shop could not be saved "
        "(IoError)\n"
        "text-fix-ids: 2 assets could not be saved; 0 assets were saved\n";
    CHECK(refused.err.View() == refusedExpected);
    if (refused.err.View() != refusedExpected) {
        Show(refused);
    }

    CHECK(refusing.writes.Size() == 2);

    // 둘째 에셋의 OutOfMemory는 명령 실패다(첫 에셋의 저장 줄은 남는다).
    FakeAssetWriter starved;
    starved.failPath = "/Game/Shop";
    starved.failure = ErrorCode::OutOfMemory;
    CapturedOutput failed;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(apply), failed,
                     &starved) == TextFixIdsCommandFailed);
    const String copy = ChangeLine(ShownCopyFile, TextB, "/Engine/UI/MenuCopy", CopyId,
                                   "shared with /Engine/UI/Menu", "changed");
    CHECK(failed.out.View() == copy.View());
    CHECK(failed.err.View() == "text-fix-ids: failed (OutOfMemory)\n");
    if (failed.out.View() != copy.View()) {
        Show(failed);
    }

    CHECK(starved.writes.Size() == 2);
}

// 계획 오류(표준형이 아닌 id·`--keep` 오류)가 있으면 writer를 부르지 않는다.
TEST(TextFixIdsCommand_ApplyNeedsACleanPlan) {
    FakeAssetRegistry registry;
    CommandScratch scratch;
    MakeFixRepository(scratch);
    constexpr FakeText bad[] = {{"Not.An.Id", "Welcome", "title"}};
    const FakeAsset broken[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu", MenuId, MenuFile,
         Span<const FakeText>(bad)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, ShopFile, Span<const FakeText>(bad)},
    };
    FakeAssetSource brokenSource(scratch, Span<const FakeAsset>(broken));
    const FixArgs args(scratch);
    const StringView apply[] = {"--apply"};
    FakeAssetWriter writer;
    CapturedOutput captured;
    CHECK(RunFixWith(registry.types, brokenSource, args, Span<const StringView>(apply), captured,
                     &writer) == TextFixIdsCommandFailed);
    CHECK(captured.err.View().EndsWith(
        "text-fix-ids: 2 errors in the asset texts; no plan was made\n",
        StringComparison::CaseSensitive));
    CHECK(writer.writes.IsEmpty());

    const ApplyAssets fixture;
    FakeAssetSource source(scratch, Span<const FakeAsset>(fixture.assets));
    const StringView keep[] = {"--apply", "--keep=/Engine/Gone"};
    CapturedOutput kept;
    CHECK(RunFixWith(registry.types, source, args, Span<const StringView>(keep), kept, &writer) ==
          TextFixIdsCommandUsage);
    CHECK(kept.out.View().IsEmpty());
    CHECK(writer.writes.IsEmpty());
}

} // namespace text_fix_ids_command_tests_file
