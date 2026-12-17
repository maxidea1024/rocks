#include "TextToolTestSupport.h"

#include <Core/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <LocalizationTools/TextSync.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <Core/Text/Path.h>
#include <Object/TypeRegistry.h>
#include <Platform/Path.h>

// text-sync 에셋 공급 연결(Docs/Design/Localization 7.3절 "LZ5c3d1 구현 규칙", 10장 "text-sync 에셋
// 공급 연결"): 가짜 TextSyncAssetSource로 마운트마다 루트·domain(`_Root`·첫 구성 요소), 공급이 받은
// Content 폴더와 asset 글자, 경로 순 모으기, 끝줄, 두 번째 실행·--check, 플러그인 루트의 남은
// Assets 파일 지움, 모으기 실패의 진단과 파일 그대로, 열거·할당 실패, 메타데이터 오류면 공급을
// 부르지 않음, 공급 계약 위반, 공급 없는 context의 Keep.
using namespace rocks;

namespace text_sync_asset_command_tests_file {

using namespace rocks::texttooltest;

namespace {

constexpr StringView AssetToday = "--date=2026-12-18";
// 명령이 Result 실패로 끝났을 때 RunAssetCommand가 돌려주는 값이다(종료 코드가 아니다).
constexpr int32 AssetCommandNotRun = -1;

constexpr StringView TitleId = "0b000000-0000-0000-0000-000000000001";
constexpr StringView HeroId = "0b000000-0000-0000-0000-000000000002";
constexpr StringView ButtonId = "0b000000-0000-0000-0000-000000000003";
constexpr StringView ShopId = "0b000000-0000-0000-0000-000000000004";

constexpr StringView TextA = "0c000000-0000-0000-0000-00000000000a";
constexpr StringView TextB = "0c000000-0000-0000-0000-00000000000b";
constexpr StringView TextC = "0c000000-0000-0000-0000-00000000000c";
constexpr StringView TextD = "0c000000-0000-0000-0000-00000000000d";

constexpr StringView EngineAssets = "Engine/Content/Localization/en/Assets";
constexpr StringView ProjectFolder = "Proj";
// 플러그인 루트의 남은 에셋 원문 파일이다(플러그인은 에셋 마운트가 없다).
constexpr StringView PluginOldAssets =
    "Engine/Plugins/Zed/Content/Localization/en/Assets/Old.json5";
constexpr StringView PluginOldBytes = "{\n"
                                      "  \"format\": 1,\n"
                                      "  \"culture\": \"en\",\n"
                                      "  \"domain\": \"Old\",\n"
                                      "  \"texts\": {}\n"
                                      "}\n";

// 에셋 하나의 문구 자리다.
struct FakeText {
    StringView key;
    StringView source;
    StringView field;
};

// 가짜 공급의 에셋 하나다. file은 시험 폴더 기준 상대 경로다. failure가 None이 아니면 모으기가 그
// 오류(이유 reason)로 실패한다.
struct FakeAsset {
    TextSyncAssetMount mount;
    StringView path;
    StringView id;
    StringView file;
    Span<const FakeText> texts;
    ErrorCode failure = ErrorCode::None;
    StringView reason{};
};

// 정한 에셋을 열거하고 모으는 가짜 공급이다. 받은 인자(Content 폴더·asset 글자·모은 경로 순)를
// 기록한다.
class FakeAssetSource final : public TextSyncAssetSource {
public:
    FakeAssetSource(const CommandScratch& scratch, Span<const FakeAsset> assets) noexcept
        : contentFolders(TextAllocator()), gathered(TextAllocator()), scratch_(scratch),
          assets_(assets) {
    }

    Result<void> ListAssets(TextSyncAssetMount mount, StringView contentFolder,
                            Array<TextSyncAssetEntry>& out) noexcept override {
        ++lists;
        String folder(TextAllocator());
        CHECK(folder.TryAssign(contentFolder));
        CHECK(contentFolders.TryPushBack(Move(folder)));
        if (listFailure != ErrorCode::None && mount == listFailureMount) {
            return Result<void>::Failure(listFailure);
        }

        out.Clear();
        for (const FakeAsset& asset : assets_) {
            if (asset.mount != mount) {
                continue;
            }

            TextSyncAssetEntry entry;
            CHECK(entry.path.TryAssign(asset.path));
            auto id = TryParseGuid(asset.id);
            CHECK(id);
            entry.id = id ? id.Value() : Guid{};
            const String file = scratch_.Path(asset.file);
            CHECK(entry.file.TryAssign(file.View()));
            CHECK(out.TryPushBack(Move(entry)));
        }

        return Result<void>::Success();
    }

    Result<void> GatherAsset(const TextSyncAssetEntry& entry, StringView asset,
                             AssetTextGatherResult& out, String& reason) noexcept override {
        String used(TextAllocator());
        CHECK(used.TryAssign(asset));
        CHECK(gathered.TryPushBack(Move(used)));
        out.texts.Clear();
        out.codeTexts.Clear();
        for (const FakeAsset& fake : assets_) {
            if (fake.path != entry.path.View()) {
                continue;
            }

            if (fake.failure != ErrorCode::None) {
                CHECK(reason.TryAssign(fake.reason));
                return Result<void>::Failure(fake.failure);
            }

            for (const FakeText& text : fake.texts) {
                TextSyncText added;
                CHECK(added.key.TryAssign(text.key));
                CHECK(added.source.TryAssign(text.source));
                CHECK(added.asset.TryAssign(wrongAsset ? StringView("/Engine/Other") : asset));
                CHECK(added.field.TryAssign(text.field));
                CHECK(added.file.TryAssign(wrongFile ? StringView("Other.rasset")
                                                     : entry.file.View()));
                CHECK(out.texts.TryPushBack(Move(added)));
            }

            // 코드 문구 자리는 이 단계가 버린다(LZ5c3e).
            AssetCodeTextUse code;
            CHECK(code.key.TryAssign("Game.Start"));
            CHECK(code.field.TryAssign("start"));
            CHECK(out.codeTexts.TryPushBack(Move(code)));
            return Result<void>::Success();
        }

        CHECK(false);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    usize lists = 0;
    // listFailureMount의 열거가 이 오류로 실패한다(None이면 실패하지 않는다).
    ErrorCode listFailure = ErrorCode::None;
    TextSyncAssetMount listFailureMount = TextSyncAssetMount::Engine;
    // 문구의 asset·file을 받은 값과 다르게 채운다(공급 계약 위반).
    bool wrongAsset = false;
    bool wrongFile = false;
    Array<String> contentFolders;
    // 모은 순서의 asset 글자다.
    Array<String> gathered;

private:
    const CommandScratch& scratch_;
    Span<const FakeAsset> assets_;
};

// 등록부(타입 없음 — 귀속 파일이 없으면 메타데이터 문구는 없다)다.
struct AssetCommandRegistry {
    AssetCommandRegistry() : types(allocator) {
    }

    SystemAllocator allocator;
    TypeRegistry types;
};

// 엔진 폴더와 플러그인 Zed(남은 에셋 파일 Old 하나), 프로젝트 폴더다.
void MakeAssetRepository(const CommandScratch& scratch) {
    scratch.MakeFolder("Engine/Config");
    scratch.Write("Engine/Plugins/Zed/Zed.rocksplugin", "{}\n");
    scratch.Write(PluginOldAssets, PluginOldBytes);
    scratch.MakeFolder(ProjectFolder);
}

// 명령을 부르고 종료 코드를 돌려준다(Result 실패면 error에 둔다).
int32 RunAssetCommand(TypeRegistry& types, TextSyncAssetSource* assets, Span<const StringView> args,
                      CapturedOutput& captured, ErrorCode* error = nullptr) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    TextSyncCommandContext context{&types, assets};
    auto ran = RunTextSyncCommand(&context, args, output);
    if (error != nullptr) {
        *error = ran ? ErrorCode::None : ran.Error();
    } else {
        CHECK(ran);
    }

    return ran ? ran.Value() : AssetCommandNotRun;
}

// 끝줄이다(공급이 있을 때 — 코드 모듈·메타데이터 문구 없음).
String AssetSummary(usize assets, usize texts, usize written, usize removed) {
    auto line = TryFormat(TextAllocator(),
                          "text-sync: 0 modules, 0 texts, 0 metadata texts, {} assets, {} asset "
                          "texts, {} written, {} removed\n",
                          assets, texts, written, removed);
    CHECK(line);
    return Move(line.Value());
}

// `<경로> <id>` asset 글자다.
String AssetText(StringView path, StringView id) {
    auto text = TryFormat(TextAllocator(), "{} {}", path, id);
    CHECK(text);
    return Move(text.Value());
}

// 시험 폴더 아래 relative의 절대 경로다(명령이 공급에 주는 contentFolder와 같은 계산 — 시험 폴더는
// 작업 폴더 기준 상대 경로다).
String AbsoluteScratchPath(const CommandScratch& scratch, StringView relative) {
    char working[4096];
    usize bytes = 0;
    CHECK(platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                         sizeof(working), bytes));
    const String path = scratch.Path(relative);
    auto absolute = Path::MakeAbsolute(TextAllocator(), StringView(working, bytes), path.View());
    CHECK(absolute);
    return absolute ? Move(absolute.Value()) : String(TextAllocator());
}

// folder 아래 파일 경로(`<folder>/<name>`)다.
String Under(StringView folder, StringView name) {
    auto path = TryFormat(TextAllocator(), "{}/{}", folder, name);
    CHECK(path);
    return Move(path.Value());
}

constexpr FakeText TitleTexts[] = {{TextA, "Welcome", "title"}};
constexpr FakeText HeroTexts[] = {{TextB, "Hero", "label"}};
// 같은 에셋 같은 원문의 두 자리는 따로 센다(파일 항목은 하나).
constexpr FakeText ButtonTexts[] = {{TextC, "Press", "lines[1]"}, {TextC, "Press", "lines[0]"}};
constexpr FakeText ShopTexts[] = {{TextD, "Shop", "Panel:caption"}};

} // namespace

TEST(TextSyncAssetCommand_WritesAssetFilesPerMount) {
    AssetCommandRegistry registry;
    CommandScratch scratch;
    MakeAssetRepository(scratch);
    // 공급은 정렬하지 않은 순서로 준다.
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Menu/Title", TitleId,
         "Engine/Content/UI/Menu/Title.rasset", Span<const FakeText>(TitleTexts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset",
         Span<const FakeText>(ShopTexts)},
        {TextSyncAssetMount::Engine, "/Engine/Hero", HeroId, "Engine/Content/Hero.rasset",
         Span<const FakeText>(HeroTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/Button", ButtonId,
         "Engine/Content/UI/Button.rasset", Span<const FakeText>(ButtonTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const String root = RootArgument(scratch);
    const String project = RootArgument(scratch, "--project=", ProjectFolder);
    const StringView args[] = {root.View(), project.View(), AssetToday};
    CapturedOutput first;
    CHECK(RunAssetCommand(registry.types, &source, Span<const StringView>(args), first) ==
          TextSyncCommandSuccess);
    CHECK(first.err.View().IsEmpty());
    CHECK(first.out.View().Contains("wrote Engine/Content/Localization/en/Assets/UI.json5\n"));
    CHECK(first.out.View().Contains("wrote Engine/Content/Localization/en/Assets/_Root.json5\n"));
    CHECK(first.out.View().Contains("wrote Content/Localization/en/Assets/_Root.json5\n"));
    CHECK(first.out.View().Contains(
        "removed Engine/Plugins/Zed/Content/Localization/en/Assets/Old.json5\n"));
    CHECK(first.out.View().EndsWith(AssetSummary(4, 5, 3, 1).View(),
                                    StringComparison::CaseSensitive));

    // 공급은 마운트마다 그 루트의 Content 폴더를 받고, 에셋을 마운트 순·경로 byte 순으로 모은다.
    CHECK(source.lists == 2);
    CHECK(source.contentFolders.Size() == 2);
    if (source.contentFolders.Size() == 2) {
        CHECK(source.contentFolders[0].View() ==
              AbsoluteScratchPath(scratch, "Engine/Content").View());
        CHECK(source.contentFolders[1].View() ==
              AbsoluteScratchPath(scratch, "Proj/Content").View());
    }

    const String order[] = {
        AssetText("/Engine/Hero", HeroId), AssetText("/Engine/UI/Button", ButtonId),
        AssetText("/Engine/UI/Menu/Title", TitleId), AssetText("/Game/Shop", ShopId)};
    CHECK(source.gathered.Size() == 4);
    for (usize index = 0; index < source.gathered.Size() && index < 4; ++index) {
        CHECK(source.gathered[index].View() == order[index].View());
    }

    // 깊은 폴더는 첫 구성 요소(UI), 마운트 바로 아래는 _Root다. 같은 에셋 같은 원문의 두 자리는
    // 항목 하나(byte 순 첫 자리)다.
    const String ui = scratch.Read(Under(EngineAssets, "UI.json5").View());
    CHECK(ui.View().StartsWith(TextSyncAssetsGeneratedComment, StringComparison::CaseSensitive));
    CHECK(ui.View().Contains("      \"source\": \"Press\",\n"
                             "      \"asset\": \"/Engine/UI/Button "
                             "0b000000-0000-0000-0000-000000000003\",\n"
                             "      \"field\": \"lines[0]\"\n"));
    CHECK(ui.View().Contains("      \"source\": \"Welcome\",\n"
                             "      \"asset\": \"/Engine/UI/Menu/Title "
                             "0b000000-0000-0000-0000-000000000001\",\n"
                             "      \"field\": \"title\"\n"));
    CHECK(!ui.View().Contains(TextB));
    const String engineRoot = scratch.Read(Under(EngineAssets, "_Root.json5").View());
    CHECK(engineRoot.View().Contains("\"asset\": \"/Engine/Hero "
                                     "0b000000-0000-0000-0000-000000000002\""));
    const String projectRoot = scratch.Read("Proj/Content/Localization/en/Assets/_Root.json5");
    CHECK(projectRoot.View().Contains("\"asset\": \"/Game/Shop "
                                      "0b000000-0000-0000-0000-000000000004\""));
    CHECK(projectRoot.View().Contains("\"field\": \"Panel:caption\""));
    CHECK(scratch.Read(PluginOldAssets).View() == "<missing>");

    // 두 번째 실행과 --check는 바뀜이 없다.
    CapturedOutput second;
    CHECK(RunAssetCommand(registry.types, &source, Span<const StringView>(args), second) ==
          TextSyncCommandSuccess);
    CHECK(second.err.View().IsEmpty());
    CHECK(second.out.View() == AssetSummary(4, 5, 0, 0).View());
    const StringView checkArgs[] = {root.View(), project.View(), AssetToday, "--check"};
    CapturedOutput same;
    CHECK(RunAssetCommand(registry.types, &source, Span<const StringView>(checkArgs), same) ==
          TextSyncCommandSuccess);
    CHECK(same.out.View() == AssetSummary(4, 5, 0, 0).View());
}

TEST(TextSyncAssetCommand_EngineOnlyAsksOneMount) {
    AssetCommandRegistry registry;
    CommandScratch scratch;
    MakeAssetRepository(scratch);
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/Hero", HeroId, "Engine/Content/Hero.rasset",
         Span<const FakeText>(HeroTexts)},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset",
         Span<const FakeText>(ShopTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), AssetToday};
    CapturedOutput captured;
    CHECK(RunAssetCommand(registry.types, &source, Span<const StringView>(args), captured) ==
          TextSyncCommandSuccess);
    CHECK(captured.err.View().IsEmpty());
    CHECK(source.lists == 1);
    CHECK(source.gathered.Size() == 1);
    CHECK(captured.out.View().EndsWith(AssetSummary(1, 1, 1, 1).View(),
                                       StringComparison::CaseSensitive));
    CHECK(scratch.Read("Proj/Content/Localization/en/Assets/_Root.json5").View() == "<missing>");
}

TEST(TextSyncAssetCommand_GatherFailuresChangeNothing) {
    AssetCommandRegistry registry;
    CommandScratch scratch;
    MakeAssetRepository(scratch);
    const FakeAsset good[] = {
        {TextSyncAssetMount::Engine, "/Engine/Hero", HeroId, "Engine/Content/Hero.rasset",
         Span<const FakeText>(HeroTexts)},
        {TextSyncAssetMount::Engine, "/Engine/UI/Button", ButtonId,
         "Engine/Content/UI/Button.rasset", Span<const FakeText>(ButtonTexts)},
    };
    // ko 언어 폴더가 있으면 첫 실행이 `ko/Assets/UI.json5`(새 키)를 만든다.
    scratch.MakeFolder("Engine/Content/Localization/ko");
    FakeAssetSource first(scratch, Span<const FakeAsset>(good));
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), AssetToday};
    CapturedOutput wrote;
    CHECK(RunAssetCommand(registry.types, &first, Span<const StringView>(args), wrote) ==
          TextSyncCommandSuccess);
    const String uiPath = Under(EngineAssets, "UI.json5");
    const String before = scratch.Read(uiPath.View());
    CHECK(before.View().Contains(TextC));
    constexpr StringView KoUi = "Engine/Content/Localization/ko/Assets/UI.json5";
    constexpr StringView KoRetired = "Engine/Content/Localization/ko/Assets/Retired.json5";
    const String koBefore = scratch.Read(KoUi);
    CHECK(koBefore.View().Contains(TextC));

    // 두 에셋이 실패하면(이유가 있는 것·없는 것) 모든 에셋을 본 뒤 진단과 끝줄, 파일은 그대로다
    // (Button 문구가 Retired로 가지 않는다).
    const FakeAsset failing[] = {
        {TextSyncAssetMount::Engine, "/Engine/UI/Button", ButtonId,
         "Engine/Content/UI/Button.rasset", Span<const FakeText>(ButtonTexts),
         ErrorCode::Unsupported, "the package was saved by a newer engine"},
        {TextSyncAssetMount::Engine, "/Engine/Hero", HeroId, "Engine/Content/Hero.rasset",
         Span<const FakeText>(HeroTexts), ErrorCode::CorruptData, StringView()},
        {TextSyncAssetMount::Engine, "/Engine/Zone", TitleId, "Engine/Content/Zone.rasset",
         Span<const FakeText>(TitleTexts)},
    };
    FakeAssetSource second(scratch, Span<const FakeAsset>(failing));
    CapturedOutput failed;
    CHECK(RunAssetCommand(registry.types, &second, Span<const StringView>(args), failed) ==
          TextSyncCommandFailed);
    CHECK(failed.out.View().IsEmpty());
    CHECK(failed.err.View() ==
          "Engine/Content/Hero.rasset: error: the texts of asset /Engine/Hero could not be "
          "gathered (CorruptData)\n"
          "Engine/Content/UI/Button.rasset: error: the texts of asset /Engine/UI/Button could not "
          "be gathered (Unsupported): the package was saved by a newer engine\n"
          "text-sync: 2 assets could not be gathered; no file was changed\n");
    CHECK(second.gathered.Size() == 3);
    CHECK(scratch.Read(uiPath.View()).View() == before.View());
    CHECK(scratch.Read(KoUi).View() == koBefore.View());
    CHECK(scratch.Read(KoRetired).View() == "<missing>");

    // 열거 실패와 모으기 할당 실패는 명령 실패 줄이다.
    FakeAssetSource listing(scratch, Span<const FakeAsset>(good));
    listing.listFailure = ErrorCode::WrongContext;
    CapturedOutput listed;
    CHECK(RunAssetCommand(registry.types, &listing, Span<const StringView>(args), listed) ==
          TextSyncCommandFailed);
    CHECK(listed.err.View() == "text-sync: failed (WrongContext)\n");
    CHECK(listing.gathered.IsEmpty());

    // Engine을 다 모은 뒤 Game 열거가 실패해도 아무 파일도 쓰지 않는다.
    const String project = RootArgument(scratch, "--project=", ProjectFolder);
    const StringView projectArgs[] = {root.View(), project.View(), AssetToday};
    FakeAssetSource late(scratch, Span<const FakeAsset>(good));
    late.listFailure = ErrorCode::WrongContext;
    late.listFailureMount = TextSyncAssetMount::Game;
    CapturedOutput lateOut;
    CHECK(RunAssetCommand(registry.types, &late, Span<const StringView>(projectArgs), lateOut) ==
          TextSyncCommandFailed);
    CHECK(lateOut.err.View() == "text-sync: failed (WrongContext)\n");
    CHECK(lateOut.out.View().IsEmpty());
    CHECK(late.gathered.Size() == 2);
    CHECK(scratch.Read(uiPath.View()).View() == before.View());
    CHECK(scratch.Read(KoUi).View() == koBefore.View());

    const FakeAsset memory[] = {
        {TextSyncAssetMount::Engine, "/Engine/Hero", HeroId, "Engine/Content/Hero.rasset",
         Span<const FakeText>(HeroTexts), ErrorCode::OutOfMemory, "ignored"},
    };
    FakeAssetSource exhausted(scratch, Span<const FakeAsset>(memory));
    CapturedOutput oom;
    CHECK(RunAssetCommand(registry.types, &exhausted, Span<const StringView>(args), oom) ==
          TextSyncCommandFailed);
    CHECK(oom.err.View() == "text-sync: failed (OutOfMemory)\n");
    CHECK(scratch.Read(uiPath.View()).View() == before.View());
}

TEST(TextSyncAssetCommand_MetadataErrorsSkipAssets) {
    AssetCommandRegistry registry;
    CommandScratch scratch;
    MakeAssetRepository(scratch);
    scratch.Write("Engine/Source/Runtime/Beta/Beta.Build.cs", "// rules\n");
    scratch.Write("Engine/Source/Runtime/Beta/Beta.rocksids.json", "{}\n");
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine, "/Engine/Hero", HeroId, "Engine/Content/Hero.rasset",
         Span<const FakeText>(HeroTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), AssetToday};
    CapturedOutput captured;
    CHECK(RunAssetCommand(registry.types, &source, Span<const StringView>(args), captured) ==
          TextSyncCommandFailed);
    CHECK(captured.err.View().EndsWith(
        "text-sync: 1 errors in the reflection metadata; no file was changed\n",
        StringComparison::CaseSensitive));
    CHECK(source.lists == 0);
    CHECK(source.gathered.IsEmpty());
}

TEST(TextSyncAssetCommand_SourceContractViolations) {
    AssetCommandRegistry registry;
    CommandScratch scratch;
    MakeAssetRepository(scratch);
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), AssetToday};
    constexpr StringView BadPaths[] = {"/Game/Hero", "/Engine/", "/Engine//Hero", "/Engine/UI/",
                                       "/EngineHero"};
    for (const StringView bad : BadPaths) {
        const FakeAsset assets[] = {
            {TextSyncAssetMount::Engine, bad, HeroId, "Engine/Content/Hero.rasset",
             Span<const FakeText>(HeroTexts)},
        };
        FakeAssetSource source(scratch, Span<const FakeAsset>(assets));
        CapturedOutput captured;
        ErrorCode error = ErrorCode::None;
        CHECK(RunAssetCommand(registry.types, &source, Span<const StringView>(args), captured,
                              &error) == AssetCommandNotRun);
        CHECK(error == ErrorCode::InvalidArgument);
        CHECK(source.gathered.IsEmpty());
        CHECK(captured.out.View().IsEmpty());
        CHECK(captured.err.View().IsEmpty());
    }

    // 같은 경로가 둘이다.
    const FakeAsset twice[] = {
        {TextSyncAssetMount::Engine, "/Engine/Hero", HeroId, "Engine/Content/Hero.rasset",
         Span<const FakeText>(HeroTexts)},
        {TextSyncAssetMount::Engine, "/Engine/Hero", TitleId, "Engine/Content/Hero2.rasset",
         Span<const FakeText>(TitleTexts)},
    };
    FakeAssetSource source(scratch, Span<const FakeAsset>(twice));
    CapturedOutput captured;
    ErrorCode error = ErrorCode::None;
    CHECK(RunAssetCommand(registry.types, &source, Span<const StringView>(args), captured,
                          &error) == AssetCommandNotRun);
    CHECK(error == ErrorCode::InvalidArgument);

    // 공급이 채운 문구의 asset·file이 받은 값과 다르다.
    const FakeAsset hero[] = {
        {TextSyncAssetMount::Engine, "/Engine/Hero", HeroId, "Engine/Content/Hero.rasset",
         Span<const FakeText>(HeroTexts)},
    };
    for (usize wrong = 0; wrong < 2; ++wrong) {
        FakeAssetSource mixed(scratch, Span<const FakeAsset>(hero));
        mixed.wrongAsset = wrong == 0;
        mixed.wrongFile = wrong == 1;
        CapturedOutput mixedOut;
        ErrorCode mixedError = ErrorCode::None;
        CHECK(RunAssetCommand(registry.types, &mixed, Span<const StringView>(args), mixedOut,
                              &mixedError) == AssetCommandNotRun);
        CHECK(mixedError == ErrorCode::InvalidArgument);
        CHECK(mixedOut.out.View().IsEmpty());
        CHECK(mixedOut.err.View().IsEmpty());
    }

    CHECK(scratch.Read(Under(EngineAssets, "_Root.json5").View()).View() == "<missing>");
}

TEST(TextSyncAssetCommand_SourceWithoutTypesIsInvalid) {
    CommandScratch scratch;
    MakeAssetRepository(scratch);
    FakeAssetSource source(scratch, Span<const FakeAsset>());
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), AssetToday};
    CapturedOutput captured;
    CommandletOutput output{&CapturedOutput::Write, &captured};
    TextSyncCommandContext context{nullptr, &source};
    auto ran = RunTextSyncCommand(&context, Span<const StringView>(args), output);
    CHECK(!ran);
    CHECK(!ran && ran.Error() == ErrorCode::InvalidArgument);
    CHECK(source.lists == 0);
}

TEST(TextSyncAssetCommand_NoSourceKeepsAssetFiles) {
    AssetCommandRegistry registry;
    CommandScratch scratch;
    MakeAssetRepository(scratch);
    const String uiPath = Under(EngineAssets, "UI.json5");
    scratch.Write(uiPath.View(), "{}\n");
    const String root = RootArgument(scratch);
    const StringView args[] = {root.View(), AssetToday};
    CapturedOutput captured;
    CHECK(RunAssetCommand(registry.types, nullptr, Span<const StringView>(args), captured) ==
          TextSyncCommandSuccess);
    CHECK(captured.err.View().IsEmpty());
    CHECK(captured.out.View() ==
          "text-sync: 0 modules, 0 texts, 0 metadata texts, 0 written, 0 removed\n");
    CHECK(scratch.Read(uiPath.View()).View() == "{}\n");
    CHECK(scratch.Read(PluginOldAssets).View() == PluginOldBytes);
}

} // namespace text_sync_asset_command_tests_file
