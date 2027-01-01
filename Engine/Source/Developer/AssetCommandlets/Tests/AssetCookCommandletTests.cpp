#include "AssetCommandletTestSupport.h"

#include <AssetCommandlets/AssetAliasCommandlet.h>
#include <AssetCommandlets/AssetCookCommandlet.h>
#include <AssetCommandlets/AssetEditCommandlet.h>
#include <AssetCommandlets/AssetIndexCommandlet.h>
#include <AssetCommandlets/ClassDefaultsCommandlet.h>
#include <AssetCooker/CookArtifacts.h>
#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookPublish.h>
#include <AssetCooker/CookRootLock.h>
#include <Core/FileRead.h>
#include <Core/ScopeExit.h>
#include <Core/Module/ModuleEntry.h>
#include <Config/ConfigContext.h>
#include <HostConfig/HostSettings.h>
#include <TraceControl/TraceSettings.generated.h>
#include <TraceControl/TraceSettings.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetFileSystemBackend.h>
#include <AssetNugget/NuggetRecord.h>
#include <AssetNugget/SharedShaderNuggets.h>
#include <AssetRuntime/CookedManifest.h>
#include <Base/InitializerList.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ProductCookProcessors/ProductCookProcessors.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <ContentHashing/ContentHasher.h>

// asset-cook 명령 시험이다(Docs/Design/AssetSystem 13절, 10.2절 "A4e 구현 세부" — A4e1):
// 명령 함수를 이 프로세스에서 부른다 — 문맥이 시험 타입 모듈(AssetTestFixtures)과 시험 임포터를
// 주고, 에셋은 asset-import로 만든다. 엔진 설정은 저장소 `Engine/Config`(FindEngineDirectory)다.
// 전체·재사용·verify·JSON·부분 쿠킹, 진단 줄(경로·AssetId·related·alwaysCook 순번·인자 경로·
// 원인 오류), 설정 거부(프로파일·쿠킹 규칙·너겟 설정 칸마다), 너겟 캐시 끔 경고·required 실패,
// 쿠킹 함수 오류, 출력 실패, 사용법. Windows 프로필은 셰이더가 있어 가짜 셰이더 라이브러리 단계를
// 프로세스 표에 RAII로 등록해 돈다(10.3.1절 A4f3 6번) — 미등록 문구·단계 실패 줄도 본다.
using namespace rocks;
namespace asset_cook_commandlet_tests_file {

using namespace rocks::asset_test;
using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

namespace {

bool PrepareEngine(Allocator& allocator, CommandScene& engine) noexcept;

struct Run {
    // 기본 엔진 디렉터리는 빈 fixture다(빈 EngineContent.json5 — Docs/Design/AssetSystem 10.4절 EC2
    // 세부 5: 저장소 목록의 엔진 기본 머티리얼을 쿠킹하지 않는다). 시험이 엔진 칸을 바꾸면
    // 그것이다.
    Run(Allocator& allocator, ImporterState& state) noexcept
        : emptyEngine("cook-empty-engine"), captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeModule = "AssetTestFixtures";
        context.importers.registerImporters = &RegisterTestImporters;
        context.importers.state = &state;
        const bool prepared = emptyEngine.ready && PrepareEngine(allocator, emptyEngine);
        CHECK(prepared);
        context.engineDirectory = emptyEngine.root.Root();
    }

    int32 Cook(Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = RunAssetCookCommand(&context, args, output);
        lastError = ran ? ErrorCode::None : ran.Error();
        return ran ? ran.Value() : -1;
    }

    // 다른 명령 함수를 같은 문맥으로 부른다(asset-load-cooked·nugget-gc).
    int32 Call(Result<int32> (*command)(void*, Span<const StringView>, CommandletOutput&),
               Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = command(&context, args, output);
        lastError = ran ? ErrorCode::None : ran.Error();
        return ran ? ran.Value() : -1;
    }

    int32 Import(Span<const StringView> args) noexcept {
        CommandletOutput output = captured.Output();
        auto ran = RunAssetImportCommand(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    bool Out(StringView part) const noexcept {
        return StringView(captured.out.View()).Contains(part);
    }

    bool Error(StringView part) const noexcept {
        return StringView(captured.error.View()).Contains(part);
    }

    CommandScene emptyEngine;
    AssetCommandContext context;
    Captured captured;
    // 마지막 명령 함수 오류다(종료 코드를 돌려줬으면 None).
    ErrorCode lastError = ErrorCode::None;
};

constexpr StringView AlwaysAll = "{\"alwaysCook\": [\"/Game/\"]}\n";

constexpr Guid CommandStageGuid{0xA4F3000000000002ull, 0x434d445354470001ull};
// staging 경로 조립 버퍼의 인라인 크기다.
constexpr usize CommandStagingBytes = 64;

// 명령 시험의 가짜 셰이더 라이브러리 단계다: 형식마다 `Engine` 파일 하나(내용 = 형식 id), cookKey =
// SHA-256(형식 id). 같은 키 후보는 Reuse한다. badFormat이면 소문자 형식을 넘긴다(계약 위반).
class CommandStage final : public CookArtifactStage {
public:
    CookArtifactKind Kind() const noexcept override {
        return CookArtifactKind::ShaderLibrary;
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{CommandStageGuid, Guid{1, 1}};
    }

    Result<void> Run(const CookArtifactRequest& request, CookArtifactSink& sink) noexcept override {
        workerProcesses = request.workerProcesses;
        const TargetProfile& profile = *request.profile;
        for (const String& backend : profile.graphicsBackends) {
            const ShaderFormatList* list = profile.shaderFormats.Find(backend);
            if (list == nullptr) {
                continue;
            }

            for (const String& format : list->formats) {
                const StringView id = format.View();
                const ContentHash key = ContentHasher::Hash(
                    Span<const uint8>(reinterpret_cast<const uint8*>(id.Data()), id.ByteCount()));
                bool reused = false;
                for (const CookedManifestArtifact& candidate : request.reusable) {
                    if (!reused && candidate.formatId.View() == id && candidate.cookKey == key) {
                        if (auto taken = sink.Reuse(candidate); !taken) {
                            return taken;
                        }

                        reused = true;
                    }
                }

                if (reused) {
                    continue;
                }

                StringBuilder<CommandStagingBytes> path(*request.allocator);
                if (auto issued = sink.NewStagingPath(path); !issued) {
                    return issued;
                }

                platform::File file;
                if (!file.Open(*request.files, path.View().Data(), path.View().ByteCount(),
                               platform::FileOpenMode::CreateAlways)) {
                    return Result<void>::Failure(ErrorCode::IoError);
                }

                const platform::FileTransfer written =
                    file.WriteAll(reinterpret_cast<const uint8*>(id.Data()), id.ByteCount());
                if (!file.Close() || !written.status) {
                    return Result<void>::Failure(ErrorCode::IoError);
                }

                const StringView sent = badFormat ? StringView("d3d12_sm6") : id;
                if (auto produced = sink.Produce(
                        CookArtifactOutput{CookedArtifactEngineName, sent, key, path.View()});
                    !produced) {
                    return produced;
                }
            }
        }

        return Result<void>::Success();
    }

    bool badFormat = false;
    // 마지막 Run이 받은 워커 프로세스 수다.
    uint32 workerProcesses = 0;
};

// 프로세스 단계 표 등록 구간이다(다른 시험으로 새지 않게 소멸에서 해제한다).
struct StageRegistration {
    explicit StageRegistration(CookArtifactStage& stage) noexcept : registered(stage) {
        ok = static_cast<bool>(CookArtifactStages().Register(stage));
    }

    ~StageRegistration() {
        if (ok) {
            (void)CookArtifactStages().Unregister(registered);
        }
    }

    StageRegistration(const StageRegistration&) = delete;
    StageRegistration& operator=(const StageRegistration&) = delete;

    CookArtifactStage& registered;
    bool ok = false;
};

// 빈 엔진 필수 목록이다(Docs/Design/AssetSystem 10.4절 — EngineContent.json5은 필수 파일).
constexpr StringView NoRequiredAssets = "{\"requiredAssets\": []}\n";

// 임시 엔진 디렉터리 fixture를 채운다: 저장소의 Windows 프로필 사본과 빈 EngineContent.json5(문맥
// 엔진 디렉터리 재정의 — 실제 저장소 Engine/Saved·Content를 건드리지 않는다).
bool PrepareEngine(Allocator& allocator, CommandScene& engine) noexcept {
    char source[1024] = {};
    auto found = FindEngineDirectory(Span<char>(source));
    if (!found) {
        return false;
    }

    StringBuilder<1100> profilePath(allocator);
    Array<uint8> profileBytes(allocator);
    bool existed = false;
    return profilePath.TryAppendFormat("{}/Config/TargetProfiles/Windows.json5",
                                       StringView(source, found.Value())) &&
           ReadWholeFile(platform::PhysicalFileSystem(), profilePath.View(), 1024 * 1024,
                         profileBytes, existed) &&
           existed && engine.MakeDirectory("Config") &&
           engine.MakeDirectory("Config/TargetProfiles") &&
           engine.WriteFile("Config/TargetProfiles/Windows.json5",
                            StringView(reinterpret_cast<const char*>(profileBytes.Data()),
                                       profileBytes.Size())) &&
           engine.WriteFile("Config/EngineContent.json5", NoRequiredAssets);
}

// 쿠킹할 프로젝트다: Rock(Hard 참조 → Rock_extra)과 Rock_extra, 쿠킹 규칙(전부).
struct CookScene {
    CookScene(Allocator& allocator, const char* tag) noexcept
        : scene(tag), run(allocator, state), project(Span<char>(projectText)),
          source(Span<char>(sourceText)), registration(stage) {
        ready = scene.ready && registration.ok &&
                project.TryAppendFormat("--project={}", scene.root.Root()) &&
                source.TryAppendFormat("{}/Rock.trock", scene.root.Root()) &&
                scene.WriteFile("Rock.trock", "value=2\noutputs=extra\nreference=extra") &&
                scene.MakeDirectory("Config") && Settings(AlwaysAll);
        const StringView args[] = {"/Game/Rock", source.View(), project.View()};
        ready = ready && run.Import(args) == 0;
    }

    bool Settings(StringView text) noexcept {
        return scene.WriteFile("Config/CookSettings.json5", text);
    }

    // `--profile=Windows`와 프로젝트 옵션에 extra를 더해 쿠킹한다.
    int32 Cook(std::initializer_list<StringView> extra = {}) noexcept {
        StringView args[8] = {"--profile=Windows", project.View()};
        usize count = 2;
        for (StringView one : extra) {
            args[count++] = one;
        }

        return run.Cook(Span<const StringView>(args, count));
    }

    CommandScene scene;
    ImporterState state;
    Run run;
    char projectText[512] = {};
    char sourceText[512] = {};
    FixedStringBuilder project;
    FixedStringBuilder source;
    CommandStage stage;
    StageRegistration registration;
    bool ready = false;
};

} // namespace

// 성공: 전체 쿠킹(게시·요약 줄·매니페스트·보고서), 두 번째는 전부 재사용, verify는 재사용 없이
// 모두 쿠킹(source local 포함), --json은 보고서 내용, 부분 쿠킹 표지.
TEST(AssetCookCommand_CooksAndReuses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command");
    REQUIRE(cook.ready);
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Out("asset-cook: Windows published targets 2 cooked 2 reused 0 bytes ") &&
          cook.run.captured.error.IsEmpty());
    CHECK(!cook.run.Out(" partial") && !cook.run.Out("bytes 0\n"));
    CHECK(cook.scene.Exists("Saved/Cooked/Windows/CookedManifest.rman") &&
          cook.scene.Exists("Saved/Cooked/Windows/CookReport.json"));

    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Out("asset-cook: Windows published targets 2 cooked 0 reused 2 bytes 0\n"));
    CHECK(cook.stage.workerProcesses == 0);

    // 워커 수는 셰이더 단계까지 가고 결과를 바꾸지 않는다(모두 재사용).
    CHECK(cook.Cook({"--workers=2"}) == 0);
    CHECK(cook.run.Out("asset-cook: Windows published targets 2 cooked 0 reused 2 bytes 0\n") &&
          cook.stage.workerProcesses == 2);

    CHECK(cook.Cook({"--verify-nuggets"}) == 0);
    CHECK(cook.run.Out("published targets 2 cooked 2 reused 0 bytes "));
    CHECK(cook.Cook({"--verify-nuggets", "--verify-nuggets-source=local"}) == 0);
    CHECK(cook.run.Out("published targets 2 cooked 2 reused 0 bytes "));

    CHECK(cook.Cook({"--json"}) == 0);
    CHECK(cook.run.captured.out.View().StartsWith("{") && cook.run.Out("\"published\": true") &&
          cook.run.Out("\"reused\": 2") && cook.run.Out("\"profile\": \"Windows\"") &&
          !cook.run.Out("asset-cook:"));

    CHECK(cook.Cook({"/Game/Rock"}) == 0);
    CHECK(cook.run.Out("published targets 2 cooked 0 reused 2 bytes 0 partial\n"));
}

namespace {

// scene의 `Content/Localization/<culture>/Game.json5`를 쓴다(없는 폴더는 만든다). entries는 texts
// 안의 항목이다.
bool WriteCookTexts(Allocator& allocator, CommandScene& scene, StringView culture,
                    StringView entries) noexcept {
    StringBuilder<256> folder(allocator);
    StringBuilder<256> path(allocator);
    StringBuilder<512> text(allocator);
    // 이미 있는 폴더는 그대로다(쓰기가 성공 여부를 본다).
    (void)scene.MakeDirectory("Content");
    (void)scene.MakeDirectory("Content/Localization");
    if (!folder.TryAppendFormat("Content/Localization/{}", culture) ||
        !path.TryAppendFormat("{}/Game.json5", folder.View()) ||
        !text.TryAppend("{ format: 1, culture: \"") || !text.TryAppend(culture) ||
        !text.TryAppend("\", domain: \"Game\", texts: { ") || !text.TryAppend(entries) ||
        !text.TryAppend(" } }\n")) {
        return false;
    }

    (void)scene.MakeDirectory(folder.View());
    return scene.WriteFile(path.View(), text.View());
}

constexpr usize CookedFileCap = 1024 * 1024;

// scene의 게시한 매니페스트가 가리키는 culture 문구 파일의 경로(scene 기준)를 path에 만든다. 행이
// 없거나 매니페스트를 읽지 못하면 거짓이다.
bool FindCookedText(Allocator& allocator, CommandScene& scene, StringView culture,
                    StringBuilderBase& path) noexcept {
    StringBuilder<512> manifestPath(allocator);
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (!manifestPath.TryAppendFormat("{}/Saved/Cooked/Windows/{}", scene.root.Root(),
                                      CookedManifestFileName) ||
        !ReadWholeFile(platform::PhysicalFileSystem(), manifestPath.View(), CookedFileCap, bytes,
                       existed) ||
        !existed) {
        return false;
    }

    auto manifest = ReadCookedManifest(allocator, bytes.View(), nullptr);
    if (!manifest) {
        return false;
    }

    const CookedManifestText* row = manifest.Value().FindText(culture);
    return row != nullptr && path.TryAppend("Saved/Cooked/Windows/").IsOk() &&
           AppendCookedTextPath(path, *row).IsOk();
}

// scene의 게시한 매니페스트에 culture 문구 행이 있고 그 파일이 있는지다.
bool HasCookedText(Allocator& allocator, CommandScene& scene, StringView culture) noexcept {
    StringBuilder<256> relative(allocator);
    return FindCookedText(allocator, scene, culture, relative) && scene.Exists(relative.View());
}

} // namespace

// 문구 쿠킹(Docs/Design/Localization 7.6절 "LZ5b2c 구현 규칙"): 목록이 비면 en만, 설정한 언어의
// 사슬이 고르는 폴더(fr-CA → fr-CA·fr, ko-KR → ko)를 쿠킹하고 목록에 없는 언어(de)는 넣지
// 않는다. 폴더 없는 언어는 경고, 목록에서 빠진 언어의 지난 파일은 지운다. 부분 쿠킹도 문구는 모두
// 다시 싣고, 게시하지 못한 부분 쿠킹(설정이 바뀜)은 문구를 건드리지 않는다. 파일 이름은 내용
// 주소라 번역이 바뀌면 새 파일이고, 전체 쿠킹이 낡은 파일과 LZ5b2c1의 고정 이름을 지운다("LZ5b2c3
// 구현 규칙").
TEST(AssetCookCommand_CooksGameTexts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-texts");
    REQUIRE(cook.ready);
    REQUIRE(
        WriteCookTexts(env.allocator, cook.scene, "en", "\"Game.Start\": { source: \"Start\" }"));
    for (const StringView culture :
         {StringView("fr"), StringView("fr-CA"), StringView("ko"), StringView("de")}) {
        REQUIRE(WriteCookTexts(env.allocator, cook.scene, culture, StringView()));
    }

    CHECK(cook.Cook() == 0);
    CHECK(cook.run.captured.error.IsEmpty());
    CHECK(HasCookedText(env.allocator, cook.scene, "en"));
    CHECK(!HasCookedText(env.allocator, cook.scene, "fr") &&
          !HasCookedText(env.allocator, cook.scene, "ko"));

    REQUIRE(cook.Settings(
        "{\"alwaysCook\": [\"/Game/\"], \"cultures\": [\"fr-CA\", \"ko-KR\", \"ja\"]}"));
    // 설정이 바뀐 부분 쿠킹은 게시하지 못한다(IncompatibleCook) — 지난 문구 그대로다.
    CHECK(cook.Cook({"/Game/Rock"}) == 1);
    CHECK(HasCookedText(env.allocator, cook.scene, "en") &&
          !HasCookedText(env.allocator, cook.scene, "fr"));

    CHECK(cook.Cook() == 0);
    CHECK(
        cook.run.captured.error.View() ==
        StringView("asset-cook: warning: the culture 'ja' is listed in CookSettings.json5 but has "
                   "no translation files\n"));
    CHECK(cook.run.captured.out.View().StartsWith("asset-cook: Windows published"));
    CHECK(HasCookedText(env.allocator, cook.scene, "en") &&
          HasCookedText(env.allocator, cook.scene, "fr") &&
          HasCookedText(env.allocator, cook.scene, "fr-CA") &&
          HasCookedText(env.allocator, cook.scene, "ko"));
    CHECK(!HasCookedText(env.allocator, cook.scene, "ko-KR") &&
          !HasCookedText(env.allocator, cook.scene, "ja") &&
          !HasCookedText(env.allocator, cook.scene, "de"));

    // 같은 설정의 부분 쿠킹은 없어진 언어 파일까지 다시 쓴다.
    StringBuilder<256> korean(env.allocator);
    REQUIRE(FindCookedText(env.allocator, cook.scene, "ko", korean));
    REQUIRE(cook.scene.RemoveFile(korean.View()));
    CHECK(!HasCookedText(env.allocator, cook.scene, "ko"));
    CHECK(cook.Cook({"/Game/Rock"}) == 0);
    CHECK(cook.run.Out(" partial\n"));
    CHECK(HasCookedText(env.allocator, cook.scene, "ko"));

    // 원문이 바뀌면 파일 이름도 바뀐다. 부분 쿠킹은 낡은 파일을 두고 전체 쿠킹이 지운다. 문구가
    // 아닌 파일은 지우지 않는다.
    StringBuilder<256> before(env.allocator);
    StringBuilder<256> after(env.allocator);
    REQUIRE(FindCookedText(env.allocator, cook.scene, "en", before));
    REQUIRE(
        WriteCookTexts(env.allocator, cook.scene, "en", "\"Game.Start\": { source: \"Begin\" }"));
    REQUIRE(cook.scene.WriteFile("Saved/Cooked/Windows/Localization/en.textcat", "old name"));
    REQUIRE(cook.scene.WriteFile("Saved/Cooked/Windows/Localization/notes.txt", "kept"));
    CHECK(cook.Cook({"/Game/Rock"}) == 0);
    REQUIRE(FindCookedText(env.allocator, cook.scene, "en", after));
    CHECK(before.View() != after.View());
    CHECK(cook.scene.Exists(before.View()) && cook.scene.Exists(after.View()));
    CHECK(cook.Cook() == 0);
    CHECK(!cook.scene.Exists(before.View()) && cook.scene.Exists(after.View()));
    CHECK(!cook.scene.Exists("Saved/Cooked/Windows/Localization/en.textcat") &&
          cook.scene.Exists("Saved/Cooked/Windows/Localization/notes.txt"));

    REQUIRE(cook.Settings("{\"alwaysCook\": [\"/Game/\"], \"cultures\": [\"fr\"]}"));
    CHECK(cook.Cook({"--json"}) == 0);
    CHECK(cook.run.captured.out.View().StartsWith("{"));
    CHECK(HasCookedText(env.allocator, cook.scene, "fr") &&
          !HasCookedText(env.allocator, cook.scene, "fr-CA") &&
          !HasCookedText(env.allocator, cook.scene, "ko"));
}

// 쿠킹하지 않는 언어 폴더의 경고(pseudo, 태그가 아님, CLDR 표 밖)와, 도구 모듈 문구·메타데이터가
// 빠진 catalog다. 경고만 있으면 쿠킹은 성공이다.
TEST(AssetCookCommand_LeavesOutTextsTheGameDoesNotUse) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-text-left-out");
    REQUIRE(cook.ready);
    REQUIRE(cook.Settings("{\"alwaysCook\": [\"/Game/\"], \"cultures\": [\"fr\"]}"));
    REQUIRE(
        WriteCookTexts(env.allocator, cook.scene, "en", "\"Game.Start\": { source: \"Start\" }"));
    REQUIRE(WriteCookTexts(env.allocator, cook.scene, "fr", StringView()));
    REQUIRE(cook.scene.WriteFile("Content/Localization/en/Tool.json5",
                                 "{ format: 1, culture: \"en\", domain: \"Tool\", use: \"tools\", "
                                 "texts: { \"Tool.Open\": { source: \"OnlyInTools\" } } }\n"));
    // 메타데이터 폴더는 열지도 않는다(깨진 파일이어도 쿠킹된다).
    REQUIRE(cook.scene.MakeDirectory("Content/Localization/en/Meta"));
    REQUIRE(cook.scene.WriteFile("Content/Localization/en/Meta/Game.json5", "{ OnlyInMetadata"));
    REQUIRE(cook.scene.MakeDirectory("Content/Localization/en-XA"));
    REQUIRE(cook.scene.MakeDirectory("Content/Localization/not_a_tag"));
    REQUIRE(cook.scene.MakeDirectory("Content/Localization/qqq"));
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Error("the folder is a pseudo culture; it is not cooked"));
    CHECK(cook.run.Error("the folder name is not a normalized culture tag; it is not cooked"));
    CHECK(
        cook.run.Error("asset-cook: warning: the translation folder 'qqq' names a culture outside "
                       "the CLDR tables; it is not cooked\n"));
    CHECK(!cook.run.Error(": error: "));
    CHECK(HasCookedText(env.allocator, cook.scene, "en") &&
          HasCookedText(env.allocator, cook.scene, "fr") &&
          !HasCookedText(env.allocator, cook.scene, "qqq"));

    Array<uint8> bytes(env.allocator);
    bool existed = false;
    StringBuilder<512> path(env.allocator);
    StringBuilder<256> relative(env.allocator);
    REQUIRE(FindCookedText(env.allocator, cook.scene, "en", relative));
    REQUIRE(path.TryAppendFormat("{}/{}", cook.scene.root.Root(), relative.View()));
    REQUIRE(
        ReadWholeFile(platform::PhysicalFileSystem(), path.View(), CookedFileCap, bytes, existed));
    const StringView content(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    CHECK(content.Contains("Game.Start") && !content.Contains("OnlyInTools") &&
          !content.Contains("OnlyInMetadata"));
}

// 번역 파일 오류가 하나라도 있으면 종료 코드 1이고 매니페스트도 문구 파일도 쓰지 않는다(있던 것은
// 그대로다). 고치면 쿠킹된다. 엔진 파일의 진단 경로는 프로젝트 파일과 구별된다. 엔진 전용 쿠킹은
// 엔진 디렉터리의 문구만 쓴다.
TEST(AssetCookCommand_TextErrorsStopTheCook) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-text-errors");
    REQUIRE(cook.ready);
    REQUIRE(cook.Settings("{\"alwaysCook\": [\"/Game/\"], \"cultures\": [\"fr\"]}"));
    REQUIRE(
        WriteCookTexts(env.allocator, cook.scene, "en", "\"Game.Start\": { source: \"Start\" }"));
    REQUIRE(WriteCookTexts(env.allocator, cook.scene, "fr", "broken"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("Content/Localization/fr/Game.json5") && cook.run.Error(": error: "));
    CHECK(cook.run.captured.out.IsEmpty());
    CHECK(!cook.scene.Exists("Saved/Cooked/Windows/CookedManifest.rman") &&
          !HasCookedText(env.allocator, cook.scene, "en"));

    REQUIRE(WriteCookTexts(env.allocator, cook.scene, "fr", StringView()));
    CHECK(cook.Cook() == 0);
    CHECK(cook.scene.Exists("Saved/Cooked/Windows/CookedManifest.rman") &&
          HasCookedText(env.allocator, cook.scene, "fr"));

    // 이미 쿠킹한 것이 있을 때의 오류다: 매니페스트와 문구 파일이 그대로다(fr을 뺐어도 지우지
    // 않는다). 엔진 파일의 오류는 엔진 폴더 이름으로 시작하는 경로다.
    REQUIRE(cook.Settings(AlwaysAll));
    REQUIRE(WriteCookTexts(env.allocator, cook.run.emptyEngine, "en", "broken"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("/Content/Localization/en/Game.json5:") &&
          !cook.run.Error("\nContent/Localization/en/Game.json5:") &&
          !cook.run.captured.error.View().StartsWith("Content/"));
    CHECK(cook.scene.Exists("Saved/Cooked/Windows/CookedManifest.rman") &&
          HasCookedText(env.allocator, cook.scene, "en") &&
          HasCookedText(env.allocator, cook.scene, "fr"));

    REQUIRE(WriteCookTexts(env.allocator, cook.run.emptyEngine, "en",
                           "\"Engine.Ok\": { source: \"OK\" }"));
    const StringView engineArgs[] = {"--engine", "--profile=Windows"};
    CHECK(cook.run.Cook(engineArgs) == 0);
    CHECK(HasCookedText(env.allocator, cook.run.emptyEngine, "en") &&
          !HasCookedText(env.allocator, cook.run.emptyEngine, "fr"));
}

// 진단 줄: alwaysCook 순번 경고(게시 0), NeverCook 우선 경고(에셋 경로), 인자 경로 오류(게시하지
// 않음 1·--json도 1), 사라진 Hard 의존(related AssetId — 색인에 없음), 쿠킹 함수 오류.
TEST(AssetCookCommand_Diagnostics) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-diag");
    REQUIRE(cook.ready);
    // 기존 매니페스트가 없으면 인자가 있어도 전체 쿠킹이라 경로 진단 순번은 alwaysCook 순번이다
    // (인자 하나 — 순번 1로 인자를 읽지 않는다, 리뷰 필수).
    REQUIRE(cook.Settings("{\"alwaysCook\": [\"/Game/\", \"/Game/Missing\"]}"));
    CHECK(cook.Cook({"/Game/Rock"}) == 0);
    CHECK(cook.run.Error("asset-cook: InvalidPath: alwaysCook[1]: warning\n") &&
          cook.run.Out("published targets 2") && !cook.run.Out(" partial"));
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Error("asset-cook: InvalidPath: alwaysCook[1]: warning\n"));

    REQUIRE(cook.Settings("{\"alwaysCook\": [\"/Game/Rock\"], \"neverCook\": [\"/Game/Rock\"]}"));
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Error("asset-cook: NeverCookReferenced: /Game/Rock: warning\n"));

    // 게시본의 쿠킹 규칙이 다르면 부분 쿠킹은 쿠킹 전에 IncompatibleCook이다(대상 루트 줄).
    REQUIRE(cook.Settings(AlwaysAll));
    CHECK(cook.Cook({"/Game/Rock"}) == 1);
    CHECK(cook.run.Error("asset-cook: IncompatibleCook: ") &&
          cook.run.Error("Saved/Cooked/Windows: error Unsupported\n") &&
          cook.run.Out("not published targets 0 cooked 0 reused 0 bytes 0 partial\n"));
    CHECK(cook.Cook() == 0);
    CHECK(cook.Cook({"/Game/Nope"}) == 1);
    CHECK(cook.run.Error("asset-cook: InvalidPath: /Game/Nope: error\n") &&
          cook.run.Out("asset-cook: Windows not published targets "));
    CHECK(cook.Cook({"/Game/Nope", "--json"}) == 1);
    CHECK(cook.run.Out("\"published\": false") && cook.run.Error("InvalidPath: /Game/Nope"));

    // Rock_extra를 지우면 Rock의 Hard 의존이 색인에 없다(related는 AssetId 표준 문자열).
    REQUIRE(cook.scene.RemoveFile("Content/Rock_extra.rasset"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("asset-cook: MissingDependency: /Game/Rock: error (related ") &&
          cook.run.Out("not published"));
}

// 같은 AssetId 파일 둘은 오류 DuplicateAssetId이고 대상은 AssetId 표준 문자열이다(색인에 고유하지
// 않다). 대상 계산이 Rock을 두 번 보고(alwaysCook 뿌리·기존 매니페스트 항목) 줄도 둘이다.
TEST(AssetCookCommand_DuplicateId) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-dup");
    REQUIRE(cook.ready);
    REQUIRE(cook.Cook() == 0);
    REQUIRE(cook.scene.CopyFile("Content/Rock.rasset", "Content/Copy.rasset"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("asset-cook: DuplicateAssetId: ") && cook.run.Error(": error\n") &&
          !cook.run.Error("/Game/Rock: error") && cook.run.Out("not published"));
}

// 비에셋 산출물 단계(10.3.1절 A4f3): 가짜 단계로 게시하면 Shaders 파일과 보고서 artifacts가 있다.
// 단계가 없으면 `UnsupportedCapability: <루트>: error` 줄로 게시하지 않는다. 계약 위반(소문자
// 형식)은 실패 줄에 단계 정체성·호출·형식을 적는다(보고서 없음).
TEST(AssetCookCommand_ArtifactStage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-stage");
    REQUIRE(cook.ready);
    CHECK(cook.Cook({"--json"}) == 0);
    CHECK(cook.run.Out("\"published\": true") && cook.run.Out("\"ShaderLibrary\"") &&
          cook.run.Out("\"format\": \"D3D12_SM6\"") &&
          cook.scene.DirectoryExists("Saved/Cooked/Windows/Shaders"));

    REQUIRE(CookArtifactStages().Unregister(cook.stage));
    cook.registration.ok = false;
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("asset-cook: UnsupportedCapability: ") &&
          cook.run.Error("Saved/Cooked/Windows: error\n") && cook.run.Out("not published"));

    REQUIRE(CookArtifactStages().Register(cook.stage));
    cook.registration.ok = true;
    cook.stage.badFormat = true;
    REQUIRE(cook.scene.RemoveFile("Saved/Cooked/Windows/CookedManifest.rman"));
    CHECK(cook.Cook() == 1);
    CHECK(
        cook.run.Error("asset-cook: InvalidArgument: ") &&
        cook.run.Error(": stage a4f30000-0000-0002-434d-445354470001 Produce(d3d12_sm6): the cook "
                       "failed\n") &&
        cook.run.captured.out.IsEmpty());
}

// `--wait` 마감 시각 하나(10.3.1절 A4f4 1번): 지난 시간을 빼고 남은 밀리초, 다 쓰면 0, 시계가
// 거꾸로면 지난 시간 0.
TEST(AssetCookCommand_RemainingWait) {
    constexpr uint64 Millisecond = 1000000;
    CHECK(RemainingWaitMilliseconds(1000, 0, 0) == 1000);
    CHECK(RemainingWaitMilliseconds(1000, 5 * Millisecond, 405 * Millisecond) == 600);
    CHECK(RemainingWaitMilliseconds(1000, 0, 1000 * Millisecond) == 0);
    CHECK(RemainingWaitMilliseconds(1000, 0, 5000 * Millisecond) == 0);
    CHECK(RemainingWaitMilliseconds(1000, 10 * Millisecond, 0) == 1000);
    CHECK(RemainingWaitMilliseconds(0, 0, Millisecond) == 0);
}

// 쿠킹 루트 잠금(10.3.1절 A4f4 2번): 다른 쪽이 같은 쿠킹 루트를 쥐고 있으면 프로젝트 쿠킹은
// `Busy: <루트>: the cook root is locked` 줄로 끝난다(--wait=0). 놓으면 다시 된다.
TEST(AssetCookCommand_CookRootLock) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-root-lock");
    REQUIRE(cook.ready);
    StringBuilder<512> saved(env.allocator);
    REQUIRE(saved.TryAppendFormat("{}/Saved", cook.scene.root.Root()));
    CookRootLock held;
    REQUIRE(held.Acquire(env.allocator, saved.View(), CookRootKind::Game, "Windows", 0));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("Busy: ") && cook.run.Error("the cook root is locked by another process"));
    held.Release();
    CHECK(cook.Cook() == 0);
}

// 엔진 전용 쿠킹(10.3.1절 A4f4 4번): 문맥의 엔진 디렉터리 재정의(임시 디렉터리 — 실제 저장소
// Engine/Saved를 건드리지 않는다)에 저장소의 Windows 프로필을 두고 `--engine`으로 쿠킹하면 엔진
// 쿠킹 루트(`<엔진>/Saved/Cooked/Windows`)에 게시한다(항목 0 — 요약 줄 targets 0). 엔진
// CookSettings 파일을 읽는다(문법 오류는 그 파일 줄). 쿠킹 루트 잠금을 쥐고 있으면 Busy다.
TEST(AssetCookCommand_EngineCook) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-engine");
    REQUIRE(cook.ready);
    CommandScene engine("cook-command-engine-dir");
    REQUIRE(engine.ready && PrepareEngine(env.allocator, engine));
    cook.run.context.engineDirectory = engine.root.Root();
    const StringView args[] = {"--engine", "--profile=Windows"};
    CHECK(cook.run.Cook(args) == 0);
    CHECK(cook.run.Out("asset-cook: Windows published targets 0 cooked 0 reused 0 bytes ") &&
          engine.Exists("Saved/Cooked/Windows/CookedManifest.rman") &&
          engine.DirectoryExists("Saved/Cooked/Windows/Shaders") &&
          !cook.scene.Exists("Saved/Cooked/Windows/CookedManifest.rman"));

    REQUIRE(engine.WriteFile("Config/CookSettings.json5", "{"));
    CHECK(cook.run.Cook(args) == 1);
    CHECK(cook.run.Error("Config/CookSettings.json5"));
    REQUIRE(engine.WriteFile("Config/CookSettings.json5", "{\"cookDevelopmentShaders\": true}"));

    StringBuilder<512> saved(env.allocator);
    REQUIRE(saved.TryAppendFormat("{}/Saved", engine.root.Root()));
    CookRootLock held;
    REQUIRE(held.Acquire(env.allocator, saved.View(), CookRootKind::Game, "Windows", 0));
    CHECK(cook.run.Cook(args) == 1);
    CHECK(cook.run.Error("Busy: ") && cook.run.Error("the cook root is locked"));
    held.Release();
    const StringView json[] = {"--engine", "--profile=Windows", "--json"};
    CHECK(cook.run.Cook(json) == 0);
    CHECK(cook.run.Out("\"ShaderLibrary\"") && cook.run.Out("\"name\": \"Engine\""));
}

namespace {

// 처리기 등록 때의 시험 섹션(TracePresets) 묶음 수를 기록한다(PH6e3c — 등록 전에 프로젝트 층이
// 들어갔는지).
struct PresetProbe {
    config::ConfigContext* context = nullptr;
    usize atRegistration = 0;
    usize registrations = 0;
    usize releases = 0;
};

// Sparks 쿠킹 준비 호출 기록이다(처리기 등록과 begin의 순서·인자, end 수).
struct ScriptSetupProbe {
    int32 step = 0;
    int32 registeredAt = -1;
    int32 begunAt = -1;
    int32 begins = 0;
    int32 ends = 0;
    // begin이 돌려줄 오류다(None이면 성공).
    ErrorCode beginError = ErrorCode::None;
    char programText[512] = {};
    usize programBytes = 0;
    bool sessionOpen = false;
    // 마지막 begin이 받은 목록 수와, begin이 줄 묶음이다.
    usize programs = 0;
    Span<const CookScriptProgramFile> offered{};
    Span<const AssetId> assets{};

    StringView Program() const noexcept {
        return StringView(programText, programBytes);
    }
};

Result<void> RecordScriptRegistration(void* state, CookProcessorTable& table) noexcept {
    (void)table;
    ScriptSetupProbe& probe = *static_cast<ScriptSetupProbe*>(state);
    probe.registeredAt = probe.step++;
    return Result<void>::Success();
}

Result<void> RecordScriptBegin(void* state, EditSession& session,
                               Span<const StringView> programFiles, config::ConfigContext* settings,
                               AssetCookScriptOutput& cooked, StringBuilderBase& reason) noexcept {
    (void)settings;
    ScriptSetupProbe& probe = *static_cast<ScriptSetupProbe*>(state);
    probe.begunAt = probe.step++;
    ++probe.begins;
    probe.sessionOpen = session.service != nullptr;
    probe.programs = programFiles.Size();
    cooked.programs = probe.offered;
    cooked.assets = probe.assets;
    if (probe.beginError != ErrorCode::None) {
        reason.Append("the probe refused");
    }

    const StringView programFile = programFiles[programFiles.Size() - 1];
    probe.programBytes = programFile.ByteCount() < sizeof(probe.programText)
                             ? programFile.ByteCount()
                             : sizeof(probe.programText);
    memcpy(probe.programText, programFile.Data(), probe.programBytes);
    return probe.beginError == ErrorCode::None ? Result<void>::Success()
                                               : Result<void>::Failure(probe.beginError);
}

void RecordScriptEnd(void* state) noexcept {
    ++static_cast<ScriptSetupProbe*>(state)->ends;
}

// 준비와 등록의 차례, 준비가 본 세션이다.
struct PrepareProbe {
    explicit PrepareProbe(Allocator& allocator) noexcept : root(allocator) {
    }

    int32 prepared = 0;
    int32 registered = 0;
    bool sessionOpen = false;
    String root;
    // 준비가 돌려줄 오류다(None이면 성공).
    ErrorCode error = ErrorCode::None;
};

Result<void> RecordPrepare(void* state, const EditSession& session) noexcept {
    PrepareProbe& probe = *static_cast<PrepareProbe*>(state);
    ++probe.prepared;
    probe.sessionOpen = session.service != nullptr;
    CHECK(probe.root.TryAssign(session.layout.Root()));
    return probe.error == ErrorCode::None ? Result<void>::Success()
                                          : Result<void>::Failure(probe.error);
}

Result<void> RecordPreparedRegistration(void* state, CookProcessorTable& table) noexcept {
    (void)table;
    PrepareProbe& probe = *static_cast<PrepareProbe*>(state);
    ++probe.registered;
    CHECK(probe.registered == probe.prepared);
    return Result<void>::Success();
}

Result<void> RecordPresetsAtRegistration(void* state, CookProcessorTable& table) noexcept {
    (void)table;
    PresetProbe& probe = *static_cast<PresetProbe*>(state);
    probe.atRegistration =
        probe.context->Get<trace_control::TracePresetSettings>().defaultChannels.Size();
    ++probe.registrations;
    return Result<void>::Success();
}

void RecordTypeRelease(void* state) noexcept {
    ++static_cast<PresetProbe*>(state)->releases;
}

} // namespace

// PhysicsModule 7.1.30절 PH6e3c: 프로세스 설정 문맥(HostSettings — 엔진 층 파일 없이 코드 기본값)을
// 건 asset-cook은 처리기 등록 전에 프로젝트 `Config/Engine.json5`으로 Project 층을 바꾼다(시험 섹션
// TracePresets 값이 등록 때 이미 바뀜). 파일이 없으면 코드 기본값, 있다가 없어지면 그 층을
// 비운다(앞 값이 남지 않음), 거부되는 파일(모르는 섹션)은 명령 실패(파일 이름·진단 이름)이고
// 처리기를 등록하지 않는다. 엔진 전용 쿠킹(`--engine`)은 프로젝트 층을 넣지 않는다(엔진 Config의
// 거부되는 Engine.json5도 읽지 않는다).
TEST(AssetCookCommand_ProjectEngineSettings) {
    AssetEnv env;
    REQUIRE(env.Ready());
    HostSettings settings(env.allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    REQUIRE(settings.Initialize(options));
    REQUIRE(settings.CompleteStartup());
    config::ConfigContext& context = settings.Context();
    const auto presets = [&]() noexcept -> const Array<String>& {
        return context.Get<trace_control::TracePresetSettings>().defaultChannels;
    };
    REQUIRE(presets().IsEmpty());

    CookScene cook(env.allocator, "cook-command-project-settings");
    REQUIRE(cook.ready);
    cook.run.context.settings = &context;
    PresetProbe probe;
    probe.context = &context;
    cook.run.context.cookProcessors = {&RecordPresetsAtRegistration, &probe, nullptr,
                                       &RecordTypeRelease};
    CHECK(cook.Cook() == 0);
    CHECK(probe.releases == 1);
    CHECK(presets().IsEmpty() && probe.registrations == 1 && probe.atRegistration == 0);

    REQUIRE(cook.scene.WriteFile("Config/Engine.json5",
                                 "{ \"TracePresets\": { \"default\": [\"cpu\", \"frame\"] } }\n"));
    CHECK(cook.Cook() == 0);
    REQUIRE(presets().Size() == 2);
    CHECK(presets()[0].View() == "cpu" && presets()[1].View() == "frame");
    CHECK(probe.registrations == 2 && probe.atRegistration == 2);

    // 같은 문맥으로 다시 쿠킹해도 입력이 쌓이지 않고(바꿈), 파일이 없어지면 층이 빈다.
    REQUIRE(cook.scene.WriteFile("Config/Engine.json5",
                                 "{ \"TracePresets\": { \"default\": [\"log\"] } }\n"));
    CHECK(cook.Cook() == 0);
    REQUIRE(presets().Size() == 1);
    CHECK(presets()[0].View() == "log");
    REQUIRE(cook.scene.RemoveFile("Config/Engine.json5"));
    CHECK(cook.Cook() == 0);
    CHECK(presets().IsEmpty() && probe.atRegistration == 0);

    REQUIRE(cook.scene.WriteFile("Config/Engine.json5",
                                 "{ \"TracePresets\": { \"default\": [\"cpu\"] } }\n"));
    CHECK(cook.Cook() == 0);
    const usize registered = probe.registrations;
    REQUIRE(cook.scene.WriteFile("Config/Engine.json5", "{ \"NoSuchSection\": {} }\n"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("asset-cook: ") && cook.run.Error("Config/Engine.json5") &&
          cook.run.captured.out.IsEmpty());
    CHECK(probe.registrations == registered);
    // 거부된 파일은 앞 입력을 지우지 않는다(바꿈이 거부되면 옛 입력 유지 — 명령은 실패했다).
    CHECK(presets().Size() == 1);

    CommandScene engine("cook-command-project-settings-engine");
    REQUIRE(engine.ready && PrepareEngine(env.allocator, engine));
    REQUIRE(engine.WriteFile("Config/Engine.json5", "{ \"NoSuchSection\": {} }\n"));
    cook.run.context.engineDirectory = engine.root.Root();
    const StringView engineArgs[] = {"--engine", "--profile=Windows"};
    CHECK(cook.run.Cook(engineArgs) == 0);
}

namespace {

// 쿠킹한 Windows 매니페스트를 읽는다(정의는 아래).
Result<CookedManifest> ReadCooked(Allocator& allocator, CookScene& cook) noexcept;

// 엔진 필수 에셋 장면이다: 쿠킹 장면에 문맥 엔진 디렉터리(fixture)를 붙이고
// `/Engine/Materials/Rock` (Hard → `/Engine/Materials/Rock_extra`)을 임포트한 뒤 그
// AssetId(asset-list)를 잡는다.
struct RequiredScene {
    RequiredScene(AssetEnv& env, const char* tag, const char* engineTag) noexcept
        : cook(env.allocator, tag), engine(engineTag), id(env.allocator), json(env.allocator) {
        StringBuilder<512> source(env.allocator);
        ready = cook.ready && engine.ready && PrepareEngine(env.allocator, engine) &&
                engine.WriteFile("Rock.trock", "value=5\noutputs=extra\nreference=extra") &&
                source.TryAppendFormat("{}/Rock.trock", engine.root.Root());
        if (!ready) {
            return;
        }

        cook.run.context.engineDirectory = engine.root.Root();
        const StringView importArgs[] = {"/Engine/Materials/Rock", source.View(),
                                         cook.project.View()};
        const StringView listArgs[] = {"--mount=Engine", cook.project.View()};
        ready = cook.run.Import(importArgs) == 0 &&
                engine.Exists("Content/Materials/Rock.rasset") &&
                cook.run.Call(&RunAssetListCommand, listArgs) == 0;
        // 줄: `/Engine/Materials/Rock <AssetId> <타입 id>`.
        const StringView out = cook.run.captured.out.View();
        constexpr StringView Prefix = "/Engine/Materials/Rock ";
        for (usize at = 0; ready && at + Prefix.ByteCount() <= out.ByteCount(); ++at) {
            if ((at == 0 || out.Data()[at - 1] == '\n') &&
                out.SliceBytes(at, out.ByteCount() - at).StartsWith(Prefix)) {
                usize end = at + Prefix.ByteCount();
                while (end < out.ByteCount() && out.Data()[end] != ' ') {
                    ++end;
                }

                ready = static_cast<bool>(id.TryAssign(
                    out.SliceBytes(at + Prefix.ByteCount(), end - at - Prefix.ByteCount())));
                break;
            }
        }

        ready = ready && !id.IsEmpty() && Require("/Engine/Materials/Rock", id.View(), "TestAsset");
    }

    // EngineContent.json5을 항목 하나로 쓴다.
    bool Require(StringView path, StringView assetId, StringView type) noexcept {
        auto text = TryFormat(json.GetAllocator(),
                              "{{\"requiredAssets\": [{{\"path\": \"{}\", \"id\": \"{}\", "
                              "\"type\": \"{}\"}}]}}\n",
                              path, assetId, type);
        if (!text) {
            return false;
        }

        json = Move(text.Value());
        return engine.WriteFile("Config/EngineContent.json5", json.View());
    }

    CookScene cook;
    CommandScene engine;
    String id;
    String json;
    bool ready = false;
};

} // namespace

// 엔진 필수 에셋(10.4절 결정 2·4·5): 프로젝트 전체 쿠킹은 필수 에셋과 그 Hard 폐포를 더하고(targets
// 4 — 경로 힌트 `/Engine/...`), `/Game/` NeverCook은 `/Engine`을 걸지 않는다(targets 2). 부분
// 쿠킹에서도 필수 에셋이 남는다. 엔진 전용 쿠킹(`--engine`)은 엔진 쿠킹 루트에 필수 에셋을 담고
// `asset-load-cooked --engine`이 그 고정 id를 연다(런타임 lease 길). 필수 에셋을 NeverCook으로 걸면
// 오류 NeverCookReferenced다. 엔진 콘텐츠 설정이 바뀌면 부분 쿠킹은 IncompatibleCook이다.
TEST(AssetCookCommand_EngineRequiredAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RequiredScene scene(env, "cook-required", "cook-required-engine");
    REQUIRE(scene.ready);
    CookScene& cook = scene.cook;
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Out("asset-cook: Windows published targets 4 cooked 4 "));
    auto manifest = ReadCooked(env.allocator, cook);
    REQUIRE(manifest);
    bool engineEntry = false;
    for (const CookedManifestEntry& entry : manifest.Value().entries) {
        engineEntry = engineEntry || entry.pathHint.View() == "/Engine/Materials/Rock";
    }

    CHECK(engineEntry);
    CHECK(cook.Cook({"/Game/Rock"}) == 0);
    CHECK(cook.run.Out("published targets 4 ") && cook.run.Out(" partial\n"));

    // `/Game/` NeverCook은 엔진 필수 에셋을 막지 않는다.
    REQUIRE(cook.Settings("{\"neverCook\": [\"/Game/\"]}"));
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Out("published targets 2 "));

    // 필수 에셋을 NeverCook으로 걸면 오류다(게시하지 않음).
    REQUIRE(cook.Settings("{\"neverCook\": [\"/Engine/Materials/\"]}"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("NeverCookReferenced: ") && cook.run.Error(": error"));
    REQUIRE(cook.Settings(AlwaysAll));

    // 엔진 전용 쿠킹과 고정 id 로드.
    const StringView engineArgs[] = {"--engine", "--profile=Windows"};
    CHECK(cook.run.Cook(engineArgs) == 0);
    CHECK(cook.run.Out("asset-cook: Windows published targets 2 ") &&
          scene.engine.Exists("Saved/Cooked/Windows/CookedManifest.rman"));
    const StringView loadArgs[] = {"--engine", "--profile=Windows", scene.id.View()};
    CHECK(cook.run.Call(&RunAssetLoadCookedCommand, loadArgs) == 0);
    CHECK(cook.run.Out(" (/Engine/Materials/Rock) packages 2\n"));
    const StringView both[] = {"--engine", cook.project.View(), "--profile=Windows",
                               scene.id.View()};
    CHECK(cook.run.Call(&RunAssetLoadCookedCommand, both) == 2);

    // 엔진 콘텐츠 설정이 바뀌면 부분 쿠킹은 병합할 수 없다.
    CHECK(cook.Cook() == 0);
    REQUIRE(scene.engine.WriteFile("Config/EngineContent.json5", NoRequiredAssets));
    CHECK(cook.Cook({"/Game/Rock"}) == 1);
    CHECK(cook.run.Error("IncompatibleCook: "));
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Out("published targets 2 "));
}

// 엔진 필수 에셋 거부(10.4절 결정 1·3): EngineContent.json5이 없으면 설정 오류(NotFound), 항목 칸
// 위반은 `invalid requiredAssets[<n>].<칸>`, 검사 실패(없는 경로·다른 id·다른 타입)는 오류 진단으로
// 게시하지 않는다.
TEST(AssetCookCommand_EngineContentRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RequiredScene scene(env, "cook-required-rejects", "cook-required-rejects-engine");
    REQUIRE(scene.ready);
    CookScene& cook = scene.cook;
    REQUIRE(scene.engine.RemoveFile("Config/EngineContent.json5"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("InvalidSetting: ") &&
          cook.run.Error("Config/EngineContent.json5: the file does not exist (NotFound)"));

    struct Bad {
        StringView path;
        StringView id;
        StringView type;
        StringView expected;
    };
    const Bad bad[] = {
        {"/Game/Rock", scene.id.View(), "TestAsset", "invalid requiredAssets[0].path"},
        {"Engine/Rock", scene.id.View(), "TestAsset", "invalid requiredAssets[0].path"},
        {"/Engine/Materials/Rock", "nope", "TestAsset", "invalid requiredAssets[0].id"},
        {"/Engine/Materials/Rock", scene.id.View(), "Nope", "invalid requiredAssets[0].type"},
    };
    for (const Bad& item : bad) {
        REQUIRE(scene.Require(item.path, item.id, item.type));
        CHECK(cook.Cook() == 1);
        CHECK(cook.run.Error(item.expected));
    }

    REQUIRE(scene.engine.WriteFile(
        "Config/EngineContent.json5",
        "{\"requiredAssets\": [{\"path\": \"/Engine/A\", \"id\": "
        "\"00000000-0000-0000-0000-000000000001\", \"type\": \"TestAsset\"}, {\"path\": "
        "\"/engine/a\", \"id\": \"00000000-0000-0000-0000-000000000002\", \"type\": "
        "\"TestAsset\"}]}"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("invalid requiredAssets[1].path"));
    REQUIRE(scene.engine.WriteFile(
        "Config/EngineContent.json5",
        "{\"requiredAssets\": [{\"path\": \"/Engine/A\", \"id\": "
        "\"00000000-0000-0000-0000-000000000001\", \"type\": \"TestAsset\"}, {\"path\": "
        "\"/Engine/B\", \"id\": \"00000000-0000-0000-0000-000000000001\", \"type\": "
        "\"TestAsset\"}]}"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("invalid requiredAssets[1].id"));

    const auto fails = [&](StringView path, StringView assetId, StringView type,
                           StringView code) noexcept {
        return scene.Require(path, assetId, type) && cook.Cook() == 1 && cook.run.Error(code) &&
               cook.run.Out("not published");
    };
    CHECK(fails("/Engine/Materials/Nope", scene.id.View(), "TestAsset", "MissingDependency: "));
    CHECK(fails("/Engine/Materials/Rock", "00000000-0000-0000-0000-0000000000aa", "TestAsset",
                "MissingDependency: "));
    CHECK(cook.run.Error("(related /Engine/Materials/Rock)"));
    CHECK(fails("/Engine/Materials/Rock", scene.id.View(), "BaseGameAsset", "TypeMismatch: "));

    // `/Engine` 대상 임포트의 원본은 Engine 원본 루트 아래여야 한다(AssetSystem 4.7절 6 — 프로젝트
    // 디렉터리의 원본은 InvalidSource).
    const StringView outside[] = {"/Engine/Materials/Outside", cook.source.View(),
                                  cook.project.View()};
    cook.run.captured.error.Clear();
    CHECK(cook.run.Import(outside) == 1);
    CHECK(cook.run.Error("InvalidSource") &&
          !scene.engine.Exists("Content/Materials/Outside.rasset"));
}

// 에디터 전용 엔진 콘텐츠(10.5절 EE1): 엔진 필수 목록이 `/Engine/Editor` 아래를 가리키면 설정
// 오류(`invalid requiredAssets[0].path`), `/Engine/` 전체 지정은 에디터 콘텐츠를 진단 없이 빼고
// (매니페스트에 없음), 직접 지정은 경고 NeverCookReferenced다. 엔진 전용 쿠킹도 같다.
TEST(AssetCookCommand_EngineEditorContent) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RequiredScene scene(env, "cook-editor-content", "cook-editor-content-engine");
    REQUIRE(scene.ready);
    CookScene& cook = scene.cook;
    StringBuilder<512> source(env.allocator);
    REQUIRE(source.TryAppendFormat("{}/Rock.trock", scene.engine.root.Root()));
    const StringView importArgs[] = {"/Engine/Editor/Tool", source.View(), cook.project.View()};
    REQUIRE(cook.run.Import(importArgs) == 0);
    REQUIRE(scene.engine.Exists("Content/Editor/Tool.rasset"));

    REQUIRE(scene.Require("/Engine/Editor/Tool", scene.id.View(), "TestAsset"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("invalid requiredAssets[0].path"));
    REQUIRE(scene.Require("/Engine/Materials/Rock", scene.id.View(), "TestAsset"));

    REQUIRE(cook.Settings("{\"alwaysCook\": [\"/Game/\", \"/Engine/\"]}"));
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Out("published targets 4 ") && !cook.run.Error("NeverCookReferenced"));
    auto manifest = ReadCooked(env.allocator, cook);
    REQUIRE(manifest);
    bool editorEntry = false;
    for (const CookedManifestEntry& entry : manifest.Value().entries) {
        editorEntry = editorEntry || entry.pathHint.View().StartsWith("/Engine/Editor/");
    }

    CHECK(!editorEntry);

    REQUIRE(cook.Settings("{\"alwaysCook\": [\"/Game/\", \"/Engine/Editor/Tool\"]}"));
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Error("NeverCookReferenced: /Engine/Editor/Tool: warning") &&
          cook.run.Out("published targets 4 "));

    REQUIRE(
        scene.engine.WriteFile("Config/CookSettings.json5", "{\"alwaysCook\": [\"/Engine/\"]}"));
    const StringView engineArgs[] = {"--engine", "--profile=Windows"};
    CHECK(cook.run.Cook(engineArgs) == 0);
    CHECK(cook.run.Out("asset-cook: Windows published targets 2 ") &&
          !cook.run.Error("NeverCookReferenced"));
}

// 게임에 들지 않는 플러그인의 타입(Docs/Design/BuildTargets 3.15절 BD66): 앞서 쿠킹한 에셋의
// 타입이 꺼진 플러그인 것이 되면 재사용하지 않고 실패한다. 플러그인을 켜면 앞 결과를 다시 쓴다.
TEST(AssetCookCommand_ReportsTypesOutsideGame) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-plugin-types");
    REQUIRE(cook.ready);
    REQUIRE(cook.Cook() == 0);

    auto types = TryFormat(env.allocator,
                           "{{ \"schema\": 1, \"entries\": [ {{ \"kind\": \"type\", \"name\": "
                           "\"rocks::TestAsset\", \"id\": \"{}\" }} ] }}\n",
                           GeneratedType<TestAsset>::Id());
    REQUIRE(types);
    REQUIRE(cook.scene.MakeDirectory("Plugins") && cook.scene.MakeDirectory("Plugins/Stones") &&
            cook.scene.MakeDirectory("Plugins/Stones/Source") &&
            cook.scene.MakeDirectory("Plugins/Stones/Source/StoneRuntime"));
    REQUIRE(cook.scene.WriteFile(
        "Plugins/Stones/Stones.rocksplugin",
        "{ \"fileVersion\": 1, \"version\": 1, \"versionName\": \"1.0\", \"friendlyName\": "
        "\"Stones\", \"modules\": [ { \"name\": \"StoneRuntime\", \"type\": \"Runtime\" } ] }\n"));
    REQUIRE(cook.scene.WriteFile("Plugins/Stones/Source/StoneRuntime/StoneRuntime.rocksids.json",
                                 types.Value().View()));
    const auto writeProject = [&](StringView enabled) noexcept {
        auto text = TryFormat(env.allocator,
                              "{{ \"fileVersion\": 1, \"engineVersion\": \"0.1\", \"plugins\": "
                              "[ {{ \"name\": \"Stones\", \"enabled\": {} }} ] }}\n",
                              enabled);
        return text && cook.scene.WriteFile("Scene.rocksproject", text.Value().View());
    };

    REQUIRE(writeProject("false"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("TypeNotInGame") && cook.run.Error("/Game/Rock"));

    REQUIRE(writeProject("true"));
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Out("published targets 2 cooked 0 reused 2 "));
}

// 쿠킹 함수 오류: 쿠킹 루트의 Packages 자리가 파일이면 게시가 실패한다(실패 줄 1 — 보고서 없음).
TEST(AssetCookCommand_CookFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-fail");
    REQUIRE(cook.ready);
    REQUIRE(cook.scene.MakeDirectory("Saved") && cook.scene.MakeDirectory("Saved/Cooked") &&
            cook.scene.MakeDirectory("Saved/Cooked/Windows") &&
            cook.scene.WriteFile("Saved/Cooked/Windows/Packages", "file"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error(": the cook failed\n") && cook.run.Error("Saved/Cooked/Windows") &&
          cook.run.captured.out.IsEmpty() &&
          !cook.scene.Exists("Saved/Cooked/Windows/CookReport.json"));
}

// 설정 거부: 프로파일(엔진 파일 없음·id 형식·프로젝트 파일 JSON·id 다름·bulkAlignment), 쿠킹
// 규칙(JSON·대입 진단·alwaysCook·neverCook·PrimaryAsset 타입·디렉터리·크기 상한·읽기 오류).
TEST(AssetCookCommand_ConfigRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-config");
    REQUIRE(cook.ready);
    const auto rejects = [&](StringView profile, StringView expected) noexcept {
        const StringView args[] = {profile, cook.project.View()};
        const int32 code = cook.run.Cook(args);
        return code == 1 && cook.run.Error(expected) && cook.run.captured.out.IsEmpty();
    };

    CHECK(rejects("--profile=Nope",
                  "TargetProfiles/Nope.json5: the file does not exist (InvalidArgument)"));
    CHECK(
        rejects("--profile=No-pe",
                "asset-cook: InvalidSetting: TargetProfiles/No-pe: invalid id (InvalidArgument)"));

    REQUIRE(cook.scene.MakeDirectory("Config/TargetProfiles"));
    REQUIRE(cook.scene.WriteFile("Config/TargetProfiles/Windows.json5", "{"));
    CHECK(rejects("--profile=Windows", "Config/TargetProfiles/Windows.json5: invalid JSON5 at "));
    REQUIRE(cook.scene.WriteFile("Config/TargetProfiles/Windows.json5", "{\"id\": \"Other\"}"));
    CHECK(rejects("--profile=Windows", "Config/TargetProfiles/Windows.json5: invalid id"));
    REQUIRE(cook.scene.WriteFile("Config/TargetProfiles/Windows.json5", "{\"bulkAlignment\": 3}"));
    CHECK(rejects("--profile=Windows",
                  "InvalidSetting: TargetProfiles/Windows: invalid bulkAlignment"));
    REQUIRE(cook.scene.RemoveFile("Config/TargetProfiles/Windows.json5"));

    const auto settings = [&](StringView text, StringView expected) noexcept {
        return cook.Settings(text) && rejects("--profile=Windows", expected);
    };

    CHECK(settings("[", "Config/CookSettings.json5: invalid JSON5 at "));
    CHECK(settings("{\"nope\": 1}", "Config/CookSettings.json5: invalid values"));
    // JSON5로 읽는다(주석·따옴표 없는 키·끝 쉼표 — 문법은 통과하고 값에서 거부된다).
    CHECK(settings("// c\n{ nope: 1, }", "Config/CookSettings.json5: invalid values"));
    CHECK(cook.run.Error("asset-cook: UnknownProperty: "));
    CHECK(settings("{\"alwaysCook\": [\"/Game/\", \"bad\"]}", "invalid alwaysCook[1]"));
    CHECK(settings("{\"neverCook\": [\"bad\"]}", "invalid neverCook[0]"));
    CHECK(settings("{\"primaryAssets\": [{\"type\": \"Nope\", \"directories\": [\"/Game/\"]}]}",
                   "invalid primaryAssets[0].type"));
    CHECK(settings(
        "{\"primaryAssets\": [{\"type\": \"TestAsset\", \"directories\": [\"/Game/\", \"bad\"]}]}",
        "invalid primaryAssets[0].directories[1]"));
    CHECK(settings("{\"cultures\": [\"ko\", \"ko_kr\"]}", "invalid cultures[1] (NotNormalized)"));
    CHECK(
        settings("{\"cultures\": [\"ko\", \"ja\", \"ko\"]}", "invalid cultures[2] (listed twice)"));

    // 크기 상한(CapacityExceeded)과 읽기 오류(디렉터리 — 원인 오류 이름이 코드 자리).
    String large(env.allocator);
    REQUIRE(large.TryAppend("{\"alwaysCook\": [] }"));
    while (large.ByteCount() <= CookConfigMaxFileBytes) {
        REQUIRE(
            large.TryAppend("                                                                "));
    }

    CHECK(settings(large.View(),
                   "Config/CookSettings.json5: the file is too large (CapacityExceeded)"));
    REQUIRE(cook.scene.RemoveFile("Config/CookSettings.json5") &&
            cook.scene.MakeDirectory("Config/CookSettings.json5"));
    CHECK(rejects("--profile=Windows", "Config/CookSettings.json5: cannot read ("));
}

// 너겟 설정: 거부 칸마다 실패 줄, 읽기 오류, 열기 실패로 꺼지면 경고 뒤 쿠킹(0), required면 실패.
TEST(AssetCookCommand_NuggetSettings) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-nugget");
    REQUIRE(cook.ready);
    const auto rejects = [&](StringView text, StringView expected) noexcept {
        return cook.scene.WriteFile("Config/AssetNuggets.json5", text) && cook.Cook() == 1 &&
               cook.run.Error("Config/AssetNuggets.json5: ") && cook.run.Error(expected);
    };

    CHECK(rejects("{", "InvalidSetting: ") && cook.run.Error("invalid JSON5 at "));
    CHECK(rejects("[]", "the root is not an object"));
    CHECK(rejects("{\"nope\": 1}", "unknown key"));
    CHECK(rejects("/* JSON5 */ { nope: 1, }", "unknown key")); // 문법은 JSON5로 통과
    CHECK(rejects("{\"backend\": \"x\"}", "invalid backend"));
    CHECK(rejects("{\"required\": \"x\"}", "invalid required"));
    CHECK(rejects("{\"localPath\": 1}", "invalid localPath"));
    CHECK(rejects("{\"generation\": \"x\"}", "invalid generation"));
    String large(env.allocator);
    REQUIRE(large.TryAppend("{}"));
    while (large.ByteCount() <= NuggetSettingsMaxBytes) {
        REQUIRE(
            large.TryAppend("                                                                "));
    }

    CHECK(rejects(large.View(), "the file is too large (CapacityExceeded)"));
    REQUIRE(cook.scene.RemoveFile("Config/AssetNuggets.json5") &&
            cook.scene.MakeDirectory("Config/AssetNuggets.json5"));
    CHECK(cook.Cook() == 1 && cook.run.Error("Config/AssetNuggets.json5: cannot read ("));

    // 열기 실패(로컬 경로가 파일 아래)는 required가 아니면 경고 뒤 쿠킹, required면 실패 줄이다.
    REQUIRE(cook.scene.RemoveDirectory("Config/AssetNuggets.json5"));
    REQUIRE(cook.scene.WriteFile("Config/AssetNuggets.json5",
                                 "{\"localPath\": \"Rock.trock/nuggets\"}"));
    CHECK(cook.Cook() == 0);
    CHECK(cook.run.Error(": warning NuggetCacheDisabled\n") &&
          cook.run.Error("Rock.trock/nuggets") && cook.run.Out("published targets 2"));
    REQUIRE(cook.scene.WriteFile("Config/AssetNuggets.json5",
                                 "{\"localPath\": \"Rock.trock/nuggets\", \"required\": true}"));
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error(": cannot open the nugget cache\n") && cook.run.captured.out.IsEmpty());
}

// 사용법: 도움말 0, 형식 위반 2(표준 오류에 사용법), remote 대조 Unsupported 1, 프로젝트 없음 1.
TEST(AssetCookCommand_Usage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImporterState state;
    Run run(env.allocator, state);
    const StringView help[] = {"--help"};
    CHECK(run.Cook(help) == 0);
    CHECK(run.captured.out.View().StartsWith("usage: asset-cook --profile=<id>"));

    const auto usage = [&](std::initializer_list<StringView> args) noexcept {
        return run.Cook(Span<const StringView>(args.begin(), args.size())) == 2 &&
               run.captured.error.View().StartsWith("usage: asset-cook") &&
               run.captured.out.IsEmpty();
    };

    CHECK(usage({}));
    CHECK(usage({"/Game/A"}));
    CHECK(usage({"--profile="}));
    CHECK(usage({"--profile=Windows", "--profile=Windows"}));
    CHECK(usage({"--profile=Windows", "--json", "--json"}));
    CHECK(usage({"--profile=Windows", "--verify-nuggets", "--verify-nuggets"}));
    CHECK(usage({"--profile=Windows", "--verify-nuggets-source=local"}));
    CHECK(usage({"--profile=Windows", "--verify-nuggets", "--verify-nuggets-source=other"}));
    CHECK(usage({"--profile=Windows", "--wait=abc"}));
    CHECK(usage({"--profile=Windows", "--workers="}));
    CHECK(usage({"--profile=Windows", "--workers=0"}));
    CHECK(usage({"--profile=Windows", "--workers=-1"}));
    CHECK(usage({"--profile=Windows", "--workers=two"}));
    CHECK(usage({"--profile=Windows", "--workers=2", "--workers=3"}));
    CHECK(usage({"--profile=Windows", "--force"}));
    CHECK(usage({"--profile=Windows", ""}));
    CHECK(usage({"--help", "--profile=Windows"}));
    // 엔진 전용은 프로젝트·경로·대조 원천과 함께 쓰지 않는다(10.3.1절 A4f4 4번).
    CHECK(usage({"--engine", "--profile=Windows", "--project=X"}));
    CHECK(usage({"--engine", "--profile=Windows", "/Game/A"}));
    CHECK(usage(
        {"--engine", "--profile=Windows", "--verify-nuggets", "--verify-nuggets-source=local"}));
    CHECK(usage({"--engine", "--engine", "--profile=Windows"}));
    CHECK(usage({"--engine"}));

    const StringView remote[] = {"--profile=Windows", "--verify-nuggets",
                                 "--verify-nuggets-source=remote"};
    CHECK(run.Cook(remote) == 1);
    CHECK(run.captured.error.View() ==
          "asset-cook: Unsupported: remote: the Rockpile nugget backend is not available\n");

    CommandScene empty("cook-command-empty");
    REQUIRE(empty.ready);
    char missing[512] = {};
    FixedStringBuilder missingOption{Span<char>(missing)};
    REQUIRE(missingOption.TryAppendFormat("--project={}/Nope", empty.root.Root()));
    const StringView noProject[] = {"--profile=Windows", missingOption.View()};
    CHECK(run.Cook(noProject) == 1);
    CHECK(run.Error("asset-cook: ") && run.captured.out.IsEmpty());
}

// 처리기의 준비(Docs/Design/Abilities 3.6절): 명령마다 등록 바로 앞에 열린 세션으로 한 번 불린다.
// 실패하면 등록하지 않고 명령이 실패한다.
TEST(AssetCookCommand_PreparesProcessors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-prepare");
    REQUIRE(cook.ready);
    PrepareProbe probe(env.allocator);
    cook.run.context.cookProcessors = {&RecordPreparedRegistration, &probe, &RecordPrepare};
    CHECK(cook.Cook() == 0);
    CHECK(probe.prepared == 1 && probe.registered == 1 && probe.sessionOpen);
    CHECK(!probe.root.IsEmpty() &&
          probe.root.View().EndsWith(cook.scene.root.Root(), StringComparison::CaseSensitive));

    probe.error = ErrorCode::InvalidArgument;
    CHECK(cook.Cook() == 1);
    CHECK(cook.run.Error("asset-cook: InvalidArgument: cannot prepare cook processors"));
    CHECK(probe.prepared == 2 && probe.registered == 1);

    probe.error = ErrorCode::OutOfMemory;
    CHECK(cook.Cook() == -1);
    CHECK(probe.registered == 1);
}

namespace {

// 플러그인이 더한 처리기가 한 일을 적는 곳이다.
struct PluginCookRecord {
    uint32 registered = 0;
    uint32 cooked = 0;
};

// 쿠킹한 수를 세고 기본 쓰기로 쓰는 처리기다.
class PluginCookProbe final : public CookProcessor {
public:
    explicit PluginCookProbe(PluginCookRecord& record) noexcept : record_(&record) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0xF01A6E, 1}, Guid{0xF01A6E, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        ++record_->cooked;
        return CookProcessor::Cook(context);
    }

private:
    PluginCookRecord* record_;
};

// 플러그인의 처리기 묶음이다(시험 에셋 타입의 처리기 하나).
class PluginCookProbeSet final : public PluginCookProcessorSet {
public:
    explicit PluginCookProbeSet(PluginCookRecord& record) noexcept
        : record_(&record), probe_(record) {
    }

    Result<void> Register(ProductCookProcessors& product,
                          CookProcessorTable& table) noexcept override {
        (void)product;
        ++record_->registered;
        return table.Register(IdOf<TestAsset>(), probe_);
    }

private:
    PluginCookRecord* record_;
    PluginCookProbe probe_;
};

Result<UniquePtr<PluginCookProcessorSet>> MakePluginCookProbeSet(void* state,
                                                                 Allocator& allocator) noexcept {
    using Out = Result<UniquePtr<PluginCookProcessorSet>>;
    auto made =
        UniquePtr<PluginCookProbeSet>::TryMake(allocator, *static_cast<PluginCookRecord*>(state));
    return made ? Out::Success(UniquePtr<PluginCookProcessorSet>(Move(made.Value())))
                : Out::Failure(made.Error());
}

const ModuleEntry& PluginCookHostEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("PluginCookHost");
    return entry;
}

constexpr ModuleTableRow PluginCookHostRows[] = {
    {"PluginCookHost", &PluginCookHostEntry, nullptr, 0, LoadingPhase::None, false}};

// 제품 호스트(CommandletHost)처럼 명령마다 새 제품 묶음에 플러그인의 처리기를 등록한다.
struct PluginCookHost {
    Allocator* allocator = nullptr;
    ModuleLoader* modules = nullptr;
    UniquePtr<ProductCookProcessors> product;
};

Result<void> RegisterPluginCookHost(void* state, CookProcessorTable& table) noexcept {
    PluginCookHost& host = *static_cast<PluginCookHost*>(state);
    auto made =
        UniquePtr<ProductCookProcessors>::TryMake(*host.allocator, *host.allocator, nullptr);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    host.product = Move(made.Value());
    return RegisterPluginCookProcessors(*host.modules, *host.product, table);
}

} // namespace

// 플러그인이 호스트 서비스에 더한 처리기로 쿠킹한다(Docs/Design/BuildTargets 3.13절): 켠
// 플러그인의 에셋 타입은 그 처리기가 쿠킹하고 두 번째는 재사용한다. 묶음을 빼면(끈 플러그인) 키가
// 달라져 기본 처리기로 다시 쿠킹한다.
TEST(AssetCookCommand_CooksWithPluginProcessors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    auto loader = ModuleLoader::TryCreate(env.allocator, ModuleTable(PluginCookHostRows));
    REQUIRE(loader);
    PluginCookProcessorRegistry sets(env.allocator);
    PluginCookRecord record;
    REQUIRE(sets.Add("Foliage", &MakePluginCookProbeSet, &record));
    REQUIRE(loader.Value()->Services().Register(sets));
    ROCKS_ON_SCOPE_EXIT {
        (void)loader.Value()->Services().Unregister(sets);
    };

    CookScene cook(env.allocator, "cook-command-plugin-processors");
    REQUIRE(cook.ready);
    PluginCookHost host;
    host.allocator = &env.allocator;
    host.modules = loader.Value().Get();
    cook.run.context.cookProcessors = {&RegisterPluginCookHost, &host};
    CHECK(cook.Cook() == 0);
    CHECK(record.registered == 1 && record.cooked == 2);
    CHECK(cook.run.Out("published targets 2 cooked 2 reused 0 bytes "));

    CHECK(cook.Cook() == 0);
    CHECK(record.registered == 2 && record.cooked == 2);
    CHECK(cook.run.Out("published targets 2 cooked 0 reused 2 bytes 0\n"));

    REQUIRE(sets.Remove("Foliage"));
    CHECK(cook.Cook() == 0);
    CHECK(record.registered == 2 && record.cooked == 2);
    CHECK(cook.run.Out("published targets 2 cooked 2 reused 0 bytes "));
}

// Sparks 쿠킹 준비(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D10): 빈 값·중복·
// `--engine`과 함께는 사용법 오류, begin이 없는 호스트는 옵션을 받지 않는다(사용법 오류 2). begin은
// 처리기 등록 뒤 한 번 절대 경로(작업 디렉터리 기준)와 쿠킹 세션으로 불리고 end는 명령 끝에 한
// 번이다. begin 실패는 명령 실패이고 end를 부르지 않는다.
TEST(AssetCookCommand_SparksProgram) {
    AssetEnv env;
    REQUIRE(env.Ready());
    {
        ImporterState state;
        Run run(env.allocator, state);
        const auto usage = [&](std::initializer_list<StringView> args) noexcept {
            return run.Cook(Span<const StringView>(args.begin(), args.size())) == 2 &&
                   run.captured.error.View().StartsWith("usage: asset-cook") &&
                   run.captured.out.IsEmpty();
        };

        CHECK(usage({"--profile=Windows", "--sparks-program="}));
        CHECK(usage({"--profile=Windows", "--sparks-program=A", "--sparks-program=A"}));
        CHECK(usage({"--profile=Windows", "--sparks-program=A", "--sparks-program=B",
                     "--sparks-program=C", "--sparks-program=D"}));
        CHECK(usage({"--engine", "--profile=Windows", "--sparks-program=A"}));
        const StringView noHost[] = {"--profile=Windows", "--sparks-program=A"};
        CHECK(run.Cook(noHost) == 2);
        CHECK(run.captured.error.View() ==
              "asset-cook: --sparks-program needs a host with Sparks cook support\n");
    }

    CookScene cook(env.allocator, "cook-command-sparks");
    REQUIRE(cook.ready);
    ScriptSetupProbe probe;
    cook.run.context.cookProcessors = {&RecordScriptRegistration, &probe};
    cook.run.context.cookScripts = {&RecordScriptBegin, &RecordScriptEnd, &probe};
    CHECK(cook.Cook({"--sparks-program=Sparks/Program.sparkprogram.json"}) == 0);
    CHECK(probe.begins == 1 && probe.ends == 1);
    CHECK(probe.registeredAt == 0 && probe.begunAt == 1);
    CHECK(probe.sessionOpen);
    CHECK(probe.Program().EndsWith("Sparks/Program.sparkprogram.json",
                                   StringComparison::CaseSensitive) &&
          probe.Program() != "Sparks/Program.sparkprogram.json");

    // 옵션이 없으면 begin·end를 부르지 않는다.
    CHECK(cook.Cook() == 0);
    CHECK(probe.begins == 1 && probe.ends == 1);

    // 여러 목록은 받은 순서로 넘기고, begin이 준 묶음은 쿠킹 결과에 실린다.
    const uint8 clientPack[] = {1, 2, 3};
    const uint8 serverPack[] = {4, 5};
    const CookScriptProgramFile offered[] = {
        {CookedScriptProgramNoServer, Span<const uint8>(clientPack, 3)},
        {CookedScriptProgramNoClient, Span<const uint8>(serverPack, 2)}};
    probe.offered = offered;
    CHECK(cook.Cook({"--sparks-program=Client.json", "--sparks-program=Server.json", "--json"}) ==
          0);
    CHECK(probe.programs == 2);
    CHECK(probe.Program().EndsWith("Server.json", StringComparison::CaseSensitive));
    CHECK(cook.run.captured.out.View().Contains("ScriptProgram"));
    CHECK(cook.run.captured.out.View().Contains("NO_SERVER"));
    CHECK(cook.run.captured.out.View().Contains("NO_CLIENT"));
    CHECK(probe.begins == 2 && probe.ends == 2);

    // 묶음이 가리키는 에셋은 뿌리로 넘어간다: 없는 에셋이면 쿠킹이 실패한다.
    const AssetId absent[] = {asset_test::FixedId(0xFFFFFFFFull)};
    probe.assets = absent;
    CHECK(cook.Cook({"--sparks-program=Client.json"}) != 0);
    CHECK(probe.begins == 3 && probe.ends == 3);
    probe.assets = {};

    // 쓰지 못한 묶음은 그 구분을 말하고 실패한다.
    const CookScriptProgramFile empty[] = {{CookedScriptProgramAll, Span<const uint8>()}};
    probe.offered = empty;
    CHECK(cook.Cook({"--sparks-program=All.json"}) == 1);
    CHECK(cook.run.Error("could not write the Sparks program 'ALL'"));
    CHECK(probe.begins == 4 && probe.ends == 4);

    probe.beginError = ErrorCode::InvalidArgument;
    CHECK(cook.Cook({"--sparks-program=Sparks/Program.sparkprogram.json"}) == 1);
    CHECK(cook.run.Error("asset-cook: InvalidArgument: ") &&
          cook.run.Error("cannot prepare the Sparks program for cooking: the probe refused"));
    CHECK(probe.begins == 5 && probe.ends == 4);
}

// 출력 실패: 요약·JSON·진단 줄·경고 줄·설정 실패 줄의 쓰기 실패는 명령 오류다.
TEST(AssetCookCommand_OutputFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "cook-command-output");
    REQUIRE(cook.ready);
    cook.run.captured.failWrites = true;
    cook.run.captured.failStream = CommandletStream::Output;
    CHECK(cook.Cook() == -1);
    CHECK(cook.Cook({"--json"}) == -1);
    cook.run.captured.failStream = CommandletStream::Error;
    REQUIRE(cook.Settings("{\"alwaysCook\": [\"/Game/\", \"/Game/Missing\"]}"));
    CHECK(cook.Cook() == -1);
    REQUIRE(cook.Settings("{\"nope\": 1}"));
    CHECK(cook.Cook() == -1);
    REQUIRE(cook.Settings(AlwaysAll));
    REQUIRE(cook.scene.WriteFile("Config/AssetNuggets.json5",
                                 "{\"localPath\": \"Rock.trock/nuggets\"}"));
    CHECK(cook.Cook() == -1);
}

namespace {

// 쿠킹한 Windows 매니페스트를 읽는다.
Result<CookedManifest> ReadCooked(Allocator& allocator, CookScene& cook) noexcept {
    StringBuilder<512> path(allocator);
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (!path.TryAppendFormat("{}/Saved/Cooked/Windows/{}", cook.scene.root.Root(),
                              CookedManifestFileName) ||
        !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), CookedManifestMaxFileBytes,
                       bytes, existed) ||
        !existed) {
        return Result<CookedManifest>::Failure(ErrorCode::NotFound);
    }

    return ReadCookedManifest(allocator, bytes.View());
}

} // namespace

// asset-load-cooked(13.1절 A6): 쿠킹한 프로젝트에서 경로 힌트(대소문자 다르게)·AssetId로 로드하면
// 성공 줄(Rock과 Hard 의존 Rock_extra — packages 2)이다. 없는 경로 NotFound, 패키지 손상
// CorruptPackage, 다른 프로필의 매니페스트 없음, 프로필이 다른 매니페스트 IncompatibleCook, 사용법
// 오류(대상 없음·둘·잘못된 AssetId·프로필 없음).
TEST(AssetLoadCookedCommand_LoadsAndRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "load-cooked-command");
    REQUIRE(cook.ready);
    REQUIRE(cook.Cook() == 0);
    StringBuilder<512> project(env.allocator);
    REQUIRE(project.TryAppendFormat("--project={}", cook.scene.root.Root()));
    const auto load = [&](std::initializer_list<StringView> extra) noexcept {
        StringView args[8] = {project.View()};
        usize count = 1;
        for (StringView one : extra) {
            args[count++] = one;
        }

        return cook.run.Call(&RunAssetLoadCookedCommand, Span<const StringView>(args, count));
    };
    CHECK(load({"--profile=Windows", "/game/rock"}) == 0);
    CHECK(cook.run.Out("asset-load-cooked: Windows loaded ") &&
          cook.run.Out(" (/Game/Rock) packages 2\n"));

    auto manifest = ReadCooked(env.allocator, cook);
    REQUIRE(manifest);
    const CookedManifestEntry* rock = nullptr;
    for (const CookedManifestEntry& entry : manifest.Value().entries) {
        if (entry.pathHint.View() == "/Game/Rock") {
            rock = &entry;
        }
    }

    REQUIRE(rock != nullptr);
    StringBuilder<64> id(env.allocator);
    REQUIRE(id.TryAppendFormat("{}", rock->asset));
    CHECK(load({"--profile=Windows", id.View()}) == 0);
    CHECK(cook.run.Out(" (/Game/Rock) packages 2\n"));

    CHECK(load({"--profile=Windows", "/Game/Nope"}) == 1);
    CHECK(cook.run.Error("asset-load-cooked: NotFound: /Game/Nope: error NotFound\n"));
    CHECK(load({"--profile=Android", "/Game/Rock"}) == 1);
    CHECK(cook.run.Error("asset-load-cooked: NotFound: ") &&
          cook.run.Error("cannot read the cooked manifest"));

    // 프로필이 다른 매니페스트(Windows 쿠킹 결과를 Android 자리에 둠)는 IncompatibleCook이다.
    StringBuilder<512> windows(env.allocator);
    Array<uint8> bytes(env.allocator);
    bool existed = false;
    REQUIRE(windows.TryAppendFormat("{}/Saved/Cooked/Windows/{}", cook.scene.root.Root(),
                                    CookedManifestFileName) &&
            ReadWholeFile(platform::PhysicalFileSystem(), windows.View(),
                          CookedManifestMaxFileBytes, bytes, existed) &&
            existed);
    REQUIRE(cook.scene.MakeDirectory("Saved/Cooked/Android") &&
            cook.scene.WriteFile(
                "Saved/Cooked/Android/CookedManifest.rman",
                StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
    CHECK(load({"--profile=Android", "/Game/Rock"}) == 1);
    CHECK(cook.run.Error("asset-load-cooked: IncompatibleCook: "));

    // 패키지 손상: Rock 패키지 파일의 한 byte를 바꾸면 CorruptPackage다.
    StringBuilder<256> package(env.allocator);
    REQUIRE(package.TryAppend("Saved/Cooked/Windows/") &&
            AppendCookedPackagePath(package, rock->asset, rock->packageHash));
    StringBuilder<512> packagePath(env.allocator);
    REQUIRE(packagePath.TryAppendFormat("{}/{}", cook.scene.root.Root(), package.View()));
    Array<uint8> packageBytes(env.allocator);
    constexpr uint64 PackageReadMaxBytes = 64ull * 1024 * 1024;
    REQUIRE(ReadWholeFile(platform::PhysicalFileSystem(), packagePath.View(), PackageReadMaxBytes,
                          packageBytes, existed) &&
            existed && packageBytes.Size() > 100);
    packageBytes[100] ^= 1;
    REQUIRE(cook.scene.WriteFile(
        package.View(),
        StringView(reinterpret_cast<const char*>(packageBytes.Data()), packageBytes.Size())));
    CHECK(load({"--profile=Windows", "/Game/Rock"}) == 1);
    CHECK(cook.run.Error("asset-load-cooked: CorruptPackage: /Game/Rock: error "));

    const auto usage = [&](std::initializer_list<StringView> extra) noexcept {
        return load(extra) == 2 && cook.run.Error("usage: asset-load-cooked");
    };
    CHECK(usage({"--profile=Windows"}));
    CHECK(usage({"--profile=Windows", "/Game/A", "/Game/B"}));
    CHECK(usage({"--profile=Windows", "1234"}));
    // AssetId는 36자 소문자 표기만 받는다(구분자 없는 32자·대문자는 사용법 오류 — 다른 명령과
    // 같다).
    CHECK(usage({"--profile=Windows", "0123456789abcdef0123456789abcdef"}));
    CHECK(usage({"--profile=Windows", "01234567-89AB-CDEF-0123-456789ABCDEF"}));
    // 프로필 id 문법(경로 조각 — Saved/Cooked 밖을 가리키지 못한다).
    CHECK(usage({"--profile=../Windows", "/Game/Rock"}));
    CHECK(usage({"/Game/Rock"}));
    CHECK(usage({"--profile=Windows", "--profile=Windows", "/Game/Rock"}));
}

// asset-load-cooked --verify-sidecars(AS 20.5 7): writer로 만든 sidecar 패키지 하나와 그
// 매니페스트를 쿠킹 루트에 두면 대상 없이 `sidecars verified 1`이다. sidecar byte 하나를
// 바꾸면(같은 크기 — 블록 해시가 잡는다) CorruptPackage, sidecar가 없으면 MissingFile
// 줄(`(sidecar)`)·종료 코드 1이다. 대상도 주면 로드 줄 뒤에 검증 줄이다. `--verify-sidecars`를 두
// 번 주면 사용법 오류다.
TEST(AssetLoadCookedCommand_VerifySidecars) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "load-cooked-sidecars");
    REQUIRE(cook.ready);
    // 쿠킹 패키지(대표 에셋의 pixels bulk가 sidecar)와 sidecar를 쓴다.
    auto package =
        NewPackage(*env.source, env.source->OwnerAccess(), FixedId(4100), PackageKind::Cooked);
    REQUIRE(package);
    const ObjectHandle asset =
        Make<TestAsset>(*env.source, TestAssetType(), package.Value().Handle(), "");
    TestAsset* value = Pointer<TestAsset>(*env.source, asset);
    REQUIRE(value != nullptr);
    Array<uint8> pixels(env.allocator);
    constexpr usize PixelCount = 70000;
    REQUIRE(pixels.TryResize(PixelCount));
    for (usize index = 0; index < PixelCount; ++index) {
        pixels[index] = static_cast<uint8>(index * 7 + index / 251);
    }

    TestBulkSource bulk;
    value->pixels = bulk.Add(1, pixels.View(), PackageBulkPlacement::Sidecar);
    PackageWriteOptions options = CookedOptions();
    options.profileId = "Windows";
    options.bulkSource = &bulk;
    MemoryPackageSink packageSink(env.allocator);
    MemoryPackageSink sidecarSink(env.allocator);
    options.sidecar = &sidecarSink;
    auto written = WritePackage(env.allocator, *env.source, env.source->OwnerAccess(),
                                package.Value().Handle(), options, packageSink);
    REQUIRE(written && written.Value().sidecarBytes == sidecarSink.Bytes().Size());

    CookedManifest manifest(env.allocator);
    REQUIRE(manifest.profileId.TryAssign("Windows"));
    manifest.profileSettings = options.profileSettings;
    manifest.cookSettings = ContentHasher::Hash(pixels.View().Slice(0, 16));
    manifest.cookerVersion = options.cookerVersion;
    manifest.cookedBy = TestEngineVersion;
    auto added = manifest.entries.TryEmplaceBack(env.allocator);
    REQUIRE(added);
    CookedManifestEntry& entry = *added.Value();
    entry.asset = FixedId(4100);
    entry.type = TestAssetType();
    REQUIRE(entry.pathHint.TryAssign("/Game/Streamed"));
    entry.packageBytes = packageSink.Bytes().Size();
    entry.packageHash = ContentHasher::Hash(packageSink.Bytes());
    entry.sidecarBytes = written.Value().sidecarBytes;
    entry.sidecarHash = written.Value().sidecarHash;
    entry.cookKey = ContentHasher::Hash(pixels.View().Slice(16, 16));
    Array<uint8> manifestBytes(env.allocator);
    REQUIRE(WriteCookedManifest(env.allocator, manifest, manifestBytes));

    StringBuilder<256> packageName(env.allocator);
    StringBuilder<256> sidecarName(env.allocator);
    REQUIRE(packageName.TryAppend("Saved/Cooked/Windows/") &&
            AppendCookedPackagePath(packageName, entry.asset, entry.packageHash));
    REQUIRE(sidecarName.TryAppend("Saved/Cooked/Windows/") &&
            AppendCookedSidecarPath(sidecarName, entry.asset, entry.sidecarHash));
    StringBuilder<512> directory(env.allocator);
    const StringView packageView = packageName.View();
    usize slash = packageView.ByteCount();
    while (packageView.Data()[slash - 1] != '/') {
        --slash;
    }

    REQUIRE(directory.TryAppendFormat("{}/{}", cook.scene.root.Root(),
                                      StringView(packageView.Data(), slash - 1)));
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), directory.View().Data(),
                                        directory.View().ByteCount()));
    const auto text = [](Span<const uint8> bytes) noexcept {
        return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    };
    REQUIRE(cook.scene.WriteFile("Saved/Cooked/Windows/CookedManifest.rman",
                                 text(manifestBytes.View())));
    REQUIRE(cook.scene.WriteFile(packageName.View(), text(packageSink.Bytes())));
    REQUIRE(cook.scene.WriteFile(sidecarName.View(), text(sidecarSink.Bytes())));

    const auto load = [&](std::initializer_list<StringView> extra) noexcept {
        StringView args[8] = {cook.project.View()};
        usize count = 1;
        for (StringView one : extra) {
            args[count++] = one;
        }

        return cook.run.Call(&RunAssetLoadCookedCommand, Span<const StringView>(args, count));
    };
    CHECK(load({"--profile=Windows", "--verify-sidecars"}) == 0);
    CHECK(cook.run.Out("asset-load-cooked: Windows sidecars verified 1\n"));
    CHECK(load({"--profile=Windows", "/Game/Streamed", "--verify-sidecars"}) == 0);
    CHECK(cook.run.Out("asset-load-cooked: Windows loaded ") &&
          cook.run.Out(" (/Game/Streamed) packages 1\n") &&
          cook.run.Out("asset-load-cooked: Windows sidecars verified 1\n"));

    StringBuilder<64> id(env.allocator);
    REQUIRE(id.TryAppendFormat("{}", entry.asset));
    Array<uint8> damaged(env.allocator);
    REQUIRE(damaged.TryAppend(sidecarSink.Bytes()));
    damaged[damaged.Size() - 2] ^= 1;
    REQUIRE(cook.scene.WriteFile(sidecarName.View(), text(damaged.View())));
    CHECK(load({"--profile=Windows", "--verify-sidecars"}) == 1);
    StringBuilder<256> corrupt(env.allocator);
    REQUIRE(corrupt.TryAppendFormat(
        "asset-load-cooked: CorruptPackage: {}: error CorruptData (sidecar)\n", id.View()));
    CHECK(cook.run.Error(corrupt.View()));

    StringBuilder<512> sidecarPath(env.allocator);
    REQUIRE(sidecarPath.TryAppendFormat("{}/{}", cook.scene.root.Root(), sidecarName.View()));
    REQUIRE(platform::PhysicalFileSystem().Delete(sidecarPath.View().Data(),
                                                  sidecarPath.View().ByteCount()));
    CHECK(load({"--profile=Windows", "--verify-sidecars"}) == 1);
    StringBuilder<256> missing(env.allocator);
    REQUIRE(missing.TryAppendFormat(
        "asset-load-cooked: MissingFile: {}: error NotFound (sidecar)\n", id.View()));
    CHECK(cook.run.Error(missing.View()));

    CHECK(load({"--profile=Windows", "--verify-sidecars", "--verify-sidecars"}) == 2 &&
          cook.run.Error("usage: asset-load-cooked"));
    CHECK(load({"--profile=Windows"}) == 2);
}

// asset-load-cooked --verify-sidecars의 선택 sidecar(AS 21.1 6): Optional 배치 패키지 하나와 그
// 매니페스트를 두면 `sidecars verified 1`이고, 선택 파일이 없으면(쿠킹 결과 검증 — 런타임과 달리
// 실패) MissingFile `(optional sidecar)` 줄·종료 코드 1이다.
TEST(AssetLoadCookedCommand_VerifyOptionalSidecar) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookScene cook(env.allocator, "load-cooked-optional");
    REQUIRE(cook.ready);
    auto package =
        NewPackage(*env.source, env.source->OwnerAccess(), FixedId(4200), PackageKind::Cooked);
    REQUIRE(package);
    const ObjectHandle asset =
        Make<TestAsset>(*env.source, TestAssetType(), package.Value().Handle(), "");
    TestAsset* value = Pointer<TestAsset>(*env.source, asset);
    REQUIRE(value != nullptr);
    Array<uint8> pixels(env.allocator);
    constexpr usize PixelCount = 9000;
    REQUIRE(pixels.TryResize(PixelCount));
    for (usize index = 0; index < PixelCount; ++index) {
        pixels[index] = static_cast<uint8>(index * 11 + index / 97);
    }

    TestBulkSource bulk;
    value->pixels = bulk.Add(1, pixels.View(), PackageBulkPlacement::Optional);
    PackageWriteOptions options = CookedOptions();
    options.profileId = "Windows";
    options.bulkSource = &bulk;
    MemoryPackageSink packageSink(env.allocator);
    MemoryPackageSink sidecarSink(env.allocator);
    MemoryPackageSink optionalSink(env.allocator);
    options.sidecar = &sidecarSink;
    options.optionalSidecar = &optionalSink;
    auto written = WritePackage(env.allocator, *env.source, env.source->OwnerAccess(),
                                package.Value().Handle(), options, packageSink);
    REQUIRE(written && written.Value().optionalSidecarBytes == optionalSink.Bytes().Size() &&
            sidecarSink.Bytes().IsEmpty());

    CookedManifest manifest(env.allocator);
    REQUIRE(manifest.profileId.TryAssign("Windows"));
    manifest.profileSettings = options.profileSettings;
    manifest.cookSettings = ContentHasher::Hash(pixels.View().Slice(0, 16));
    manifest.cookerVersion = options.cookerVersion;
    manifest.cookedBy = TestEngineVersion;
    auto added = manifest.entries.TryEmplaceBack(env.allocator);
    REQUIRE(added);
    CookedManifestEntry& entry = *added.Value();
    entry.asset = FixedId(4200);
    entry.type = TestAssetType();
    REQUIRE(entry.pathHint.TryAssign("/Game/Optional"));
    entry.packageBytes = packageSink.Bytes().Size();
    entry.packageHash = ContentHasher::Hash(packageSink.Bytes());
    entry.optionalSidecarBytes = written.Value().optionalSidecarBytes;
    entry.optionalSidecarHash = written.Value().optionalSidecarHash;
    entry.cookKey = ContentHasher::Hash(pixels.View().Slice(16, 16));
    Array<uint8> manifestBytes(env.allocator);
    REQUIRE(WriteCookedManifest(env.allocator, manifest, manifestBytes));

    StringBuilder<256> packageName(env.allocator);
    StringBuilder<256> optionalName(env.allocator);
    REQUIRE(packageName.TryAppend("Saved/Cooked/Windows/") &&
            AppendCookedPackagePath(packageName, entry.asset, entry.packageHash));
    REQUIRE(optionalName.TryAppend("Saved/Cooked/Windows/") &&
            AppendCookedOptionalSidecarPath(optionalName, entry.asset, entry.optionalSidecarHash));
    StringBuilder<512> directory(env.allocator);
    const StringView packageView = packageName.View();
    usize slash = packageView.ByteCount();
    while (packageView.Data()[slash - 1] != '/') {
        --slash;
    }

    REQUIRE(directory.TryAppendFormat("{}/{}", cook.scene.root.Root(),
                                      StringView(packageView.Data(), slash - 1)));
    REQUIRE(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), directory.View().Data(),
                                        directory.View().ByteCount()));
    const auto text = [](Span<const uint8> bytes) noexcept {
        return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    };
    REQUIRE(cook.scene.WriteFile("Saved/Cooked/Windows/CookedManifest.rman",
                                 text(manifestBytes.View())));
    REQUIRE(cook.scene.WriteFile(packageName.View(), text(packageSink.Bytes())));
    REQUIRE(cook.scene.WriteFile(optionalName.View(), text(optionalSink.Bytes())));
    const auto load = [&]() noexcept {
        const StringView args[] = {cook.project.View(), "--profile=Windows", "--verify-sidecars"};
        return cook.run.Call(&RunAssetLoadCookedCommand, Span<const StringView>(args, 3));
    };
    CHECK(load() == 0);
    CHECK(cook.run.Out("asset-load-cooked: Windows sidecars verified 1\n"));

    StringBuilder<64> id(env.allocator);
    REQUIRE(id.TryAppendFormat("{}", entry.asset));
    StringBuilder<512> optionalPath(env.allocator);
    REQUIRE(optionalPath.TryAppendFormat("{}/{}", cook.scene.root.Root(), optionalName.View()));
    REQUIRE(platform::PhysicalFileSystem().Delete(optionalPath.View().Data(),
                                                  optionalPath.View().ByteCount()));
    CHECK(load() == 1);
    StringBuilder<256> missing(env.allocator);
    REQUIRE(missing.TryAppendFormat(
        "asset-load-cooked: MissingFile: {}: error NotFound (optional sidecar)\n", id.View()));
    CHECK(cook.run.Error(missing.View()));
}

// nugget-gc(13.1절 A6): 로컬 backend에 너겟 하나를 둔 뒤 큰 상한(바이트 최대·일수 포화)은 남기고,
// --max-bytes=0은 지운다(바이트 상한이 결정적으로 보장 — 시계에 기대지 않는다). off·rockpile 설정
// 줄, 읽기 전용 루트(tmp 자리가 파일) 줄, 사용법 오류(빠짐·문법·u32 넘침·두 번).
TEST(NuggetGcCommand_CollectsAndRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene("nugget-gc-command");
    REQUIRE(scene.ready);
    ImporterState state;
    Run run(env.allocator, state);
    StringBuilder<512> project(env.allocator);
    StringBuilder<512> nuggets(env.allocator);
    REQUIRE(project.TryAppendFormat("--project={}", scene.root.Root()) &&
            nuggets.TryAppendFormat("{}/{}", scene.root.Root(), NuggetDefaultLocalPath));
    {
        NuggetSystemClock clock;
        NuggetFileSystemBackend backend(env.allocator, platform::PhysicalFileSystem(),
                                        nuggets.View(), clock);
        REQUIRE(backend.Open());
        const uint8 value[] = {1, 2, 3, 4};
        const NuggetPutValue values[] = {{0, value}};
        ContentHash key;
        for (usize index = 0; index < ContentHash::Bytes; ++index) {
            key.bytes[index] = static_cast<uint8>(index + 1);
        }

        REQUIRE(backend.Put(NuggetBackendPut{NuggetBucketTexture, key, values}).status ==
                NuggetStatus::Stored);
    }

    const auto gc = [&](std::initializer_list<StringView> extra) noexcept {
        StringView args[8] = {project.View()};
        usize count = 1;
        for (StringView one : extra) {
            args[count++] = one;
        }

        return run.Call(&RunNuggetGcCommand, Span<const StringView>(args, count));
    };
    CHECK(gc({"--max-bytes=18446744073709551615", "--unused-days=4294967295"}) == 0);
    CHECK(run.Out("nugget-gc: removed 0 (0 bytes) kept 1 ("));
    CHECK(gc({"--max-bytes=0", "--unused-days=4294967295"}) == 0);
    CHECK(run.Out("nugget-gc: removed 1 (") && run.Out(" kept 0 (0 bytes) skipped 0"));

    REQUIRE(scene.MakeDirectory("Config") &&
            scene.WriteFile("Config/AssetNuggets.json5", "{\"backend\": \"off\"}"));
    CHECK(gc({"--max-bytes=0", "--unused-days=0"}) == 0);
    CHECK(run.Out("nugget-gc: the nugget cache is off\n"));
    REQUIRE(scene.WriteFile("Config/AssetNuggets.json5", "{\"backend\": \"rockpile\"}"));
    CHECK(gc({"--max-bytes=0", "--unused-days=0"}) == 1);
    CHECK(run.Error(
        "nugget-gc: Unsupported: rockpile: the Rockpile nugget backend is not available"));
    REQUIRE(scene.WriteFile("Config/AssetNuggets.json5", "{"));
    CHECK(gc({"--max-bytes=0", "--unused-days=0"}) == 1);
    CHECK(run.Error("nugget-gc: InvalidSetting: ") && run.Error("cannot read the nugget settings"));

    // 읽기 전용: 로컬 루트의 tmp 자리를 파일로 두면 tmp를 만들 수 없다.
    REQUIRE(scene.WriteFile("Config/AssetNuggets.json5",
                            "{\"backend\": \"filesystem\", \"localPath\": \"Shared\"}") &&
            scene.MakeDirectory("Shared") && scene.WriteFile("Shared/tmp", "file"));
    CHECK(gc({"--max-bytes=0", "--unused-days=0"}) == 1);
    CHECK(run.Error("nugget-gc: Unsupported: ") && run.Error("the nugget cache is read-only"));

    const auto usage = [&](std::initializer_list<StringView> extra) noexcept {
        return gc(extra) == 2 && run.Error("usage: nugget-gc");
    };
    CHECK(usage({"--max-bytes=0"}));
    CHECK(usage({"--unused-days=0"}));
    CHECK(usage({"--max-bytes=1x", "--unused-days=0"}));
    CHECK(usage({"--max-bytes=-1", "--unused-days=0"}));
    CHECK(usage({"--max-bytes=0", "--unused-days=4294967296"}));
    CHECK(usage({"--max-bytes=18446744073709551616", "--unused-days=0"}));
    CHECK(usage({"--max-bytes=0", "--max-bytes=0", "--unused-days=0"}));
    CHECK(usage({"--max-bytes=0", "--unused-days=0", "extra"}));
}

// nugget-gc --shared-shaders(9.2.5절): 여러 worktree가 함께 쓰는 셰이더 폴더만 정리하고, 옵션이
// 없으면 그 폴더를 건드리지 않는다. 폴더를 정하지 않았거나 --project와 함께 쓰면 사용법 오류다.
TEST(NuggetGcCommand_CollectsSharedShaders) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene("nugget-gc-shared");
    REQUIRE(scene.ready);
    ImporterState state;
    Run run(env.allocator, state);
    StringBuilder<512> project(env.allocator);
    StringBuilder<512> local(env.allocator);
    StringBuilder<512> relative(env.allocator);
    REQUIRE(project.TryAppendFormat("--project={}", scene.root.Root()) &&
            local.TryAppendFormat("{}/{}", scene.root.Root(), NuggetDefaultLocalPath) &&
            relative.TryAppendFormat("{}/SharedShaders", scene.root.Root()));
    auto shared = AbsoluteCommandPath(env.allocator, relative.View());
    REQUIRE(shared.IsOk());
    const StringView folders[] = {local.View(), shared.Value().View()};
    for (const StringView folder : folders) {
        NuggetSystemClock clock;
        NuggetFileSystemBackend backend(env.allocator, platform::PhysicalFileSystem(), folder,
                                        clock);
        REQUIRE(backend.Open());
        const uint8 value[] = {1, 2, 3, 4};
        const NuggetPutValue values[] = {{0, value}};
        REQUIRE(backend.Put(NuggetBackendPut{NuggetBucketShader, ContentHash{}, values}).status ==
                NuggetStatus::Stored);
    }

    const auto gc = [&run](std::initializer_list<StringView> args) noexcept {
        return run.Call(&RunNuggetGcCommand, Span<const StringView>(args.begin(), args.size()));
    };
    const StringView all = "--max-bytes=0";
    const StringView days = "--unused-days=4294967295";
    CHECK(gc({all, days, "--shared-shaders"}) == 2 && run.Error("ROCKS_SHADER_NUGGET_PATH"));

    REQUIRE(SetSharedShaderNuggetPath(shared.Value().View()));
    ROCKS_ON_SCOPE_EXIT {
        (void)SetSharedShaderNuggetPath(StringView());
    };
    CHECK(gc({project.View(), all, days, "--shared-shaders"}) == 2);
    CHECK(gc({all, days, "--shared-shaders", "--shared-shaders"}) == 2);
    // 프로젝트를 정리해도 공유 폴더는 그대로다.
    CHECK(gc({project.View(), all, days}) == 0 && run.Out("nugget-gc: removed 1 ("));
    CHECK(gc({"--max-bytes=18446744073709551615", days, "--shared-shaders"}) == 0);
    CHECK(run.Out("nugget-gc: removed 0 (0 bytes) kept 1 ("));
    CHECK(gc({all, days, "--shared-shaders"}) == 0);
    CHECK(run.Out("nugget-gc: removed 1 (") && run.Out(" kept 0 (0 bytes) skipped 0"));
}

namespace {

// 할당 실패 전수를 나눠 맡은 몫이다: count개 가운데 index번째(0부터)가 번호를 count칸씩 건너며
// 본다. 번호로 자른 구간이 아니라 전체 할당 수가 늘어도 빈틈이 없고, 뒤로 갈수록 오래 걸리는 시도가
// 고르게 나뉜다.
struct SweepPart {
    uint64 index = 0;
    uint64 count = 1;

    // 번호 allocations개 가운데 이 몫의 수다. 모든 몫을 더하면 allocations다.
    constexpr uint64 SizeOf(uint64 allocations) const noexcept {
        return (allocations + count - 1 - index) / count;
    }
};

// 오래 걸리는 명령의 전수를 나누는 수다. 몫마다 시험 하나라 프로세스를 나눠 돌릴 수 있다.
constexpr uint64 SweepPartCount = 3;

// 명령 한 번(call — 종료 코드, 함수 오류면 -1)을 failing의 n번째 할당 실패마다 부르고 OutOfMemory로
// 끝난 수를 돌려준다. 실패가 아니면 종료 코드는 expected이고 표준 출력에 out이 있다. 실패한 시도가
// 남긴 상태(staging·잠금·임시 파일·너겟)가 다음 시도를 막지 않는다. first번째 할당부터 part의 몫만
// 본다. 실패 없는 명령의 할당 수를 먼저 세어, 그 안의 몫을 하나도 빠뜨리지 않았는지 확인한다.
template <class Call>
uint32 SweepCommand(test::NFailAllocator& failing, Run& run, Call&& call, int32 expected,
                    StringView out, uint64 first = 1, SweepPart part = {}) noexcept {
    failing.DisableFailure();
    CHECK(call() == expected && run.Out(out));
    const uint64 total = failing.Attempts();
    CHECK(first <= total);
    const uint64 swept = first <= total ? total - first + 1 : 0;
    uint64 allParts = 0;
    for (uint64 index = 0; index < part.count; ++index) {
        allParts += SweepPart{index, part.count}.SizeOf(swept);
    }

    CHECK(allParts == swept);
    uint32 failures = 0;
    uint64 tried = 0;
    for (uint64 attempt = first + part.index;; attempt += part.count) {
        failing.FailOnAttempt(attempt);
        const int32 code = call();
        const bool exhausted = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (code == -1) {
            ++failures;
            CHECK(run.lastError == ErrorCode::OutOfMemory && !exhausted);
        } else {
            CHECK(code == expected && run.Out(out));
        }

        tried += attempt <= total ? 1 : 0;
        // 앞선 실패의 흔적으로 이번 할당 수가 달라져도 total까지는 모두 본다.
        if (exhausted && attempt > total) {
            CHECK(tried == part.SizeOf(swept));
            return failures;
        }
    }
}

} // namespace

namespace {

// 할당의 크기와 맞춤을 순서대로 적는다(명령 두 개가 어디서 갈라지는지 찾는다).
class RecordingAllocator final : public Allocator {
public:
    explicit RecordingAllocator(Allocator& allocator) noexcept
        : sizes(allocator), allocator_(allocator) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        ready = ready && static_cast<bool>(sizes.TryPushBack(bytes * 64 + alignment));
        return allocator_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return allocator_.Deallocate(address);
    }

    Array<uint64> sizes;
    bool ready = true;

private:
    Allocator& allocator_;
};

// 할당 실패 전수의 장면이다: 한 번 쿠킹한 프로젝트에서 명령을 worker 없이 부른다(할당을 세는
// Allocator를 한 스레드만 부르고, 시도마다 스레드를 만들고 닫지 않는다 — 풀의 할당 실패는
// AssetCommandWorkers_AllocationFailures가 본다).
struct SweepScene {
    explicit SweepScene(const char* tag) noexcept
        : cook(env.allocator, tag), failing(env.allocator) {
        cook.run.context.workerLimit = 0;
        ready = env.Ready() && cook.ready && cook.Cook() == 0;
        cook.run.context.allocator = &failing;
    }

    ~SweepScene() {
        cook.run.context.allocator = &env.allocator;
    }

    // args로 부른 쿠킹이 하는 할당을 sizes에 적는다.
    bool Record(std::initializer_list<StringView> args, Array<uint64>& sizes) noexcept {
        RecordingAllocator recording(env.allocator);
        cook.run.context.allocator = &recording;
        const int32 code = cook.Cook(args);
        cook.run.context.allocator = &failing;
        if (code != 0 || !recording.ready) {
            return false;
        }

        sizes = Move(recording.sizes);
        return true;
    }

    AssetEnv env;
    CookScene cook;
    test::NFailAllocator failing;
    bool ready = false;
};

} // namespace

// 할당 실패 전수(14.1.119 후속 1번): 명령 문맥 Allocator의 n번째 할당이 실패하면 명령 함수는
// OutOfMemory로 실패하고(진단 줄로 바꾸지 않는다 — 호스트가 쓴다), 실패가 없으면 기준과 같은 종료
// 코드·출력이다. 같은 프로젝트에서 이어 부르므로 실패한 시도의 흔적이 다음 시도를 막지 않는지도
// 본다. 명령마다 시험 하나이고, 오래 걸리는 명령은 몫마다 하나다(나눠 돌릴 수 있게 — 할당이
// 수천 번이고 시도마다 명령을 처음부터 다시 부른다).
namespace {

// asset-cook --verify-nuggets: 전체 쿠킹 — 너겟 비교·게시다.
void SweepVerifyCook(const char* tag, uint64 index) noexcept {
    SweepScene scene(tag);
    REQUIRE(scene.ready);
    CHECK(SweepCommand(
              scene.failing, scene.cook.run,
              [&]() noexcept { return scene.cook.Cook({"--verify-nuggets"}); }, 0,
              "published targets 2 cooked 2 reused 0 bytes ", 1,
              SweepPart{index, SweepPartCount}) > 0);
}

} // namespace

static_assert(SweepPartCount == 3); // 아래 시험이 몫마다 하나씩이다.

TEST(AssetCommands_AllocationFailuresVerifyCook1) {
    SweepVerifyCook("command-allocation-verify-1", 0);
}

TEST(AssetCommands_AllocationFailuresVerifyCook2) {
    SweepVerifyCook("command-allocation-verify-2", 1);
}

TEST(AssetCommands_AllocationFailuresVerifyCook3) {
    SweepVerifyCook("command-allocation-verify-3", 2);
}

// asset-cook: 전부 재사용이다. 앞부분(세션 열기, 프로필, 클래스 기본값)은 --verify-nuggets 쿠킹과
// 같은 할당을 같은 순서로 하고 위 시험들이 하나씩 실패시켰으므로, 둘이 갈라지는 할당부터 본다.
TEST(AssetCommands_AllocationFailuresReuseCook) {
    SweepScene scene("command-allocation-reuse");
    REQUIRE(scene.ready);
    Array<uint64> verify(scene.env.allocator);
    Array<uint64> reuse(scene.env.allocator);
    REQUIRE(scene.Record({"--verify-nuggets"}, verify) && scene.Record({}, reuse));
    usize shared = 0;
    while (shared < verify.Size() && shared < reuse.Size() && verify[shared] == reuse[shared]) {
        ++shared;
    }

    REQUIRE(shared < reuse.Size());
    CHECK(SweepCommand(
              scene.failing, scene.cook.run, [&]() noexcept { return scene.cook.Cook(); }, 0,
              "published targets 2 cooked 0 reused 2 bytes 0\n", shared + 1) > 0);
}

TEST(AssetCommands_AllocationFailuresLoadCooked) {
    SweepScene scene("command-allocation-load");
    REQUIRE(scene.ready);
    const StringView load[] = {scene.cook.project.View(), "--profile=Windows", "/game/rock"};
    CHECK(SweepCommand(
              scene.failing, scene.cook.run,
              [&]() noexcept { return scene.cook.run.Call(&RunAssetLoadCookedCommand, load); }, 0,
              " (/Game/Rock) packages 2\n") > 0);
}

TEST(AssetCommands_AllocationFailuresNuggetGc) {
    SweepScene scene("command-allocation-gc");
    REQUIRE(scene.ready);
    const StringView gc[] = {scene.cook.project.View(), "--max-bytes=18446744073709551615",
                             "--unused-days=4294967295"};
    CHECK(SweepCommand(
              scene.failing, scene.cook.run,
              [&]() noexcept { return scene.cook.run.Call(&RunNuggetGcCommand, gc); }, 0,
              "nugget-gc: removed 0 (0 bytes) kept ") > 0);
}

namespace {

// class-defaults-dump: 등록된 클래스마다 할당하므로 클래스가 늘수록 오래 걸린다.
void SweepClassDefaults(const char* tag, uint64 index) noexcept {
    SweepScene scene(tag);
    REQUIRE(scene.ready);
    CHECK(SweepCommand(
              scene.failing, scene.cook.run,
              [&]() noexcept { return scene.cook.run.Call(&RunClassDefaultsDumpCommand, {}); }, 0,
              " present ", 1, SweepPart{index, SweepPartCount}) > 0);
}

} // namespace

TEST(AssetCommands_AllocationFailuresClassDefaults1) {
    SweepClassDefaults("command-allocation-defaults-1", 0);
}

TEST(AssetCommands_AllocationFailuresClassDefaults2) {
    SweepClassDefaults("command-allocation-defaults-2", 1);
}

TEST(AssetCommands_AllocationFailuresClassDefaults3) {
    SweepClassDefaults("command-allocation-defaults-3", 2);
}

// 명령의 worker 풀: 상한이 0이면 띄우지 않고, 할당이 실패하면 풀 없이(직렬로) 이어 간다.
TEST(AssetCommandWorkers_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CHECK(ScanScheduler(env.allocator, 0).Get() == nullptr);
    CHECK(CookWorkScheduler(env.allocator, 0).Get() == nullptr);
    test::NFailAllocator failing(env.allocator);
    const auto sweep = [&](auto start) noexcept {
        for (uint64 attempt = 1;; ++attempt) {
            failing.FailOnAttempt(attempt);
            const bool started = start();
            const bool exhausted = failing.Attempts() < attempt;
            failing.DisableFailure();
            CHECK(started == (exhausted && platform::LogicalProcessorCount() > 1));
            if (exhausted) {
                return;
            }
        }
    };
    sweep([&]() noexcept { return ScanScheduler(failing, 2).Get() != nullptr; });
    sweep([&]() noexcept { return CookWorkScheduler(failing, 2).Get() != nullptr; });
}

namespace {

using CommandFunction = Result<int32> (*)(void*, Span<const StringView>, CommandletOutput&);

// 출력 쓰기 전수(14.1.119 후속 2번) 한 시나리오다: prepare(실패 없음 — 같은 출발 상태를 만든다)
// 뒤 쓰기 수를 0으로 두고 call(종료 코드, 함수 오류면 -1)을 부른다. 기준(실패 없음)은 expected
// 종료 코드이고 쓰기가 하나 이상이다. 그 쓰기 수 N에 대해 n = 1..N번째 쓰기가 실패하면 call은
// 함수 오류 Busy(넣은 오류 그대로)이고 실패한 쓰기 뒤로는 쓰지 않는다.
template <class Prepare, class Call>
bool SweepOutput(Run& run, Prepare&& prepare, Call&& call, int32 expected) noexcept {
    prepare();
    run.captured.writes = 0;
    const int32 baseline = call();
    const uint64 total = run.captured.writes;
    bool ok = baseline == expected && total > 0;
    for (uint64 attempt = 1; attempt <= total; ++attempt) {
        prepare();
        run.captured.writes = 0;
        run.captured.failAtWrite = attempt;
        const int32 code = call();
        run.captured.failAtWrite = 0;
        ok = ok && code == -1 && run.lastError == ErrorCode::Busy && run.captured.writes == attempt;
    }

    return ok;
}

// 출력 실패 전수 장면이다: 쿠킹 장면(Rock·Rock_extra 임포트·쿠킹 규칙)과 원본 하나(Plain — 출력
// 없음), 프로젝트 옵션을 붙여 명령을 부르는 도구. 문맥이 AssetCommandContext인 명령과 Allocator인
// 명령(색인 검증·고아 목록·색인 재구성·별칭)을 가른다(CommandletHost 등록과 같다).
struct OutputScene {
    OutputScene(Allocator& allocator, const char* tag) noexcept : cook(allocator, tag) {
        ready = cook.ready && cook.scene.WriteFile("Plain.trock", "value=3") &&
                plain.TryAppendFormat("{}/Plain.trock", cook.scene.root.Root());
    }

    int32 Asset(CommandFunction command, std::initializer_list<StringView> extra) noexcept {
        return Invoke(command, &cook.run.context, extra);
    }

    int32 Plain(CommandFunction command, std::initializer_list<StringView> extra) noexcept {
        return Invoke(command, cook.run.context.allocator, extra);
    }

    int32 Invoke(CommandFunction command, void* context, std::initializer_list<StringView> extra,
                 bool withProject = true) noexcept {
        StringView args[8] = {cook.project.View()};
        usize count = withProject ? 1 : 0;
        for (StringView one : extra) {
            args[count++] = one;
        }

        Run& run = cook.run;
        run.captured.out.Clear();
        run.captured.error.Clear();
        CommandletOutput output = run.captured.Output();
        auto ran = command(context, Span<const StringView>(args, count), output);
        run.lastError = ran ? ErrorCode::None : ran.Error();
        return ran ? ran.Value() : -1;
    }

    // 준비 단계로 부른다(종료 코드는 보지 않는다).
    void Quietly(CommandFunction command, std::initializer_list<StringView> extra) noexcept {
        (void)Asset(command, extra);
    }

    CookScene cook;
    char plainText[512] = {};
    FixedStringBuilder plain{Span<char>(plainText)};
    bool ready = false;
};

} // namespace

// 마운트 목록(Docs/Design/AssetSystem 4.7절 4): asset-list 기본은 모든 마운트(시험 엔진 디렉터리의
// `Content/` — 원시 파일은 무시)이고 `--mount=Game|Engine`(대소문자 무시)·`--under=/Engine`으로
// 거른다. 모르는 마운트는 사용법 오류(2)다.
TEST(AssetCommands_ListMounts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OutputScene scene(env.allocator, "list-mounts");
    REQUIRE(scene.ready);
    CommandScene engine("list-mounts-engine");
    REQUIRE(engine.ready);
    StringBuilder<512> rock(env.allocator);
    REQUIRE(rock.TryAppendFormat("{}/Content/Rock.rasset", scene.cook.scene.root.Root()));
    Array<uint8> bytes(env.allocator);
    bool existed = false;
    REQUIRE(
        ReadWholeFile(platform::PhysicalFileSystem(), rock.View(), 1024 * 1024, bytes, existed) &&
        existed);
    REQUIRE(
        engine.MakeDirectory("Content") && engine.MakeDirectory("Content/Materials") &&
        engine.MakeDirectory("Content/Splash") &&
        engine.WriteFile("Content/Splash/Logo.png", "raw") &&
        engine.WriteFile("Content/Materials/Rock.rasset",
                         StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
    scene.cook.run.context.engineDirectory = engine.root.Root();
    Run& run = scene.cook.run;

    CHECK(scene.Asset(&RunAssetListCommand, {}) == 0);
    CHECK(run.Out("/Engine/Materials/Rock ") && run.Out("/Game/Rock "));
    CHECK(!run.Out("Logo"));
    CHECK(scene.Asset(&RunAssetListCommand, {"--mount=Engine"}) == 0);
    CHECK(run.Out("/Engine/Materials/Rock ") && !run.Out("/Game/"));
    CHECK(scene.Asset(&RunAssetListCommand, {"--mount=game"}) == 0);
    CHECK(run.Out("/Game/Rock ") && !run.Out("/Engine/"));
    CHECK(scene.Asset(&RunAssetListCommand, {"--under=/engine"}) == 0);
    CHECK(run.Out("/Engine/Materials/Rock ") && !run.Out("/Game/"));
    CHECK(scene.Asset(&RunAssetListCommand, {"--mount=Engine", "--under=/Game"}) == 0);
    CHECK(run.captured.out.View().IsEmpty());
    CHECK(scene.Asset(&RunAssetListCommand, {"--mount=Plugin"}) == 2);
    CHECK(scene.Asset(&RunAssetListCommand, {"--mount="}) == 2);
}

// 출력 실패 전수(14.1.119 후속 2번): 에셋 명령마다 성공·실행 실패 진단 줄·사용법 오류 출력의 n번째
// 쓰기를 실패시키면 명령 함수는 그 오류(Busy)로 끝나고 더 쓰지 않는다(종료 코드나 다른 오류로
// 바꾸지 않는다 — 호스트가 프로세스 오류로 바꾼다). 상태를 바꾸는 명령은 시도마다 같은 출발 상태를
// 만든다.
TEST(AssetCommands_OutputFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    OutputScene scene(env.allocator, "command-output");
    REQUIRE(scene.ready);
    Run& run = scene.cook.run;
    REQUIRE(scene.cook.Cook() == 0);
    const auto none = []() noexcept {};
    const auto sweep = [&](auto&& prepare, auto&& call, int32 expected) noexcept {
        return SweepOutput(run, prepare, call, expected);
    };

    // 색인·조회(잠금 없음).
    CHECK(sweep(none, [&]() noexcept { return scene.Asset(&RunAssetListCommand, {}); }, 0));
    CHECK(sweep(
        none, [&]() noexcept { return scene.Asset(&RunAssetListCommand, {"--type=Nope"}); }, 1));
    CHECK(sweep(
        none, [&]() noexcept { return scene.Asset(&RunAssetInfoCommand, {"/Game/Rock"}); }, 0));
    CHECK(sweep(
        none,
        [&]() noexcept { return scene.Asset(&RunAssetInfoCommand, {"/Game/Rock", "--json"}); }, 0));
    CHECK(sweep(
        none, [&]() noexcept { return scene.Asset(&RunAssetInfoCommand, {"/Game/Nope"}); }, 1));
    CHECK(sweep(none, [&]() noexcept { return scene.Plain(&RunAssetIndexVerifyCommand, {}); }, 0));
    CHECK(sweep(none, [&]() noexcept { return scene.Plain(&RunAssetIndexRebuildCommand, {}); }, 0));

    // 편집(쓰기 잠금): 시도마다 같은 출발 상태.
    const auto removeMade = [&]() noexcept {
        scene.Quietly(&RunAssetDeleteCommand, {"/Game/Made", "--force"});
    };
    CHECK(sweep(
        removeMade,
        [&]() noexcept {
            return scene.Asset(&RunAssetNewCommand, {"TestAsset", "/Game/Made", "value=7"});
        },
        0));
    scene.Quietly(&RunAssetNewCommand, {"TestAsset", "/Game/Made", "value=7"});
    // 성공한 asset-set은 쓰지 않는다 — 실패 진단 줄을 본다.
    CHECK(sweep(
        none, [&]() noexcept { return scene.Asset(&RunAssetSetCommand, {"/Game/Made", "nope=1"}); },
        1));
    const auto removeCopy = [&]() noexcept {
        scene.Quietly(&RunAssetDeleteCommand, {"/Game/Copy", "--force"});
    };
    CHECK(sweep(
        removeCopy,
        [&]() noexcept {
            return scene.Asset(&RunAssetDuplicateCommand, {"/Game/Made", "/Game/Copy"});
        },
        0));
    const auto copyAgain = [&]() noexcept {
        scene.Quietly(&RunAssetDeleteCommand, {"/Game/Moved", "--force"});
        removeCopy();
        scene.Quietly(&RunAssetDuplicateCommand, {"/Game/Made", "/Game/Copy"});
    };
    CHECK(sweep(
        copyAgain,
        [&]() noexcept { return scene.Asset(&RunAssetMoveCommand, {"/Game/Copy", "/Game/Moved"}); },
        0));
    CHECK(sweep(none, [&]() noexcept { return scene.Plain(&RunAssetAliasListCommand, {}); }, 0));
    CHECK(sweep(
        none, [&]() noexcept { return scene.Plain(&RunAssetAliasRemoveCommand, {"/Game/Nope"}); },
        1));
    const auto aliasAgain = [&]() noexcept {
        copyAgain();
        scene.Quietly(&RunAssetMoveCommand, {"/Game/Copy", "/Game/Moved"});
    };
    CHECK(sweep(
        aliasAgain,
        [&]() noexcept { return scene.Plain(&RunAssetAliasRemoveCommand, {"/Game/Copy"}); }, 0));
    CHECK(sweep(none, [&]() noexcept { return scene.Plain(&RunAssetAliasPruneCommand, {}); }, 0));
    const auto movedAgain = [&]() noexcept {
        scene.Quietly(&RunAssetDuplicateCommand, {"/Game/Made", "/Game/Moved"});
    };
    CHECK(sweep(
        movedAgain, [&]() noexcept { return scene.Asset(&RunAssetDeleteCommand, {"/Game/Moved"}); },
        0));
    const auto duplicateFile = [&]() noexcept {
        (void)scene.cook.scene.RemoveFile("Content/Dup.rasset");
        (void)scene.cook.scene.CopyFile("Content/Made.rasset", "Content/Dup.rasset");
    };
    CHECK(sweep(
        duplicateFile,
        [&]() noexcept { return scene.Asset(&RunAssetFixDuplicateIdCommand, {"/Game/Dup"}); }, 0));
    CHECK(sweep(
        none,
        [&]() noexcept { return scene.Asset(&RunAssetFixDuplicateIdCommand, {"/Game/Made"}); }, 1));
    CHECK(sweep(
        none, [&]() noexcept { return scene.Asset(&RunAssetOrphansDeleteCommand, {"/Game/Made"}); },
        1));
    // 고아 출력: Orph(Hard 참조 → Orph_extra)를 임포트한 뒤 owner 패키지 파일을 지운다.
    const auto makeOrphan = [&]() noexcept {
        scene.Quietly(&RunAssetDeleteCommand, {"/Game/Orph_extra", "--force"});
        scene.Quietly(&RunAssetImportCommand, {"/Game/Orph", scene.cook.source.View()});
        (void)scene.cook.scene.RemoveFile("Content/Orph.rasset");
    };
    makeOrphan();
    CHECK(sweep(none, [&]() noexcept { return scene.Plain(&RunAssetOrphansListCommand, {}); }, 0));
    CHECK(sweep(
        makeOrphan,
        [&]() noexcept { return scene.Asset(&RunAssetOrphansDeleteCommand, {"/Game/Orph_extra"}); },
        0));

    // 임포트·재임포트.
    const auto removeNew = [&]() noexcept {
        scene.Quietly(&RunAssetDeleteCommand, {"/Game/New", "--force"});
    };
    CHECK(sweep(
        removeNew,
        [&]() noexcept {
            return scene.Asset(&RunAssetImportCommand, {"/Game/New", scene.plain.View()});
        },
        0));
    CHECK(sweep(
        none, [&]() noexcept { return scene.Asset(&RunAssetReimportCommand, {"/Game/Rock"}); }, 0));

    // 쿠킹(요약·JSON·경고·설정 거부)·로드·너겟·클래스 기본값.
    CHECK(sweep(none, [&]() noexcept { return scene.cook.Cook(); }, 0));
    CHECK(sweep(none, [&]() noexcept { return scene.cook.Cook({"--json"}); }, 0));
    REQUIRE(scene.cook.Settings("{\"alwaysCook\": [\"/Game/\", \"/Game/Missing\"]}"));
    CHECK(sweep(none, [&]() noexcept { return scene.cook.Cook(); }, 0));
    REQUIRE(scene.cook.Settings("{\"nope\": 1}"));
    CHECK(sweep(none, [&]() noexcept { return scene.cook.Cook(); }, 1));
    REQUIRE(scene.cook.Settings(AlwaysAll));
    CHECK(sweep(
        none,
        [&]() noexcept {
            return scene.Asset(&RunAssetLoadCookedCommand, {"--profile=Windows", "/Game/Rock"});
        },
        0));
    CHECK(sweep(
        none,
        [&]() noexcept {
            return scene.Asset(&RunAssetLoadCookedCommand, {"--profile=Windows", "/Game/Nope"});
        },
        1));
    CHECK(sweep(
        none,
        [&]() noexcept {
            return scene.Asset(&RunNuggetGcCommand,
                               {"--max-bytes=18446744073709551615", "--unused-days=0"});
        },
        0));
    CHECK(sweep(none, [&]() noexcept { return run.Call(&RunClassDefaultsDumpCommand, {}); }, 0));
    const StringView bogus[] = {"--bogus"};
    CHECK(sweep(none, [&]() noexcept { return run.Call(&RunClassDefaultsDumpCommand, bogus); }, 2));

    // 사용법 오류(명령마다 모르는 옵션).
    const CommandFunction assetCommands[] = {
        &RunAssetListCommand,          &RunAssetInfoCommand,
        &RunAssetNewCommand,           &RunAssetSetCommand,
        &RunAssetMoveCommand,          &RunAssetDuplicateCommand,
        &RunAssetDeleteCommand,        &RunAssetFixDuplicateIdCommand,
        &RunAssetOrphansDeleteCommand, &RunAssetImportCommand,
        &RunAssetReimportCommand,      &RunAssetCookCommand,
        &RunAssetLoadCookedCommand,    &RunNuggetGcCommand};
    for (CommandFunction command : assetCommands) {
        CHECK(sweep(none, [&]() noexcept { return scene.Asset(command, {"--bogus"}); }, 2));
    }

    const CommandFunction plainCommands[] = {
        &RunAssetIndexVerifyCommand, &RunAssetOrphansListCommand, &RunAssetIndexRebuildCommand,
        &RunAssetAliasListCommand,   &RunAssetAliasRemoveCommand, &RunAssetAliasPruneCommand};
    for (CommandFunction command : plainCommands) {
        CHECK(sweep(none, [&]() noexcept { return scene.Plain(command, {"--bogus"}); }, 2));
    }

    // 도움말(`--help` 단독 — 표준 출력에 사용법, 종료 0).
    for (CommandFunction command : assetCommands) {
        CHECK(sweep(
            none,
            [&]() noexcept {
                return scene.Invoke(command, &scene.cook.run.context, {"--help"}, false);
            },
            0));
    }

    for (CommandFunction command : plainCommands) {
        CHECK(sweep(
            none,
            [&]() noexcept {
                return scene.Invoke(command, scene.cook.run.context.allocator, {"--help"}, false);
            },
            0));
    }
}

} // namespace asset_cook_commandlet_tests_file
