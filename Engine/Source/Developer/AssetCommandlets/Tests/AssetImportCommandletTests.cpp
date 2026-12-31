#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/AssetImportTestSupport.h"
#include "AssetCommandletTestSupport.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetCommandlets/AssetEditCommandlet.h>
#include <AssetCommandlets/AssetIndexCommandlet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageFormat.h>
#include <Core/Commandlet/Commandlet.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// asset-import 명령 시험이다(Docs/Design/AssetSystem 7.1절 18 A2f1b, 13절): 제품 실행 파일은
// 실제 임포터만 등록하므로 명령 함수를 이 프로세스에서 부른다 — 문맥이 시험 타입 모듈
// (AssetTestFixtures)과 시험 임포터를 준다. 성공 줄·출력 줄·경고 줄·캐시 쓰기, 역할 원본, 상대 원본
// 경로(작업 디렉터리 기준), 실패 줄(원본 없음·옵션 오류·임포터 없음·등록 실패), 사용법·도움말.
// 같은 지정 id 규칙을 쓰는 asset-new `--asset-id`(7.1절 27 A2l)도 여기서 본다.
using namespace rocks;
namespace asset_import_commandlet_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::import_test;
using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

namespace {

struct Run {
    Run(Allocator& allocator, ImporterState* state) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeModule = "AssetTestFixtures";
        if (state != nullptr) {
            context.importers.registerImporters = &RegisterTestImporters;
            context.importers.state = state;
        }
    }

    int32 Call(Span<const StringView> args) noexcept {
        CommandletOutput output = captured.Output();
        auto ran = RunAssetImportCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    int32 Reimport(Span<const StringView> args) noexcept {
        CommandletOutput output = captured.Output();
        auto ran = RunAssetReimportCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    int32 New(Span<const StringView> args) noexcept {
        CommandletOutput output = captured.Output();
        auto ran = RunAssetNewCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    int32 Set(Span<const StringView> args) noexcept {
        CommandletOutput output = captured.Output();
        auto ran = RunAssetSetCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    int32 Info(Span<const StringView> args) noexcept {
        CommandletOutput output = captured.Output();
        auto ran = RunAssetInfoCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    int32 Verify(Span<const StringView> args) noexcept {
        CommandletOutput output = captured.Output();
        // asset-index-verify의 문맥은 Allocator다(색인 명령).
        auto ran = RunAssetIndexVerifyCommand(context.allocator, args, output);
        return ran ? ran.Value() : -1;
    }

    AssetCommandContext context;
    Captured captured;
};

// 결과 줄 `<prefix><AssetId>`의 id 글자다(없으면 빈 값).
StringView IdAfter(StringView text, StringView prefix) noexcept {
    for (usize at = 0; at + prefix.ByteCount() <= text.ByteCount(); ++at) {
        if (text.SliceBytes(at, prefix.ByteCount()) != prefix) {
            continue;
        }

        const usize start = at + prefix.ByteCount();
        usize end = start;
        while (end < text.ByteCount() && text.Data()[end] != '\n' && text.Data()[end] != ' ') {
            ++end;
        }

        return text.SliceBytes(start, end - start);
    }

    return {};
}

// 디스크 패키지를 한 판 낮춘 옛 판 파일로 바꾼다(헤더 판·CRC — 7.1절 22 A2g 시험).
bool MakeOldVersion(Allocator& allocator, CommandScene& scene, StringView relative) noexcept {
    char path[1024] = {};
    FixedStringBuilder builder{Span<char>(path)};
    if (!builder.TryAppendFormat("{}/{}", scene.root.Root(), relative)) {
        return false;
    }

    Array<uint8> bytes(allocator);
    {
        platform::File file;
        uint64 size = 0;
        if (!file.Open(platform::PhysicalFileSystem(), builder.View().Data(),
                       builder.View().ByteCount(), platform::FileOpenMode::ReadExisting) ||
            !file.Size(size) || size < PackageHeaderBytes ||
            !bytes.TryResize(static_cast<usize>(size)) ||
            !file.ReadExact(bytes.Data(), bytes.Size()).status) {
            return false;
        }
    }

    StoreLittleEndian<uint16>(bytes.Data() + 4, static_cast<uint16>(PackageFormatVersion - 1));
    FixHeaderCrc(bytes);
    platform::File file;
    return static_cast<bool>(file.Open(platform::PhysicalFileSystem(), builder.View().Data(),
                                       builder.View().ByteCount(),
                                       platform::FileOpenMode::CreateAlways)) &&
           static_cast<bool>(file.WriteAll(bytes.Data(), bytes.Size()).status) &&
           static_cast<bool>(file.Close());
}

} // namespace

// 성공: 주 출력 줄·추가 출력 줄, 경고 줄(ImportWarning), 옵션·설정, 패키지 파일과 색인
// 캐시, 역할 원본(--source.<역할>=·--importer=), 상대 원본 경로.
TEST(AssetImportCommand_Imports) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene("import-command");
    REQUIRE(scene.ready);
    String text(env.allocator);
    char warn[32] = {};
    FixedStringBuilder warnText{Span<char>(warn)};
    REQUIRE(warnText.TryAppendFormat("{}", static_cast<uint32>(AssetDiagnosticCode::UvOutOfRange)));
    REQUIRE(text.TryAppend("value=2\noutputs=extra\ncompanion=_Font\nwarn=") &&
            text.TryAppend(warnText.View()));
    REQUIRE(scene.WriteFile("Rock.trock", text.View()) && scene.WriteFile("px.png", "value=1") &&
            scene.WriteFile("nx.png", "value=2"));
    ImporterState state;
    Run run(env.allocator, &state);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char source[512] = {};
    FixedStringBuilder sourcePath{Span<char>(source)};
    REQUIRE(sourcePath.TryAppendFormat("{}/Rock.trock", scene.root.Root()));
    const StringView args[] = {"/Game/Rock", sourcePath.View(), "--scale=3",
                               "--label=Hi", "--note=Remember", projectOption.View()};
    CHECK(run.Call(args) == 0);
    CHECK(run.captured.out.View().StartsWith("asset-import: /Game/Rock ") &&
          StringView(run.captured.out.View())
              .Contains("asset-import: output extra /Game/Rock_extra ") &&
          StringView(run.captured.out.View()).Contains("asset-import: created /Game/Rock_Font "));
    CHECK(StringView(run.captured.error.View()).Contains("warning ImportWarning"));
    CHECK(scene.Exists("Content/Rock.rasset") && scene.Exists("Content/Rock_extra.rasset") &&
          scene.Exists("Intermediate/AssetIndex.cache") && state.test.calls == 1);

    // 다른 에셋을 고친 임포트는 고친 에셋마다 edited 줄을 낸다(7.1절 20 A2f4).
    const StringView rockLine = run.captured.out.View();
    const usize idStart = StringView("asset-import: /Game/Rock ").ByteCount();
    usize idEnd = idStart;
    while (idEnd < rockLine.ByteCount() && rockLine.Data()[idEnd] != '\n') {
        ++idEnd;
    }

    String editText(env.allocator);
    REQUIRE(editText.TryAppend("value=1\nedit=") &&
            editText.TryAppend(rockLine.SliceBytes(idStart, idEnd - idStart)) &&
            scene.WriteFile("Edit.trock", editText.View()));
    char editSource[512] = {};
    FixedStringBuilder editPath{Span<char>(editSource)};
    REQUIRE(editPath.TryAppendFormat("{}/Edit.trock", scene.root.Root()));
    Run edit(env.allocator, &state);
    const StringView editArgs[] = {"/Game/Editor", editPath.View(), projectOption.View()};
    CHECK(edit.Call(editArgs) == 0);
    CHECK(StringView(edit.captured.out.View()).Contains("asset-import: edited /Game/Rock "));

    // 역할 원본(이름으로 고르는 임포터 — 상대 원본 경로는 작업 디렉터리 기준).
    char px[512] = {};
    char nx[512] = {};
    FixedStringBuilder pxOption{Span<char>(px)};
    FixedStringBuilder nxOption{Span<char>(nx)};
    REQUIRE(pxOption.TryAppendFormat("--source.px={}/px.png", scene.root.Root()) &&
            nxOption.TryAppendFormat("--source.nx={}/nx.png", scene.root.Root()));
    Run cube(env.allocator, &state);
    const StringView cubeArgs[] = {"/Game/Cube", pxOption.View(), nxOption.View(),
                                   "--importer=CubeImporter", projectOption.View()};
    CHECK(cube.Call(cubeArgs) == 0);
    CHECK(cube.captured.out.View().StartsWith("asset-import: /Game/Cube ") &&
          cube.captured.error.IsEmpty() && scene.Exists("Content/Cube.rasset"));
}

// 실패 줄(종료 1): 원본 없음 MissingSource, 옵션 값 오류, 설정 대입 오류(진단 줄), 임포터 없음(등록
// hook 없음 — 제품과 같다), 등록 실패, 잠금 경로는 다른 명령과 같다.
TEST(AssetImportCommand_Failures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene("import-command-fail");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Rock.trock", "value=1"));
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char source[512] = {};
    FixedStringBuilder sourcePath{Span<char>(source)};
    REQUIRE(sourcePath.TryAppendFormat("{}/Rock.trock", scene.root.Root()));
    ImporterState state;
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", "missing-file.trock", projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View())
                  .Contains("asset-import: MissingSource: /Game/Rock"));
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", sourcePath.View(), "--scale=abc",
                                   projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View()).Contains("asset-import: "));
    }

    // 설정 대입 오류(Optional이 아닌 속성의 --unset — 대입 진단 줄).
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", sourcePath.View(), "--unset=note",
                                   projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View()).Contains("asset-import: InvalidValue: note"));
    }

    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"/Game/Rock", sourcePath.View(), projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View())
                  .Contains("asset-import: UnsupportedSourceFormat: /Game/Rock"));
    }

    {
        state.failWith = ErrorCode::Busy;
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", sourcePath.View(), projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View())
                  .Contains("asset-import: Busy: cannot register the importers"));
        state.failWith = ErrorCode::None;
    }

    // 절대 원본 경로(작업 디렉터리를 쓰지 않는다)·루트 위로 벗어나는 상대 경로·--erase.
    {
        Run run(env.allocator, &state);
        const StringView absolute = IsWindows ? StringView("C:/rocks-missing/Rock.trock")
                                              : StringView("/rocks-missing/Rock.trock");
        const StringView args[] = {"/Game/Rock", absolute, projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View())
                  .Contains("asset-import: MissingSource: /Game/Rock"));
    }

    {
        Run run(env.allocator, &state);
        StringBuilder<512> escape(env.allocator);
        for (usize index = 0; index < 64; ++index) {
            REQUIRE(escape.TryAppend("../"));
        }

        REQUIRE(escape.TryAppend("Rock.trock"));
        const StringView args[] = {"/Game/Rock", escape.View(), projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View()).Contains("asset-import: InvalidSource: "));
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", sourcePath.View(), "--erase=missing",
                                   projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View())
                  .Contains("asset-import: UnknownProperty: /Game/Rock"));
    }

    // 타입 모듈을 시작하지 못하면 그 모듈 이름을 쓴다.
    {
        Run run(env.allocator, &state);
        run.context.typeModule = "NoSuchAssetTypeModule";
        const StringView args[] = {"/Game/Rock", sourcePath.View(), projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View())
                  .Contains("NoSuchAssetTypeModule: cannot register the asset types"));
    }

    // 등록 hook의 할당 실패는 실행 오류다.
    {
        state.failWith = ErrorCode::OutOfMemory;
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", sourcePath.View(), projectOption.View()};
        CHECK(run.Call(args) == -1);
        state.failWith = ErrorCode::None;
    }

    CHECK(!scene.Exists("Content/Rock.rasset"));

    // 출력 쓰기 실패: 결과 줄(표준 출력)·경고 줄(표준 오류)이 쓰이지 않으면 실행 오류다.
    REQUIRE(scene.WriteFile("Warned.trock", "value=1\nwarn="));
    {
        Run run(env.allocator, &state);
        run.captured.failWrites = true;
        run.captured.failStream = CommandletStream::Output;
        const StringView args[] = {"/Game/Rock", sourcePath.View(), projectOption.View()};
        CHECK(run.Call(args) == -1);
    }

    {
        char text[32] = {};
        FixedStringBuilder warn{Span<char>(text)};
        REQUIRE(warn.TryAppendFormat("value=1\nwarn={}",
                                     static_cast<uint32>(AssetDiagnosticCode::UvOutOfRange)));
        REQUIRE(scene.WriteFile("Warned.trock", warn.View()));
        char warnedPath[512] = {};
        FixedStringBuilder warned{Span<char>(warnedPath)};
        REQUIRE(warned.TryAppendFormat("{}/Warned.trock", scene.root.Root()));
        Run run(env.allocator, &state);
        run.captured.failWrites = true;
        run.captured.failStream = CommandletStream::Error;
        const StringView args[] = {"/Game/Warned", warned.View(), projectOption.View()};
        CHECK(run.Call(args) == -1);
    }
}

// 사용법(종료 2)과 도움말(종료 0).
TEST(AssetImportCommand_Usage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImporterState state;
    const StringView noArgs[] = {"--wait=1"};
    const StringView onlyPath[] = {"/Game/A"};
    const StringView both[] = {"/Game/A", "a.trock", "--source.px=b"};
    const StringView threePositional[] = {"/Game/A", "a", "b"};
    const StringView emptyPositional[] = {""};
    const StringView sourceNoValue[] = {"/Game/A", "--source.px"};
    const StringView sourceEmptyRole[] = {"/Game/A", "--source.=x"};
    const StringView sourceEmptyFile[] = {"/Game/A", "--source.px="};
    const StringView sourceTwice[] = {"/Game/A", "--source.px=a", "--source.px=b"};
    const StringView importerEmpty[] = {"/Game/A", "a.trock", "--importer="};
    const StringView importerTwice[] = {"/Game/A", "a.trock", "--importer=x", "--importer=y"};
    const StringView projectTwice[] = {"/Game/A", "a.trock", "--project=a", "--project=b"};
    const StringView reserved[] = {"/Game/A", "a.trock", "--cube=x"};
    const StringView reservedCase[] = {"/Game/A", "a.trock", "--Force=1"};
    const StringView noValue[] = {"/Game/A", "a.trock", "--force"};
    const StringView badUnset[] = {"/Game/A", "a.trock", "--unset="};
    const StringView emptySetting[] = {"/Game/A", "a.trock", "--=1"};
    const Span<const StringView> cases[] = {noArgs,          onlyPath,        both,
                                            threePositional, emptyPositional, sourceNoValue,
                                            sourceEmptyRole, sourceEmptyFile, sourceTwice,
                                            importerEmpty,   importerTwice,   projectTwice,
                                            reserved,        reservedCase,    noValue,
                                            badUnset,        emptySetting};
    for (Span<const StringView> args : cases) {
        Run run(env.allocator, &state);
        CHECK(run.Call(args) == 2);
        CHECK(run.captured.error.View().StartsWith("usage: asset-import"));
    }

    Run help(env.allocator, &state);
    const StringView helpArgs[] = {"--help"};
    CHECK(help.Call(helpArgs) == 0 && help.captured.out.View().StartsWith("usage: asset-import"));
    CHECK(state.test.calls == 0);
}

// asset-reimport(7.1절 18 A2f2a): 임포트한 에셋을 기록대로 다시(결과 줄·출력 줄), `--source=` 원본
// 바꾸기와 설정, 실패 줄(기록 없음 InvalidArgument·원본 없음 MissingSource), 사용법·도움말.
TEST(AssetReimportCommand_Reimports) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene("reimport-command");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Rock.trock", "value=2\noutputs=extra") &&
            scene.WriteFile("Other.trock", "value=5\noutputs=extra"));
    ImporterState state;
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char source[512] = {};
    FixedStringBuilder sourcePath{Span<char>(source)};
    REQUIRE(sourcePath.TryAppendFormat("{}/Rock.trock", scene.root.Root()));
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", sourcePath.View(), projectOption.View()};
        REQUIRE(run.Call(args) == 0);
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", projectOption.View()};
        CHECK(run.Reimport(args) == 0);
        CHECK(run.captured.out.View().StartsWith("asset-reimport: /Game/Rock ") &&
              StringView(run.captured.out.View())
                  .Contains("asset-reimport: output extra /Game/Rock_extra ") &&
              run.captured.error.IsEmpty() && state.test.lastReimport);
    }

    {
        char other[512] = {};
        FixedStringBuilder otherOption{Span<char>(other)};
        REQUIRE(otherOption.TryAppendFormat("--source={}/Other.trock", scene.root.Root()));
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", otherOption.View(), "--scale=2",
                                   projectOption.View()};
        CHECK(run.Reimport(args) == 0);
    }

    // 실패 줄: 기록 없는 에셋(시험 임포터가 만든 추가 출력 — 참조 기록), 원본 없음.
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock_extra", projectOption.View()};
        CHECK(run.Reimport(args) == 1);
        CHECK(StringView(run.captured.error.View())
                  .Contains("asset-reimport: InvalidArgument: /Game/Rock_extra"));
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", "--source=missing-file.trock",
                                   projectOption.View()};
        CHECK(run.Reimport(args) == 1);
        CHECK(StringView(run.captured.error.View())
                  .Contains("asset-reimport: MissingSource: /Game/Rock"));
    }

    // 원본 전체 교체(`--replace-sources` — 7.1절 19 A2f3b): 역할 있는 원본으로 기록 원본 전체를
    // 바꾼다 (시험 임포터의 유일한 고정 역할 source).
    {
        char replacement[512] = {};
        FixedStringBuilder replacementOption{Span<char>(replacement)};
        REQUIRE(
            replacementOption.TryAppendFormat("--source.source={}/Other.trock", scene.root.Root()));
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", "--replace-sources", replacementOption.View(),
                                   projectOption.View()};
        CHECK(run.Reimport(args) == 0);
        CHECK(run.captured.out.View().StartsWith("asset-reimport: /Game/Rock "));
    }

    // 사용법(종료 2)·도움말.
    const StringView noPath[] = {"--wait=1"};
    const StringView positionalSource[] = {"/Game/A", "a.trock"};
    const StringView importer[] = {"/Game/A", "--importer=x"};
    const StringView sourceTwice[] = {"/Game/A", "--source=a", "--source=b"};
    const StringView mixed[] = {"/Game/A", "--source=a", "--source.px=b"};
    const StringView mixedReverse[] = {"/Game/A", "--source.px=b", "--source=a"};
    const StringView emptySource[] = {"/Game/A", "--source="};
    // --replace-sources는 역할 있는 원본과만, 한 번만 쓴다.
    const StringView replaceAlone[] = {"/Game/A", "--replace-sources"};
    const StringView replaceSingle[] = {"/Game/A", "--replace-sources", "--source=a"};
    const StringView replaceTwice[] = {"/Game/A", "--replace-sources", "--replace-sources",
                                       "--source.px=b"};
    const Span<const StringView> cases[] = {
        noPath,       positionalSource, importer,     sourceTwice,   mixed,
        mixedReverse, emptySource,      replaceAlone, replaceSingle, replaceTwice};
    for (Span<const StringView> args : cases) {
        Run run(env.allocator, &state);
        CHECK(run.Reimport(args) == 2);
        CHECK(run.captured.error.View().StartsWith("usage: asset-reimport"));
    }

    Run help(env.allocator, &state);
    const StringView helpArgs[] = {"--help"};
    CHECK(help.Reimport(helpArgs) == 0 &&
          help.captured.out.View().StartsWith("usage: asset-reimport"));
}

// asset-info --import(7.1절 18 A2f2b): 소유 기록 줄(임포터·원본 current)·JSON, 원본을 바꾼 뒤
// SourceChanged, 다른 출력의 owner 줄·JSON(ownerPath), owner가 색인에 없는 owner 줄(id 둘), 실패
// 줄(기록 없음), 임포터 표 없는 세션의 UnsupportedSourceFormat, --import --all 사용법 오류.
TEST(AssetInfoImportCommand_Reports) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene("info-import-command");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Rock.trock", "value=2\noutputs=extra"));
    ImporterState state;
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char source[512] = {};
    FixedStringBuilder sourcePath{Span<char>(source)};
    REQUIRE(sourcePath.TryAppendFormat("{}/Rock.trock", scene.root.Root()));
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", sourcePath.View(), projectOption.View()};
        REQUIRE(run.Call(args) == 0);
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", "--import", projectOption.View()};
        CHECK(run.Info(args) == 0);
        CHECK(run.captured.out.View() == "import.importer=TestImporter 4 current\n"
                                         "import.source.source=Project:Rock.trock current\n" &&
              run.captured.error.IsEmpty());
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", "--import", "--json", projectOption.View()};
        CHECK(run.Info(args) == 0);
        const StringView out = run.captured.out.View();
        CHECK(out.StartsWith("{") && out.EndsWith("}\n") &&
              out.Contains("\"name\": \"TestImporter\"") && out.Contains("\"version\": 4") &&
              out.Contains("\"relative\": \"Rock.trock\"") &&
              out.Contains("\"state\": \"current\"") && out.Contains("\"error\": null"));
    }

    // 다른 출력: owner 줄·JSON.
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock_extra", "--import", projectOption.View()};
        CHECK(run.Info(args) == 0);
        CHECK(run.captured.out.View().StartsWith("import.owner=/Game/Rock "));
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock_extra", "--import", "--json", projectOption.View()};
        CHECK(run.Info(args) == 0);
        CHECK(StringView(run.captured.out.View()).Contains("\"ownerPath\": \"/Game/Rock\""));
    }

    // 원본을 바꾸면 SourceChanged.
    REQUIRE(scene.WriteFile("Rock.trock", "value=3\noutputs=extra"));
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", "--import", projectOption.View()};
        CHECK(run.Info(args) == 0);
        CHECK(StringView(run.captured.out.View())
                  .Contains("import.source.source=Project:Rock.trock SourceChanged\n"));
    }

    // 원본 자리가 디렉터리면 InvalidSource와 원인(줄 끝 괄호·JSON error).
    char directory[512] = {};
    FixedStringBuilder directoryPath{Span<char>(directory)};
    REQUIRE(directoryPath.TryAppendFormat("{}/Rock.trock", scene.root.Root()));
    REQUIRE(scene.RemoveFile("Rock.trock"));
    REQUIRE(platform::PhysicalFileSystem().MakeDirectory(directoryPath.View().Data(),
                                                         directoryPath.View().ByteCount()));
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", "--import", projectOption.View()};
        CHECK(run.Info(args) == 0);
        const StringView out = run.captured.out.View();
        CHECK(out.Contains("import.source.source=Project:Rock.trock InvalidSource (") &&
              out.EndsWith(")\n"));
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", "--import", "--json", projectOption.View()};
        CHECK(run.Info(args) == 0);
        const StringView out = run.captured.out.View();
        CHECK(out.Contains("\"state\": \"InvalidSource\"") && !out.Contains("\"error\": null"));
    }

    REQUIRE(platform::PhysicalFileSystem().DeleteDirectory(directoryPath.View().Data(),
                                                           directoryPath.View().ByteCount()));
    REQUIRE(scene.WriteFile("Rock.trock", "value=3\noutputs=extra"));

    // 출력 쓰기 실패는 실행 오류다(표준 출력).
    {
        Run run(env.allocator, &state);
        run.captured.failWrites = true;
        run.captured.failStream = CommandletStream::Output;
        const StringView args[] = {"/Game/Rock", "--import", projectOption.View()};
        CHECK(run.Info(args) == -1);
    }

    // 임포터 표 없는 세션: UnsupportedSourceFormat(종료 0).
    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"/Game/Rock", "--import", projectOption.View()};
        CHECK(run.Info(args) == 0);
        CHECK(run.captured.out.View().StartsWith(
            "import.importer=TestImporter 4 UnsupportedSourceFormat\n"));
    }

    // 별칭으로 푼 대상: 경고 줄(AliasResolved)과 상태 줄, 경고 줄 쓰기 실패는 실행 오류.
    {
        Run run(env.allocator, &state);
        CommandletOutput output = run.captured.Output();
        const StringView args[] = {"/Game/Rock_extra", "/Game/Moved/Extra", projectOption.View()};
        auto moved = RunAssetMoveCommand(&run.context, args, output);
        REQUIRE(moved && moved.Value() == 0);
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock_extra", "--import", projectOption.View()};
        CHECK(run.Info(args) == 0);
        CHECK(run.captured.out.View().StartsWith("import.owner=/Game/Rock ") &&
              StringView(run.captured.error.View())
                  .Contains("AliasResolved: /Game/Rock_extra: warning resolved through an alias"));
    }

    {
        Run run(env.allocator, &state);
        run.captured.failWrites = true;
        run.captured.failStream = CommandletStream::Error;
        const StringView args[] = {"/Game/Rock_extra", "--import", projectOption.View()};
        CHECK(run.Info(args) == -1);
    }

    // owner가 색인에 없는 다른 출력: 경로 자리에 id(주 출력 파일을 지움).
    REQUIRE(scene.RemoveFile("Content/Rock.rasset"));
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock_extra", "--import", projectOption.View()};
        CHECK(run.Info(args) == 0);
        const StringView out = run.captured.out.View();
        CHECK(out.StartsWith("import.owner=") && !out.Contains("/Game/Rock"));
    }

    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock_extra", "--import", "--json", projectOption.View()};
        CHECK(run.Info(args) == 0);
        CHECK(StringView(run.captured.out.View()).Contains("\"ownerPath\": null"));
    }

    // 실패 줄: 기록 없음(새 패키지), 없음.
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Rock", "--import", projectOption.View()};
        CHECK(run.Info(args) == 1);
        CHECK(run.captured.error.View().StartsWith("asset-info: NotFound: /Game/Rock"));
    }

    // 사용법: --import --all, --import 두 번.
    const StringView withAll[] = {"/Game/Rock", "--import", "--all"};
    const StringView twice[] = {"/Game/Rock", "--import", "--import"};
    const Span<const StringView> cases[] = {withAll, twice};
    for (Span<const StringView> args : cases) {
        Run run(env.allocator, &state);
        CHECK(run.Info(args) == 2);
        CHECK(run.captured.error.View().StartsWith("usage: asset-info"));
    }
}

// id 지정(7.1절 22 A2g): `--asset-id`·`--output-asset-id.<key>`로 만든 결과 줄의 id, 이름은
// 대소문자 무시. 사용법 오류(2): 재임포트에 줌, 0 id·형식 오류·같은 인자 둘·빈 키·`=` 없음·같은 키
// 둘(대소문자 무시)·키 없는 `--output-asset-id=`. 점유는 실행 실패(1). CH-B5 흐름: 옛 판 파일 →
// asset-index-verify 진단 줄의 id → 파일 지움 → 같은 id로 임포트.
TEST(AssetImportCommand_FixedId) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene("import-command-fixed-id");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Rock.trock", "value=2\noutputs=extra") &&
            scene.WriteFile("Old.trock", "value=1"));
    ImporterState state;
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char source[512] = {};
    FixedStringBuilder sourcePath{Span<char>(source)};
    REQUIRE(sourcePath.TryAppendFormat("{}/Rock.trock", scene.root.Root()));
    constexpr StringView MainId = "0a2b0000-0000-4000-8000-0000000000a1";
    constexpr StringView ExtraId = "0a2b0000-0000-4000-8000-0000000000a2";
    {
        Run run(env.allocator, &state);
        const StringView args[] = {
            "/Game/Rock", sourcePath.View(), "--asset-id=0a2b0000-0000-4000-8000-0000000000a1",
            "--output-asset-id.extra=0a2b0000-0000-4000-8000-0000000000a2", projectOption.View()};
        CHECK(run.Call(args) == 0);
        const StringView out = run.captured.out.View();
        CHECK(IdAfter(out, "asset-import: /Game/Rock ") == MainId &&
              IdAfter(out, "asset-import: output extra /Game/Rock_extra ") == ExtraId);
    }

    // 이름은 대소문자 무시.
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Upper", sourcePath.View(),
                                   "--ASSET-ID=0a2b0000-0000-4000-8000-0000000000b1",
                                   projectOption.View()};
        CHECK(run.Call(args) == 0);
        CHECK(IdAfter(run.captured.out.View(), "asset-import: /Game/Upper ") ==
              "0a2b0000-0000-4000-8000-0000000000b1");
    }

    // 점유는 실행 실패다.
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Other", sourcePath.View(),
                                   "--asset-id=0a2b0000-0000-4000-8000-0000000000a1",
                                   projectOption.View()};
        CHECK(run.Call(args) == 1);
        CHECK(StringView(run.captured.error.View()).Contains("asset-import: DuplicateAssetId"));
    }

    const StringView id = "--asset-id=0a2b0000-0000-4000-8000-0000000000c1";
    const StringView nullId[] = {"/Game/A", "a.trock",
                                 "--asset-id=00000000-0000-0000-0000-000000000000"};
    const StringView badId[] = {"/Game/A", "a.trock", "--asset-id=nope"};
    const StringView idTwice[] = {"/Game/A", "a.trock", id, id};
    const StringView emptyKey[] = {"/Game/A", "a.trock",
                                   "--output-asset-id.=0a2b0000-0000-4000-8000-0000000000c2"};
    const StringView noEquals[] = {"/Game/A", "a.trock", "--output-asset-id.extra"};
    const StringView keyTwice[] = {"/Game/A", "a.trock",
                                   "--output-asset-id.extra=0a2b0000-0000-4000-8000-0000000000c2",
                                   "--output-asset-id.EXTRA=0a2b0000-0000-4000-8000-0000000000c3"};
    const StringView noKey[] = {"/Game/A", "a.trock",
                                "--output-asset-id=0a2b0000-0000-4000-8000-0000000000c2"};
    const Span<const StringView> usage[] = {nullId,   badId,    idTwice, emptyKey,
                                            noEquals, keyTwice, noKey};
    for (Span<const StringView> args : usage) {
        Run run(env.allocator, &state);
        CHECK(run.Call(args) == 2);
        CHECK(run.captured.error.View().StartsWith("usage: asset-import"));
    }

    const StringView reimportId[] = {"/Game/Rock", id};
    const StringView reimportOutput[] = {
        "/Game/Rock", "--output-asset-id.extra=0a2b0000-0000-4000-8000-0000000000c2"};
    const Span<const StringView> reimportCases[] = {reimportId, reimportOutput};
    for (Span<const StringView> args : reimportCases) {
        Run run(env.allocator, &state);
        CHECK(run.Reimport(args) == 2);
        CHECK(run.captured.error.View().StartsWith("usage: asset-reimport"));
    }

    // CH-B5 흐름: 옛 판 파일의 id를 verify 진단 줄에서 얻고, 지운 뒤 같은 id로 다시 만든다.
    char oldSource[512] = {};
    FixedStringBuilder oldPath{Span<char>(oldSource)};
    REQUIRE(oldPath.TryAppendFormat("{}/Old.trock", scene.root.Root()));
    String oldId(env.allocator);
    {
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Old", oldPath.View(), projectOption.View()};
        REQUIRE(run.Call(args) == 0);
        REQUIRE(oldId.TryAppend(IdAfter(run.captured.out.View(), "asset-import: /Game/Old ")));
        REQUIRE(!oldId.IsEmpty());
    }

    REQUIRE(MakeOldVersion(env.allocator, scene, "Content/Old.rasset"));
    String reported(env.allocator);
    {
        Run run(env.allocator, &state);
        const StringView args[] = {projectOption.View()};
        CHECK(run.Verify(args) == 1);
        String all(env.allocator);
        REQUIRE(all.TryAppend(run.captured.out.View()) && all.TryAppend(run.captured.error.View()));
        CHECK(StringView(all.View())
                  .Contains("UnsupportedVersion: Content/Old.rasset: package "
                            "check failed"));
        REQUIRE(reported.TryAppend(IdAfter(all.View(), ") asset ")));
        CHECK(reported.View() == oldId.View());
    }

    REQUIRE(scene.RemoveFile("Content/Old.rasset"));
    {
        String option(env.allocator);
        REQUIRE(option.TryAppend("--asset-id=") && option.TryAppend(reported.View()));
        Run run(env.allocator, &state);
        const StringView args[] = {"/Game/Old", oldPath.View(), option.View(),
                                   projectOption.View()};
        CHECK(run.Call(args) == 0);
        CHECK(IdAfter(run.captured.out.View(), "asset-import: /Game/Old ") == oldId.View());
    }
}

// id 지정 asset-new(Docs/Design/AssetSystem 7.1절 27 A2l): `--asset-id=`(이름은 대소문자 무시)이면
// 출력 줄 `<path> <id>`가 그 id이고, 없으면 새 id다. 점유(색인 항목·옛 판 파일의 id)는 실행
// 실패(1)이고 파일을 만들지 않는다. 옛 판 파일을 지우면 같은 id로 다시 만든다. 0 id·형식 오류·같은
// 인자 둘은 사용법 오류(2)이고, asset-set은 `--asset-id`를 받지 않는다.
TEST(AssetCommand_NewFixedId) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene("new-command-fixed-id");
    REQUIRE(scene.ready);
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    constexpr StringView FixedText = "0a2c0000-0000-4000-8000-0000000000a1";
    constexpr StringView UpperText = "0a2c0000-0000-4000-8000-0000000000b1";
    constexpr StringView OldText = "0a2c0000-0000-4000-8000-0000000000c1";
    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"TestAsset", "/Game/Fixed", "value=2",
                                   "--asset-id=0a2c0000-0000-4000-8000-0000000000a1",
                                   projectOption.View()};
        CHECK(run.New(args) == 0);
        CHECK(run.captured.out.View() == "/Game/Fixed 0a2c0000-0000-4000-8000-0000000000a1\n");
    }

    // 이름은 대소문자 무시.
    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"TestAsset", "/Game/Upper",
                                   "--ASSET-ID=0a2c0000-0000-4000-8000-0000000000b1",
                                   projectOption.View()};
        CHECK(run.New(args) == 0);
        CHECK(IdAfter(run.captured.out.View(), "/Game/Upper ") == UpperText);
    }

    // 지정하지 않으면 새 id다.
    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"TestAsset", "/Game/Free", projectOption.View()};
        CHECK(run.New(args) == 0);
        const StringView id = IdAfter(run.captured.out.View(), "/Game/Free ");
        CHECK(!id.IsEmpty() && id != FixedText && id != UpperText);
    }

    // 색인 항목의 id는 실행 실패이고 파일을 만들지 않는다.
    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"TestAsset", "/Game/Other",
                                   "--asset-id=0a2c0000-0000-4000-8000-0000000000a1",
                                   projectOption.View()};
        CHECK(run.New(args) == 1);
        const StringView error = run.captured.error.View();
        CHECK(error.Contains("asset-new: DuplicateAssetId: /Game/Other") &&
              error.Contains("(related 0a2c0000-0000-4000-8000-0000000000a1)"));
        CHECK(run.captured.out.View().IsEmpty() && !scene.Exists("Content/Other.rasset"));
    }

    // 옛 판 파일(색인 진단 asset)의 id도 점유다. 파일을 지우면 같은 id로 다시 만든다.
    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"TestAsset", "/Game/Old",
                                   "--asset-id=0a2c0000-0000-4000-8000-0000000000c1",
                                   projectOption.View()};
        REQUIRE(run.New(args) == 0);
    }

    REQUIRE(MakeOldVersion(env.allocator, scene, "Content/Old.rasset"));
    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"TestAsset", "/Game/Other",
                                   "--asset-id=0a2c0000-0000-4000-8000-0000000000c1",
                                   projectOption.View()};
        CHECK(run.New(args) == 1);
        CHECK(StringView(run.captured.error.View()).Contains("asset-new: DuplicateAssetId"));
        CHECK(!scene.Exists("Content/Other.rasset"));
    }

    REQUIRE(scene.RemoveFile("Content/Old.rasset"));
    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"TestAsset", "/Game/Old",
                                   "--asset-id=0a2c0000-0000-4000-8000-0000000000c1",
                                   projectOption.View()};
        CHECK(run.New(args) == 0);
        CHECK(IdAfter(run.captured.out.View(), "/Game/Old ") == OldText);
    }

    const StringView id = "--asset-id=0a2c0000-0000-4000-8000-0000000000d1";
    const StringView nullId[] = {"TestAsset", "/Game/A",
                                 "--asset-id=00000000-0000-0000-0000-000000000000"};
    const StringView badId[] = {"TestAsset", "/Game/A", "--asset-id=nope"};
    const StringView emptyId[] = {"TestAsset", "/Game/A", "--asset-id="};
    const StringView idTwice[] = {"TestAsset", "/Game/A", id, id};
    const StringView caseTwice[] = {"TestAsset", "/Game/A", id,
                                    "--Asset-Id=0a2c0000-0000-4000-8000-0000000000d2"};
    // 값은 소문자 형식만 받는다(AssetId 글자 형식 — 대문자는 형식 오류).
    const StringView upperId[] = {"TestAsset", "/Game/A",
                                  "--asset-id=0A2C0000-0000-4000-8000-0000000000D1"};
    const Span<const StringView> usage[] = {nullId, badId, emptyId, idTwice, caseTwice, upperId};
    for (Span<const StringView> args : usage) {
        Run run(env.allocator, nullptr);
        CHECK(run.New(args) == 2);
        CHECK(run.captured.error.View().StartsWith("usage: asset-new"));
    }

    // asset-set은 `--asset-id`를 받지 않는다.
    {
        Run run(env.allocator, nullptr);
        const StringView args[] = {"/Game/Fixed", id};
        CHECK(run.Set(args) == 2);
        CHECK(run.captured.error.View().StartsWith("usage: asset-set"));
    }
}

} // namespace asset_import_commandlet_tests_file
