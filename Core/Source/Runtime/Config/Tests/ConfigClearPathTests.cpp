#include "ConfigTestSupport.h"
#include <Core/Text/Json.h>

// 층에서 경로 빼기(ConfigContext::ClearPath)와 설정 struct 목록(GetSettingsTypes) 시험이다
// (Docs/Design/RocksStrata/31-SettingsEditor.ko.md STD132): 그 층 모든 입력에서 필드를 빼 아래 층
// 값이 드러남, 다른 필드·다른 층은 그대로, 키 대소문자 무시, 빈 조상 멤버 정리, 대입 입력,
// 큐 순서, 콘솔 이름, 잘못된 target.
using namespace rocks;
namespace config_clear_path_tests_file {

using namespace rocks::config;
using namespace rocks::test::config;

// 프로젝트 층의 파일·대입 입력 둘에서 maxPasses만 빠지고 엔진 값이 드러난다. 같은 입력의 다른
// 필드(workers)와 다른 층은 그대로다. 섹션·필드 키는 대소문자를 무시한다.
TEST(Config_ClearPathRevealsLowerLayer) {
    ConfigFixture fixture;
    ConfigContext& context = fixture.Context();
    REQUIRE(context.AddLayerText(ConfigLayer::Engine, "Render.json5", "Render", "engine",
                                 R"({"RenderGraph": {"maxPasses": 10}})"));
    REQUIRE(context.AddLayerText(ConfigLayer::Project, "Render.json5", "Render", "project",
                                 R"({"RenderGraph": {"maxPasses": 20, "workers": 3}})"));
    REQUIRE(context.AddLayerText(ConfigLayer::Project, "late", "Render", "late",
                                 R"({"renderGraph": {"MAXPASSES": 21}})"));
    REQUIRE(
        context.AddAssignment(ConfigLayer::Project, "set", "Render.RenderGraph.maxPasses", "22"));
    REQUIRE(
        context.AddAssignment(ConfigLayer::Session, "--set", "Render.RenderGraph.lodBias", "2"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().maxPasses == 22 && fixture.Graph().workers == 3);

    REQUIRE(context.ClearPath(ConfigLayer::Project, "Render.RenderGraph.maxPasses"));
    CHECK(fixture.Graph().maxPasses == 22); // Sync 전에는 그대로다
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().maxPasses == 10);
    CHECK(fixture.Graph().workers == 3);
    CHECK(fixture.Graph().lodBias == 2.0f);
    const ConfigLayer engineOnly[] = {ConfigLayer::Engine};
    CHECK(fixture.SourcesAre("Render", "RenderGraph", "maxPasses", engineOnly));
    const ConfigLayer project[] = {ConfigLayer::Project};
    CHECK(fixture.SourcesAre("Render", "RenderGraph", "workers", project));
    CHECK(context.Diagnostics().ErrorCount() == 0);

    // 남은 입력의 태그는 그대로라 Unset이 여전히 먹는다.
    REQUIRE(context.Unset(ConfigLayer::Project, "Render.json5"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().workers == 2);
}

// 중첩 필드를 빼면 비게 된 조상 멤버(struct·섹션)도 빠지고, 빈 입력은 출처에서 사라진다. 부모
// 경로 대입은 남는다. 없는 경로는 무동작이다.
TEST(Config_ClearPathNestedAndEmptyInputs) {
    ConfigFixture fixture;
    ConfigContext& context = fixture.Context();
    REQUIRE(context.AddLayerText(ConfigLayer::Project, "Render.json5", "Render", "project",
                                 R"({"RenderGraph": {"origin": {"x": 5}}})"));
    REQUIRE(context.AddLayerText(ConfigLayer::Project, "both", "Render", "both",
                                 R"({"RenderGraph": {"origin": {"x": 6, "y": 7}}})"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().origin.x == 6 && fixture.Graph().origin.y == 7);

    REQUIRE(context.ClearPath(ConfigLayer::Project, "Render.RenderGraph.origin.x"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().origin.x == 0 && fixture.Graph().origin.y == 7);
    const ConfigLayer project[] = {ConfigLayer::Project};
    CHECK(fixture.SourcesAre("Render", "RenderGraph", "origin.y", project));
    CHECK(fixture.SourcesAre("Render", "RenderGraph", "origin.x", {}));

    // 없는 경로·값이 없는 층은 무동작이다.
    REQUIRE(context.ClearPath(ConfigLayer::Project, "Render.RenderGraph.workers"));
    REQUIRE(context.ClearPath(ConfigLayer::User, "Render.RenderGraph.origin.y"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().origin.y == 7);
    CHECK(context.Diagnostics().ErrorCount() == 0);
}

// 큐 순서: ClearPath보다 먼저 넣은 입력만 빠지고 뒤에 넣은 입력은 남는다.
TEST(Config_ClearPathFollowsQueueOrder) {
    ConfigFixture fixture;
    ConfigContext& context = fixture.Context();
    REQUIRE(
        context.AddAssignment(ConfigLayer::Project, "set", "Render.RenderGraph.maxPasses", "30"));
    REQUIRE(context.ClearPath(ConfigLayer::Project, "Render.RenderGraph.maxPasses"));
    REQUIRE(
        context.AddAssignment(ConfigLayer::Project, "set", "Render.RenderGraph.maxPasses", "31"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().maxPasses == 31);

    REQUIRE(
        context.AddAssignment(ConfigLayer::Project, "set", "Render.RenderGraph.maxPasses", "32"));
    REQUIRE(context.ClearPath(ConfigLayer::Project, "Render.RenderGraph.maxPasses"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().maxPasses == 64);
}

// 콘솔 이름 target은 그 층의 콘솔 이름 입력과 branch 파일 `Settings`의 그 키를 뺀다. 필드 경로
// target은 콘솔 이름으로 쓴 입력을 건드리지 않는다.
TEST(Config_ClearPathConsoleName) {
    ConfigFixture fixture;
    ConfigContext& context = fixture.Context();
    REQUIRE(context.AddLayerText(ConfigLayer::Project, "Render.json5", "Render", "project",
                                 R"({"Settings": {"render.graph.immediate": true},
                                     "RenderGraph": {"workers": 5}})"));
    REQUIRE(context.AddAssignment(ConfigLayer::Session, "--set", "render.graph.quality", "High"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().immediate);
    CHECK(fixture.Graph().quality == FixtureQuality::High);

    REQUIRE(context.ClearPath(ConfigLayer::Project, "Render.RenderGraph.immediate"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().immediate); // 콘솔 이름으로 쓴 값이다

    REQUIRE(context.ClearPath(ConfigLayer::Project, "render.graph.immediate"));
    REQUIRE(context.ClearPath(ConfigLayer::Session, "render.graph.quality"));
    REQUIRE(context.Sync());
    CHECK(!fixture.Graph().immediate);
    CHECK(fixture.Graph().quality == FixtureQuality::Medium);
    CHECK(fixture.Graph().workers == 5);
    CHECK(context.Diagnostics().ErrorCount() == 0);
}

// 잘못된 target·층은 큐에 넣지 않는다.
TEST(Config_ClearPathRejectsBadTargets) {
    ConfigFixture fixture;
    ConfigContext& context = fixture.Context();
    auto codeDefault = context.ClearPath(ConfigLayer::CodeDefault, "Render.RenderGraph.workers");
    CHECK(!codeDefault && codeDefault.Error() == ErrorCode::InvalidArgument);
    auto quality = context.ClearPath(ConfigLayer::Quality, "Render.RenderGraph.workers");
    CHECK(!quality && quality.Error() == ErrorCode::InvalidArgument);
    CHECK(context.Diagnostics().Count() == 0);

    const StringView bad[] = {"Render.Nothing.workers", "Nothing.RenderGraph.workers",
                              "Render.RenderGraph", "Render.RenderGraph.byName[a]",
                              "Render.RenderGraph.origin..x"};
    for (const StringView target : bad) {
        context.Diagnostics().Clear();
        auto cleared = context.ClearPath(ConfigLayer::Project, target);
        CHECK(!cleared && cleared.Error() == ErrorCode::InvalidArgument);
        CHECK(fixture.HasDiagnostic(ConfigDiagnosticCode::UnknownTarget));
    }

    CHECK(!context.HasPendingChanges());
}

// 등록한 설정 struct는 등록 순서로 (타입, branch, 섹션)이다.
TEST(Config_GetSettingsTypesInRegistrationOrder) {
    ConfigFixture fixture;
    ConfigContext& context = fixture.Context();
    Array<SettingsTypeInfo> types(fixture.system);
    REQUIRE(context.GetSettingsTypes(types));
    usize graph = IndexNone;
    usize gameplay = IndexNone;
    for (usize index = 0; index < types.Size(); ++index) {
        if (types[index].type == GeneratedType<GraphSettings>::Id()) {
            graph = index;
            CHECK(types[index].branch == "Render" && types[index].section == "RenderGraph");
            // 설정 지정자 표는 생성 코드의 정적 표다(설정 화면의 UserConfig 판정).
            CHECK(types[index].schema == &GeneratedType<GraphSettings>::Settings());
        }

        if (types[index].type == GeneratedType<GameplaySettings>::Id()) {
            gameplay = index;
            CHECK(types[index].branch == "Game" && types[index].section == "Gameplay");
        }
    }

    REQUIRE(graph != IndexNone && gameplay != IndexNone);
    CHECK(graph < gameplay);
}

// 프로젝트 폴더와 이름은 옵션 사본이다(호출자 view가 사라져도 남는다). 없으면 비어 있다.
TEST(Config_ProjectDirectoryCopiesOption) {
    {
        ConfigFixture fixture;
        CHECK(fixture.Context().ProjectDirectory().IsEmpty());
        CHECK(fixture.Context().ProjectName().IsEmpty());
    }

    SystemAllocator allocator;
    String project(allocator);
    String name(allocator);
    REQUIRE(project.TryAssign("D:/Projects/Probe"));
    REQUIRE(name.TryAssign("Probe"));
    ConfigContextOptions options;
    options.projectDir = project.View();
    options.projectName = name.View();
    ConfigFixture fixture(options);
    project.Clear();
    name.Clear();
    CHECK(fixture.Context().ProjectDirectory() == "D:/Projects/Probe");
    CHECK(fixture.Context().ProjectName() == "Probe");
}

// 층 아래 값(ExportBelowLayer — RocksStrata 31장 세부 3 개정 23)은 주어진 층보다 약한 입력만 합친
// 값이다. 지금 값(더 강한 층 포함)과 큐에 든 쓰기는 보지 않는다.
TEST(Config_ExportBelowLayerSkipsTargetAndStronger) {
    SystemAllocator allocator;
    ConfigFixture fixture;
    ConfigContext& context = fixture.Context();
    REQUIRE(context.AddLayerText(ConfigLayer::Engine, "Render.json5", "Render", "engine",
                                 R"({"RenderGraph": {"maxPasses": 10}})"));
    REQUIRE(context.AddLayerText(ConfigLayer::Project, "Render.json5", "Render", "project",
                                 R"({"RenderGraph": {"maxPasses": 20, "workers": 3}})"));
    REQUIRE(
        context.AddAssignment(ConfigLayer::Session, "--set", "Render.RenderGraph.maxPasses", "30"));
    REQUIRE(context.Sync());
    CHECK(fixture.Graph().maxPasses == 30);

    const auto exportBelow = [&context, &allocator](ConfigLayer layer, int64& passes,
                                                    int64& workers) noexcept {
        String text(allocator);
        JsonDocument document(allocator);
        if (!context.ExportBelowLayer(layer, "Render", "RenderGraph", text) ||
            !document.Parse(text.View()).Succeeded()) {
            return false;
        }

        auto foundPasses = document.Root().Find("maxPasses").TryGetInt64();
        auto foundWorkers = document.Root().Find("workers").TryGetInt64();
        if (!foundPasses || !foundWorkers) {
            return false;
        }

        passes = foundPasses.Value();
        workers = foundWorkers.Value();
        return true;
    };
    int64 passes = 0;
    int64 workers = 0;
    REQUIRE(exportBelow(ConfigLayer::Project, passes, workers));
    CHECK(passes == 10);
    CHECK(workers != 3);
    REQUIRE(exportBelow(ConfigLayer::Session, passes, workers));
    CHECK(passes == 20 && workers == 3);
    // 큐에 든 프로젝트 쓰기는 다음 Sync 전까지 보이지 않는다.
    REQUIRE(context.AddAssignment(ConfigLayer::Project, "set", "Render.RenderGraph.workers", "5"));
    REQUIRE(exportBelow(ConfigLayer::Session, passes, workers));
    CHECK(workers == 3);
    // 지금 값은 그대로다(조회는 값을 바꾸지 않는다).
    CHECK(fixture.Graph().maxPasses == 30);

    String text(allocator);
    CHECK(context.ExportBelowLayer(ConfigLayer::Project, "Render", "Missing", text).Error() ==
          ErrorCode::NotFound);
    CHECK(context
              .ExportBelowLayer(static_cast<ConfigLayer>(ConfigLayerCount), "Render", "RenderGraph",
                                text)
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace config_clear_path_tests_file
