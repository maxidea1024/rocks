#include "SettingsEditorTestFixture.h"

#include "../Private/SettingsProjectWrite.h"

#include <Config/ConfigLoader.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <stdio.h>

// 공개 프로젝트 설정 쓰기 시험이다(Docs/Design/RocksStrata 31장 세부 16): 프로젝트 층 필드 쓰기가
// 파일·config 값에 반영되고 다른 멤버·주석은 그대로(파일이 없으면 만든다), 더 강한 층이 가리면
// shadowed(같은 값을 다시 써도), 미등록 형식 NotFound, Editor branch InvalidArgument, 프로젝트 층
// 없음 PermissionDenied, 빈 인자·모르는 필드 InvalidArgument.
namespace settings_project_write_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::settings_editor_test;
using world_fixture::SettingsProbeEditor;
using world_fixture::SettingsProbeRules;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView WriteProbeProjectName = "Game";

// 시험 파일 읽기 상한이다.
constexpr uint64 WriteProbeFileBytes = uint64{1} << 20;

// 시험 프로젝트 설정 파일 글자다(주석·다른 멤버가 쓰기 뒤에도 남는지 본다).
constexpr StringView WriteProbeRulesText = "// Project rules\n"
                                           "{\n"
                                           "  ProbeRules: {\n"
                                           "    maxPlayers: 6, // tuned\n"
                                           "    title: 'Probe',\n"
                                           "  },\n"
                                           "}\n";

// 시험 폴더다(현재 폴더 아래 `rocks-settings-write-<tag>-<pid>` — 엔진·프로젝트·사용자 폴더를
// 둔다, 끝나면 지운다).
struct ProjectWriteFolder {
    explicit ProjectWriteFolder(const char* tag) noexcept
        : engine(allocator), project(allocator), user(allocator), projectConfig(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-settings-write-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        const StringView rootView(root, rootBytes);
        REQUIRE(engine.TryAppendFormat("{}/Engine", rootView));
        REQUIRE(project.TryAppendFormat("{}/Game", rootView));
        REQUIRE(user.TryAppendFormat("{}/User", rootView));
        REQUIRE(projectConfig.TryAppendFormat("{}/Config", project.View()));
    }

    ~ProjectWriteFolder() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    config::ConfigContextOptions Options() const noexcept {
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.engineDir = engine.View();
        options.projectDir = project.View();
        options.projectName = WriteProbeProjectName;
        options.userDataDir = user.View();
        return options;
    }

    // 프로젝트 층 Game.json5에 text를 쓴다.
    void WriteRules(StringView text) noexcept {
        const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()),
                                      text.ByteCount());
        REQUIRE(WriteFileAtomically(platform::PhysicalFileSystem(), allocator, projectConfig.View(),
                                    "Game.json5", bytes)
                    .IsOk());
    }

    // 프로젝트 층 Game.json5의 글자다(없으면 빈 글자).
    String ReadRules() noexcept {
        StringBuilder<> path(allocator);
        String text(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        const bool read = path.TryAppendFormat("{}/Game.json5", projectConfig.View()) &&
                          ReadWholeFile(platform::PhysicalFileSystem(), path.View(),
                                        WriteProbeFileBytes, bytes, existed);
        CHECK(read);
        CHECK(existed);
        CHECK(
            text.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
        return text;
    }

    SystemAllocator allocator;
    char root[96] = {};
    usize rootBytes = 0;
    bool made = false;
    StringBuilder<> engine;
    StringBuilder<> project;
    StringBuilder<> user;
    StringBuilder<> projectConfig;
};

// 쓰기 시험 한 벌이다: 폴더의 Game.json5를 읽어 들인 설정 fixture.
struct ProjectWriteScene {
    explicit ProjectWriteScene(ProjectWriteFolder& folder) noexcept
        : folder(folder), fixture(folder.Options()) {
        REQUIRE(config::LoadConfigFiles(*fixture.config, platform::PhysicalFileSystem()));
        REQUIRE(fixture.config->Sync());
    }

    Result<ProjectSettingWrite> Write(TypeId type, StringView field,
                                      StringView jsonValue) noexcept {
        return WriteProjectSettingField(fixture.allocator, *fixture.config,
                                        platform::PhysicalFileSystem(), type, field, jsonValue);
    }

    const SettingsProbeRules& Rules() const noexcept {
        return fixture.config->Get<SettingsProbeRules>();
    }

    ProjectWriteFolder& folder;
    SettingsFixture fixture;
};

TypeId WriteRulesType() noexcept {
    return GeneratedType<SettingsProbeRules>::Id();
}

} // namespace

TEST(SettingsProjectWrite_WritesProjectLayer) {
    ProjectWriteFolder folder("layer");
    folder.WriteRules(WriteProbeRulesText);
    ProjectWriteScene scene(folder);
    REQUIRE(scene.Rules().maxPlayers == 6);
    CHECK(CanWriteProjectSettingsLayer(*scene.fixture.config));

    auto written = scene.Write(WriteRulesType(), "maxPlayers", "8");
    REQUIRE(written);
    CHECK(!written.Value().shadowed);
    CHECK(scene.Rules().maxPlayers == 8);
    CHECK(scene.Rules().title.View() == "Probe");
    const String text = folder.ReadRules();
    CHECK(text.View().Contains("// Project rules"));
    CHECK(text.View().Contains("maxPlayers: 8, // tuned"));
    CHECK(text.View().Contains("title: 'Probe'"));

    // 글자 값은 JSON 글자로 넘긴다. 없던 멤버(hardcore)는 그 섹션에 더해진다.
    REQUIRE(scene.Write(WriteRulesType(), "title", "\"Arena\""));
    REQUIRE(scene.Write(WriteRulesType(), "hardcore", "true"));
    CHECK(scene.Rules().title.View() == "Arena");
    CHECK(scene.Rules().hardcore);
    CHECK(scene.Rules().maxPlayers == 8);
    const String added = folder.ReadRules();
    CHECK(added.View().Contains("hardcore"));
    CHECK(added.View().Contains("// tuned"));
}

TEST(SettingsProjectWrite_ShadowedByStrongerLayer) {
    ProjectWriteFolder folder("shadow");
    folder.WriteRules(WriteProbeRulesText);
    ProjectWriteScene scene(folder);
    REQUIRE(scene.fixture.config->AddLayerText(config::ConfigLayer::Session, "probe", "Game",
                                               "<test>", R"({"ProbeRules": {"maxPlayers": 40}})"));
    REQUIRE(scene.fixture.config->Sync());

    // 프로젝트 층 파일에는 들어갔지만 세션 층이 이긴다.
    auto written = scene.Write(WriteRulesType(), "maxPlayers", "8");
    REQUIRE(written);
    CHECK(written.Value().shadowed);
    CHECK(scene.Rules().maxPlayers == 40);
    CHECK(folder.ReadRules().View().Contains("maxPlayers: 8"));

    // 같은 값을 다시 쓰면 파일은 그대로지만 여전히 가려졌다.
    auto again = scene.Write(WriteRulesType(), "maxPlayers", "8");
    REQUIRE(again);
    CHECK(again.Value().shadowed);

    // 가리지 않은 멤버는 shadowed가 아니다.
    auto plain = scene.Write(WriteRulesType(), "title", "\"Arena\"");
    REQUIRE(plain);
    CHECK(!plain.Value().shadowed);
}

TEST(SettingsProjectWrite_RefusesBadRequests) {
    ProjectWriteFolder folder("refuse");
    folder.WriteRules(WriteProbeRulesText);
    ProjectWriteScene scene(folder);

    // 설정 형식이 아닌 형식·빈 형식은 NotFound다.
    CHECK(scene.Write(GeneratedType<SettingsSectionObject>::Id(), "maxPlayers", "8").Error() ==
          ErrorCode::NotFound);
    CHECK(scene.Write(TypeId{}, "maxPlayers", "8").Error() == ErrorCode::NotFound);

    // Editor branch는 사용자 층이라 이 길로 쓰지 않는다.
    CHECK(scene.Write(GeneratedType<SettingsProbeEditor>::Id(), "gridSize", "16").Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.fixture.config->Get<SettingsProbeEditor>().gridSize == 10);

    // 빈 필드·빈 값은 InvalidArgument다.
    CHECK(scene.Write(WriteRulesType(), "", "8").Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Write(WriteRulesType(), "maxPlayers", "").Error() == ErrorCode::InvalidArgument);

    // 모르는 필드는 층 입력 거부(InvalidArgument)다.
    CHECK(scene.Write(WriteRulesType(), "noSuchRule", "1").Error() == ErrorCode::InvalidArgument);

    // 거부 뒤 config 값·파일은 그대로다.
    CHECK(scene.Rules().maxPlayers == 6);
    CHECK(folder.ReadRules().View() == WriteProbeRulesText);
}

TEST(SettingsProjectWrite_CreatesMissingFile) {
    // 프로젝트 폴더는 있지만 Game.json5가 없으면 쓰기가 만든다.
    ProjectWriteFolder folder("create");
    ProjectWriteScene scene(folder);
    auto written = scene.Write(WriteRulesType(), "maxPlayers", "9");
    REQUIRE(written);
    CHECK(!written.Value().shadowed);
    CHECK(scene.Rules().maxPlayers == 9);
    const String text = folder.ReadRules();
    CHECK(text.View().Contains("ProbeRules"));
    CHECK(text.View().Contains("maxPlayers"));
}

TEST(SettingsProjectWrite_NoProjectLayerIsDenied) {
    // 봉인 모드: 프로젝트 폴더가 없다.
    SettingsFixture fixture;
    CHECK(!CanWriteProjectSettingsLayer(*fixture.config));
    auto written =
        WriteProjectSettingField(fixture.allocator, *fixture.config, platform::PhysicalFileSystem(),
                                 WriteRulesType(), "maxPlayers", "8");
    CHECK(written.Error() == ErrorCode::PermissionDenied);
    CHECK(fixture.config->Get<SettingsProbeRules>().maxPlayers == 4);
}

} // namespace settings_project_write_tests_file
