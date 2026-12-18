#include "TextAssetSourceTestSupport.h"
#include "TextCheckTestSupport.h"
#include "TextToolTestSupport.h"

#include <LocalizationTools/TextCheckCommandlet.h>
#include <LocalizationTools/TextSyncAssetSource.h>
#include <LocalizationTools/TextSyncCommandlet.h>
#include <Object/TypeRegistry.h>

// text-check --assets(Docs/Design/Localization 6.5절 "LZ5d1 구현 규칙", 10장 "언어별 에셋 판
// 경로"): 옵션 없으면 줄 없음, 공급 없이 사용법 오류, 판 없음 0줄 보고, 언어별 있음/원본 수와
// 빠진 원본 목록(마운트·경로 순, 부모 언어 판, 대소문자 다른 원본 짝), 판 경로 오류(오류 수·종료
// 1, 마운트 따로), --strict에서도 빠진 판은 오류 아님, 논리 경로가 아닌 공급 경로.
namespace text_check_localized_asset_command_tests_file {

using namespace rocks;
using namespace rocks::texttooltest;
using namespace rocks::textassetsourcetest;
using rocks::textchecktest::Show;

namespace {

constexpr StringView LocalizedToday = "--date=2026-12-18";
constexpr StringView LocalizedProject = "Proj";
constexpr StringView LocalizedAssetsOption = "--assets";
// 명령이 Result 실패로 끝났을 때 돌려주는 값이다(종료 코드가 아니다).
constexpr int32 LocalizedNotRun = -1;

constexpr StringView TitleId = "0d000000-0000-0000-0000-000000000001";
constexpr StringView TitleJaId = "0d000000-0000-0000-0000-000000000002";
constexpr StringView IntroId = "0d000000-0000-0000-0000-000000000003";
constexpr StringView IntroKoId = "0d000000-0000-0000-0000-000000000004";
constexpr StringView IntroJaId = "0d000000-0000-0000-0000-000000000005";
constexpr StringView ShopId = "0d000000-0000-0000-0000-000000000006";
constexpr StringView ShopKoId = "0d000000-0000-0000-0000-000000000007";
constexpr StringView PlainId = "0d000000-0000-0000-0000-000000000008";
constexpr StringView BadIds[] = {
    "0d000000-0000-0000-0000-000000000011", "0d000000-0000-0000-0000-000000000012",
    "0d000000-0000-0000-0000-000000000013", "0d000000-0000-0000-0000-000000000014",
    "0d000000-0000-0000-0000-000000000015", "0d000000-0000-0000-0000-000000000016",
    "0d000000-0000-0000-0000-000000000017", "0d000000-0000-0000-0000-000000000018",
    "0d000000-0000-0000-0000-000000000019", "0d000000-0000-0000-0000-00000000001a",
};

// 엔진 모듈 Ui(Ui.Ok)가 있는 저장소와 프로젝트다(번역 언어 폴더 ja·ko-KR).
void MakeLocalizedRepository(const CommandScratch& scratch) {
    scratch.MakeFolder("Engine/Config");
    scratch.Write("Engine/Source/Runtime/Ui/Ui.Build.cs", "// rules\n");
    scratch.Write("Engine/Source/Runtime/Ui/Private/Ui.cpp", "auto o = Loc(\"Ui.Ok\", \"OK\");\n");
    scratch.MakeFolder("Proj/Source");
    scratch.MakeFolder("Engine/Content/Localization/ja");
    scratch.MakeFolder("Engine/Content/Localization/ko-KR");
}

// 루트·프로젝트 인자다.
struct LocalizedArgs {
    explicit LocalizedArgs(const CommandScratch& scratch)
        : root(RootArgument(scratch)),
          project(RootArgument(scratch, "--project=", LocalizedProject)) {
    }

    String root;
    String project;
};

// source로 text-sync를 돌린다(번역 파일을 코드에 맞춘다).
void SyncLocalized(TypeRegistry& types, TextSyncAssetSource& source, const LocalizedArgs& args) {
    const StringView syncArgs[] = {args.root.View(), args.project.View(), LocalizedToday};
    CapturedOutput captured;
    CommandletOutput output{&CapturedOutput::Write, &captured};
    TextSyncCommandContext context{&types, &source};
    auto ran = RunTextSyncCommand(&context, Span<const StringView>(syncArgs), output);
    CHECK(ran && ran.Value() == TextSyncCommandSuccess);
    if (!ran || ran.Value() != TextSyncCommandSuccess) {
        Show(captured);
    }
}

// text-check를 돌리고 종료 코드를 돌려준다(source가 null이면 context 없이). Result 실패면
// LocalizedNotRun이고 error에 둔다(error가 null이면 Result 실패는 시험 실패다).
int32 RunLocalizedCheck(TypeRegistry& types, TextSyncAssetSource* source,
                        Span<const StringView> checkArgs, CapturedOutput& captured,
                        ErrorCode* error) {
    CommandletOutput output{&CapturedOutput::Write, &captured};
    TextSyncCommandContext context{&types, source};
    auto ran = RunTextCheckCommand(source == nullptr ? nullptr : &context, checkArgs, output);
    if (error != nullptr) {
        *error = ran ? ErrorCode::None : ran.Error();
    } else {
        CHECK(ran);
    }

    return ran ? ran.Value() : LocalizedNotRun;
}

// Result 실패가 시험 실패인 RunLocalizedCheck다.
int32 RunLocalizedCheck(TypeRegistry& types, TextSyncAssetSource* source,
                        Span<const StringView> checkArgs, CapturedOutput& captured) {
    return RunLocalizedCheck(types, source, checkArgs, captured, nullptr);
}

// 저장소를 text-sync로 맞출지다.
enum class LocalizedSync : uint8 {
    Sync,
    Skip
};

// 공급 하나와 그 저장소다.
struct LocalizedScene {
    LocalizedScene(Span<const FakeAsset> assets, LocalizedSync sync)
        : source(scratch, assets), args(scratch) {
        MakeLocalizedRepository(scratch);
        if (sync == LocalizedSync::Sync) {
            SyncLocalized(registry.types, source, args);
        }
    }

    // 루트·프로젝트·--assets로 text-check를 돌린다.
    int32 Check(CapturedOutput& captured) {
        const StringView checkArgs[] = {args.root.View(), args.project.View(),
                                        LocalizedAssetsOption};
        return RunLocalizedCheck(registry.types, &source, Span<const StringView>(checkArgs),
                                 captured);
    }

    // 루트·프로젝트·--assets와 extra 인자 하나로 text-check를 돌린다.
    int32 Check(CapturedOutput& captured, StringView extra) {
        const StringView checkArgs[] = {args.root.View(), args.project.View(),
                                        LocalizedAssetsOption, extra};
        return RunLocalizedCheck(registry.types, &source, Span<const StringView>(checkArgs),
                                 captured);
    }

    FakeAssetRegistry registry;
    CommandScratch scratch;
    FakeAssetSource source;
    LocalizedArgs args;
};

// 원본 셋(엔진 Title, 게임 Intro·Shop)과 판 넷, 판 없는 원본 하나다. 게임 Intro의 ja 판은 언어
// 폴더 아래 경로 대소문자가 원본과 다르다(Localized 폴더 철자는 같다 — 에셋 문구 domain 이름이
// 대소문자만 다르면 text-sync 오류다). Shop은 ko 판만 있다(ko-KR 검사는 부모 ko 판을 고른다).
const FakeAsset ReportAssets[] = {
    {TextSyncAssetMount::Engine, "/Engine/UI/Title", TitleId, "Engine/Content/UI/Title.rasset", {}},
    {TextSyncAssetMount::Engine,
     "/Engine/Localized/ja/UI/Title",
     TitleJaId,
     "Engine/Content/Localized/ja/UI/Title.rasset",
     {}},
    {TextSyncAssetMount::Game, "/Game/Audio/Intro", IntroId, "Proj/Content/Audio/Intro.rasset", {}},
    {TextSyncAssetMount::Game,
     "/Game/Localized/ko/Audio/Intro",
     IntroKoId,
     "Proj/Content/Localized/ko/Audio/Intro.rasset",
     {}},
    {TextSyncAssetMount::Game,
     "/Game/Localized/ja/audio/intro",
     IntroJaId,
     "Proj/Content/Localized/ja/audio/intro.rasset",
     {}},
    {TextSyncAssetMount::Game, "/Game/Signs/Shop", ShopId, "Proj/Content/Signs/Shop.rasset", {}},
    {TextSyncAssetMount::Game,
     "/Game/Localized/ko/Signs/Shop",
     ShopKoId,
     "Proj/Content/Localized/ko/Signs/Shop.rasset",
     {}},
    {TextSyncAssetMount::Game, "/Game/Plain", PlainId, "Proj/Content/Plain.rasset", {}},
};

} // namespace

// --assets가 없으면 판 줄이 없다. 에셋을 열거하는 호스트 없이 --assets는 사용법 오류이고, 두 번도
// 사용법 오류다.
TEST(TextCheckLocalizedAssets_OptionAndUsage) {
    LocalizedScene scene{Span<const FakeAsset>(ReportAssets), LocalizedSync::Sync};
    const StringView plainArgs[] = {scene.args.root.View(), scene.args.project.View()};
    CapturedOutput plain;
    CHECK(RunLocalizedCheck(scene.registry.types, &scene.source, Span<const StringView>(plainArgs),
                            plain) == TextCheckCommandSuccess);
    CHECK(!plain.out.View().Contains("localized assets"));

    const StringView hostless[] = {scene.args.root.View(), LocalizedAssetsOption};
    CapturedOutput noHost;
    CHECK(RunLocalizedCheck(scene.registry.types, nullptr, Span<const StringView>(hostless),
                            noHost) == TextCheckCommandUsage);
    CHECK(noHost.err.View().StartsWith("text-check: --assets needs a host that lists assets\n",
                                       StringComparison::CaseSensitive));

    CapturedOutput twice;
    CHECK(scene.Check(twice, LocalizedAssetsOption) == TextCheckCommandUsage);
    CHECK(twice.err.View().StartsWith("text-check: --assets is given twice\n",
                                      StringComparison::CaseSensitive));
}

// 판이 없으면 0줄 보고와 언어마다 0/0이다.
TEST(TextCheckLocalizedAssets_NoVariants) {
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Game, "/Game/Plain", PlainId, "Proj/Content/Plain.rasset", {}},
    };
    LocalizedScene scene{Span<const FakeAsset>(assets), LocalizedSync::Sync};
    CapturedOutput checked;
    const int32 code = scene.Check(checked);
    CHECK(code == TextCheckCommandSuccess);
    CHECK(checked.out.View().Contains("text-check: 0 localized assets for 0 assets\n"
                                      "text-check: ja localized assets: 0/0\n"
                                      "text-check: ko-KR localized assets: 0/0\n"));
    if (code != TextCheckCommandSuccess) {
        Show(checked);
    }
}

// 언어마다 있음/원본 수와 빠진 원본(마운트·경로 순)이다. ko-KR 검사는 ko 판을 고르고, 대소문자가
// 다른 판도 원본과 짝짓는다. 판 줄은 에셋 줄 뒤·언어 줄 앞이다.
TEST(TextCheckLocalizedAssets_ReportsMissingVariants) {
    LocalizedScene scene{Span<const FakeAsset>(ReportAssets), LocalizedSync::Sync};
    CapturedOutput checked;
    const int32 code = scene.Check(checked);
    CHECK(code == TextCheckCommandSuccess);
    const StringView report = "text-check: 4 localized assets for 3 assets\n"
                              "text-check: ja localized assets: 2/3\n"
                              "  missing /Game/Signs/Shop\n"
                              "text-check: ko-KR localized assets: 2/3\n"
                              "  missing /Engine/UI/Title\n";
    CHECK(checked.out.View().Contains(report));
    const usize assetLine =
        checked.out.View().Find("text-check: 8 assets", StringComparison::CaseSensitive);
    const usize reportLine = checked.out.View().Find(report, StringComparison::CaseSensitive);
    const usize cultureLine =
        checked.out.View().Find("text-check ja", StringComparison::CaseSensitive);
    CHECK(assetLine != StringView::NotFound && reportLine != StringView::NotFound);
    CHECK(assetLine < reportLine);
    CHECK(cultureLine != StringView::NotFound && reportLine < cultureLine);
    CHECK(checked.err.View().EndsWith("text-check: 0 errors, 0 warnings\n",
                                      StringComparison::CaseSensitive));
    if (code != TextCheckCommandSuccess || reportLine == StringView::NotFound) {
        Show(checked);
    }

    // --cultures가 고른 언어만 본다.
    CapturedOutput only;
    CHECK(scene.Check(only, "--cultures=ja") == TextCheckCommandSuccess);
    CHECK(only.out.View().Contains("text-check: ja localized assets: 2/3\n"));
    CHECK(!only.out.View().Contains("ko-KR localized assets"));
}

// --strict에서도 빠진 판은 오류가 아니다(오류 수가 --assets 없는 출시 문과 같다).
TEST(TextCheckLocalizedAssets_StrictKeepsMissingAsReport) {
    LocalizedScene scene{Span<const FakeAsset>(ReportAssets), LocalizedSync::Sync};
    const StringView strictArgs[] = {scene.args.root.View(), scene.args.project.View(), "--strict"};
    CapturedOutput without;
    const int32 withoutCode = RunLocalizedCheck(scene.registry.types, &scene.source,
                                                Span<const StringView>(strictArgs), without);
    CapturedOutput with;
    const int32 withCode = scene.Check(with, "--strict");
    CHECK(withoutCode == withCode);
    CHECK(with.out.View().Contains("  missing /Game/Signs/Shop\n"));
    auto lastLine = [](StringView text) {
        usize start = 0;
        for (usize index = 0; index + 1 < text.ByteCount(); ++index) {
            if (text.Data()[index] == '\n') {
                start = index + 1;
            }
        }

        return text.SliceBytes(start, text.ByteCount() - start);
    };
    CHECK(lastLine(with.err.View()).StartsWith("text-check: ", StringComparison::CaseSensitive));
    CHECK(lastLine(with.err.View()) == lastLine(without.err.View()));
}

// 코드 문구 lexer 오류로 에셋 행(모으기·비교)을 건너뛰어도 판 보고는 한다(열지 않고 열거만 한다).
TEST(TextCheckLocalizedAssets_ReportsDespiteScanErrors) {
    LocalizedScene scene{Span<const FakeAsset>(ReportAssets), LocalizedSync::Sync};
    scene.scratch.Write("Engine/Source/Runtime/Ui/Private/Bad.cpp", "auto b = Loc(name, \"x\");\n");
    // 장면의 text-sync가 모은 기록은 지운다(text-check가 모으지 않는 것을 본다).
    scene.source.gathered.Clear();
    CapturedOutput checked;
    CHECK(scene.Check(checked) == TextCheckCommandFailed);
    CHECK(!checked.out.View().Contains("text-check: 8 assets"));
    CHECK(checked.out.View().Contains("text-check: 4 localized assets for 3 assets\n"
                                      "text-check: ja localized assets: 2/3\n"));
    CHECK(scene.source.gathered.IsEmpty());
}

// 비교 키(대소문자 무시)가 같은 경로 둘은 공급 계약 위반이다.
TEST(TextCheckLocalizedAssets_SameKeyTwiceIsContractViolation) {
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset", {}},
        {TextSyncAssetMount::Game, "/Game/shop", PlainId, "Proj/Content/shop.rasset", {}},
    };
    LocalizedScene scene{Span<const FakeAsset>(assets), LocalizedSync::Skip};
    const StringView checkArgs[] = {scene.args.root.View(), scene.args.project.View(),
                                    LocalizedAssetsOption};
    CapturedOutput checked;
    ErrorCode error = ErrorCode::None;
    CHECK(RunLocalizedCheck(scene.registry.types, &scene.source, Span<const StringView>(checkArgs),
                            checked, &error) == LocalizedNotRun);
    CHECK(error == ErrorCode::InvalidArgument);
}

// 판 경로 오류는 각각 오류다(자리는 판 파일, 종료 1). 마운트는 따로다(엔진 판은 게임 원본과
// 짝짓지 않는다).
TEST(TextCheckLocalizedAssets_PathErrors) {
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Engine,
         "/Engine/Localized/ko/Shop",
         BadIds[0],
         "Engine/Content/Localized/ko/Shop.rasset",
         {}},
        {TextSyncAssetMount::Game, "/Game/Shop", ShopId, "Proj/Content/Shop.rasset", {}},
        {TextSyncAssetMount::Game,
         "/Game/Localized/Loose",
         BadIds[1],
         "Proj/Content/Localized/Loose.rasset",
         {}},
        {TextSyncAssetMount::Game,
         "/Game/Localized/ko/Localized/ja/Shop",
         BadIds[2],
         "Proj/Content/Localized/ko/Localized/ja/Shop.rasset",
         {}},
        {TextSyncAssetMount::Game,
         "/Game/Localized/ko_KR/Shop",
         BadIds[3],
         "Proj/Content/Localized/ko_KR/Shop.rasset",
         {}},
        {TextSyncAssetMount::Game,
         "/Game/Localized/Korean1/Shop",
         BadIds[4],
         "Proj/Content/Localized/Korean1/Shop.rasset",
         {}},
        {TextSyncAssetMount::Game,
         "/Game/Localized/en/Shop",
         BadIds[5],
         "Proj/Content/Localized/en/Shop.rasset",
         {}},
        {TextSyncAssetMount::Game,
         "/Game/Localized/en-XA/Shop",
         BadIds[6],
         "Proj/Content/Localized/en-XA/Shop.rasset",
         {}},
        {TextSyncAssetMount::Game,
         "/Game/Localized/qaa/Shop",
         BadIds[7],
         "Proj/Content/Localized/qaa/Shop.rasset",
         {}},
        {TextSyncAssetMount::Game,
         "/Game/Localized/ko/Gone",
         BadIds[8],
         "Proj/Content/Localized/ko/Gone.rasset",
         {}},
    };
    LocalizedScene scene{Span<const FakeAsset>(assets), LocalizedSync::Sync};
    CapturedOutput checked;
    CHECK(scene.Check(checked) == TextCheckCommandFailed);
    // 게임 에셋 파일은 프로젝트 기준으로 줄여 보인다(`Content/...`).
    const StringView err = checked.err.View();
    const StringView expected[] = {
        "Engine/Content/Localized/ko/Shop.rasset: error: localized asset /Engine/Localized/ko/Shop "
        "has no original asset /Engine/Shop\n",
        "Content/Localized/Loose.rasset: error: localized asset /Game/Localized/Loose is not "
        "in a culture folder (Localized/<culture>/...)\n",
        "Content/Localized/ko/Localized/ja/Shop.rasset: error: localized asset "
        "/Game/Localized/ko/Localized/ja/Shop is inside another Localized folder\n",
        "Content/Localized/ko_KR/Shop.rasset: error: localized asset "
        "/Game/Localized/ko_KR/Shop is in the culture folder 'ko_KR'; use 'ko-KR'\n",
        "Content/Localized/Korean1/Shop.rasset: error: localized asset "
        "/Game/Localized/Korean1/Shop is in the culture folder 'Korean1', which is not a culture "
        "tag\n",
        "Content/Localized/en/Shop.rasset: error: localized asset /Game/Localized/en/Shop is "
        "in the culture folder 'en', the source culture (the original asset is that version)\n",
        "Content/Localized/en-XA/Shop.rasset: error: localized asset "
        "/Game/Localized/en-XA/Shop is in the culture folder 'en-XA', a pseudo culture (pseudo "
        "text has no assets)\n",
        "Content/Localized/qaa/Shop.rasset: error: localized asset /Game/Localized/qaa/Shop "
        "is in the culture folder 'qaa', an unknown language\n",
        "Content/Localized/ko/Gone.rasset: error: localized asset /Game/Localized/ko/Gone has "
        "no original asset /Game/Gone\n",
    };
    bool all = true;
    for (const StringView line : expected) {
        const bool found = err.Contains(line);
        CHECK(found);
        all = all && found;
    }

    CHECK(checked.out.View().Contains("text-check: 0 localized assets for 0 assets\n"));
    CHECK(err.EndsWith("text-check: 9 errors, 0 warnings\n", StringComparison::CaseSensitive));
    if (!all) {
        Show(checked);
    }
}

// 논리 경로가 아닌 공급 경로(구성 요소 규칙 위반)는 공급 계약 위반이다.
TEST(TextCheckLocalizedAssets_InvalidLogicalPathIsContractViolation) {
    const FakeAsset assets[] = {
        {TextSyncAssetMount::Game, "/Game/Bad Name", PlainId, "Proj/Content/Bad Name.rasset", {}},
    };
    LocalizedScene scene{Span<const FakeAsset>(assets), LocalizedSync::Skip};
    const StringView checkArgs[] = {scene.args.root.View(), scene.args.project.View(),
                                    LocalizedAssetsOption};
    CapturedOutput checked;
    ErrorCode error = ErrorCode::None;
    CHECK(RunLocalizedCheck(scene.registry.types, &scene.source, Span<const StringView>(checkArgs),
                            checked, &error) == LocalizedNotRun);
    CHECK(error == ErrorCode::InvalidArgument);
}

} // namespace text_check_localized_asset_command_tests_file
