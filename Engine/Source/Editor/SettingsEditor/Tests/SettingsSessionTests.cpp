#include "SettingsEditorTestFixture.h"

#include "../Private/SettingsNotices.h"
#include "../Private/SettingsRestartNotice.h"
#include "../Private/SettingsSession.h"

#include <Config/ConfigLoader.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Meta/TypeSchema.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <stdio.h>

// 설정 세션 시험이다(Docs/Design/RocksStrata 31장 31.4 세부 3·4·6·7·9·10, 31.5 설정 문서 항목):
// 필드 쓰기가 config 값·사용자 파일에 반영, undo·redo가 되돌려 파일 반영, 끌기 중 쓰지 않음,
// 프로젝트 층 파일 주석 보존, 되돌리기가 층에서 지움, 가려진 쓰기 수, 바깥 변경이 대리 값을 다시
// 읽고 편집 기록을 비움, 프로젝트·사용자 층 없음 읽기 전용, Editor Preferences의 UserConfig 아닌
// 멤버 거부, 플랫폼별 값 행의 덮어쓰기 더하기·지우기(29장 ST6d8).
namespace settings_session_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::settings_editor_test;
using world_fixture::SettingsProbeEditor;
using world_fixture::SettingsProbeRules;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView ProbeProjectName = "Game";

// 시험 파일 읽기 상한이다.
constexpr uint64 ProbeFileBytes = uint64{1} << 20;

// 시험 폴더다(현재 폴더 아래 `rocks-settings-session-<tag>-<pid>` — 엔진·프로젝트·사용자 폴더를
// 둔다, 끝나면 지운다).
struct SessionFolder {
    explicit SessionFolder(const char* tag) noexcept
        : engine(allocator), project(allocator), user(allocator) {
        const int count = snprintf(root, sizeof(root), "rocks-settings-session-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
        REQUIRE(made);
        REQUIRE(engine.TryAppendFormat("{}/Engine", Root()));
        REQUIRE(project.TryAppendFormat("{}/Game", Root()));
        REQUIRE(user.TryAppendFormat("{}/User", Root()));
    }

    ~SessionFolder() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    StringView Root() const noexcept {
        return StringView(root, rootBytes);
    }

    config::ConfigContextOptions Options() const noexcept {
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.engineDir = engine.View();
        options.projectDir = project.View();
        options.projectName = ProbeProjectName;
        options.userDataDir = user.View();
        return options;
    }

    SystemAllocator allocator;
    char root[96] = {};
    usize rootBytes = 0;
    bool made = false;
    StringBuilder<> engine;
    StringBuilder<> project;
    StringBuilder<> user;
};

// directory/file의 글자다(없으면 빈 글자, existed는 거짓).
String ReadText(Allocator& allocator, StringView directory, StringView file,
                bool& existed) noexcept {
    StringBuilder<> path(allocator);
    String text(allocator);
    Array<uint8> bytes(allocator);
    existed = false;
    if (!path.TryAppendFormat("{}/{}", directory, file) ||
        !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), ProbeFileBytes, bytes,
                       existed)) {
        return text;
    }

    CHECK(text.TryAssign(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
    return text;
}

bool WriteText(Allocator& allocator, StringView directory, StringView file,
               StringView text) noexcept {
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
    return WriteFileAtomically(platform::PhysicalFileSystem(), allocator, directory, file, bytes)
        .IsOk();
}

// schema에서 도구 이름 tool인 필드의 ID다(없으면 빈 Guid).
Guid MemberId(const TypeSchema& schema, StringView tool) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) == tool) {
            return field.id;
        }
    }

    return Guid{};
}

// 대리 객체 value 안 맨 위 멤버 하나의 경로다.
struct MemberPath {
    MemberPath(const TypeSchema& schema, StringView tool) noexcept {
        steps[0].fieldId = MemberId(GeneratedType<SettingsSectionObject>::Schema(), "value");
        steps[1].fieldId = MemberId(schema, tool);
        CHECK(steps[0].fieldId != Guid{});
        CHECK(steps[1].fieldId != Guid{});
    }

    PropertyPath View() const noexcept {
        return PropertyPath{Span<const PathStep>(steps, 2)};
    }

    PathStep steps[2];
};

FieldValue Int32Value(Allocator& allocator, int32 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Int32;
    field.signedInteger = value;
    return field;
}

FieldValue BoolValue(Allocator& allocator, bool value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Bool;
    field.boolean = value;
    return field;
}

// 세션 하나와 그 config 문맥이다.
struct SessionScene {
    explicit SessionScene(const config::ConfigContextOptions& options = {}) noexcept
        : fixture(options), sections(fixture.allocator),
          session(fixture.allocator, *fixture.config, fixture.types, platform::PhysicalFileSystem(),
                  sections) {
    }

    CommandHeader Header(uint64 transaction = 0) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = session.Document().Id();
        header.expectedRevision = AnyRevision;
        header.transactionId = transaction;
        return header;
    }

    CommandResult Set(ObjectHandle target, const MemberPath& path, FieldValue value) noexcept {
        const ObjectHandle targets[] = {target};
        return session.Commands().SetProperty(Header(), targets, path.View(), value);
    }

    // 대리 객체 값(type T)을 읽는다.
    template <typename T, typename Read>
    void WithProxy(TypeId type, Read&& read) noexcept {
        const SettingsDocument::Proxy* proxy = session.Document().FindType(type);
        REQUIRE(proxy != nullptr);
        Borrow<SettingsSectionObject> borrow;
        auto value = session.Document().ValueOf(*proxy, borrow);
        REQUIRE(value);
        read(*static_cast<const T*>(value.Value()));
    }

    const SettingsProbeEditor& Editor() const noexcept {
        return fixture.config->Get<SettingsProbeEditor>();
    }

    const SettingsProbeRules& Rules() const noexcept {
        return fixture.config->Get<SettingsProbeRules>();
    }

    SettingsFixture fixture;
    SettingsSections sections;
    SettingsSession session;
    uint64 requests = 0;
};

TypeId EditorType() noexcept {
    return GeneratedType<SettingsProbeEditor>::Id();
}

TypeId RulesType() noexcept {
    return GeneratedType<SettingsProbeRules>::Id();
}

} // namespace

TEST(SettingsSession_UserFieldWritesAndUndoRestores) {
    SessionFolder folder("user");
    SessionScene scene(folder.Options());
    REQUIRE(scene.session.Start());
    auto opened = scene.session.Open(EditorType());
    REQUIRE(opened);
    const MemberPath grid(GeneratedType<SettingsProbeEditor>::Schema(), "gridSize");
    StringBuilder<> userConfig(scene.fixture.allocator);
    REQUIRE(userConfig.TryAppendFormat("{}/{}/Config", folder.user.View(), ProbeProjectName));

    // 쓰기: config 값·사용자 파일이 바뀌고 기록이 하나 남는다.
    REQUIRE(scene.Set(opened.Value(), grid, Int32Value(scene.fixture.allocator, 16)).IsSuccess());
    CHECK(scene.Editor().gridSize == 16);
    CHECK(scene.session.LastWrite().writes == 1);
    CHECK(scene.session.LastWrite().error == ErrorCode::None);
    CHECK(scene.session.Document().History().UndoCount() == 1);
    bool existed = false;
    String saved = ReadText(scene.fixture.allocator, userConfig.View(), "Editor.json", existed);
    CHECK(existed);
    CHECK(saved.View().Contains("\"gridSize\": 16"));
    CHECK(scene.session.Differs(opened.Value(), grid.View()));

    // undo: 대리 값이 돌아가고 config 값·파일도 되돌린다(값이 없어진 사용자 파일은 지운다).
    REQUIRE(scene.session.Commands().Undo(scene.Header()).IsSuccess());
    CHECK(scene.Editor().gridSize == 10);
    CHECK(scene.session.LastWrite().writes == 2);
    static_cast<void>(ReadText(scene.fixture.allocator, userConfig.View(), "Editor.json", existed));
    CHECK(!existed);
    // 아래 층 값으로 돌아온 필드는 층에 쓰지 않고 지운다 — 되돌리기 화살표가 사라진다(STD132
    // 개정 23).
    CHECK(scene.session.LastWrite().cleared);
    CHECK(!scene.session.Differs(opened.Value(), grid.View()));

    // redo: 다시 쓴다.
    REQUIRE(scene.session.Commands().Redo(scene.Header()).IsSuccess());
    CHECK(scene.Editor().gridSize == 16);
    CHECK(scene.session.LastWrite().writes == 3);
    CHECK(!scene.session.LastWrite().cleared);
    CHECK(scene.session.Differs(opened.Value(), grid.View()));
    CHECK(!scene.session.HasPending());

    // 값을 직접 기본값으로 되돌려 확정해도 같다(체크 상자를 다시 끄는 경우).
    REQUIRE(scene.Set(opened.Value(), grid, Int32Value(scene.fixture.allocator, 10)).IsSuccess());
    CHECK(scene.Editor().gridSize == 10);
    CHECK(scene.session.LastWrite().cleared);
    CHECK(!scene.session.Differs(opened.Value(), grid.View()));
}

TEST(SettingsSession_DragWritesOnlyOnCommit) {
    SessionFolder folder("drag");
    SessionScene scene(folder.Options());
    REQUIRE(scene.session.Start());
    auto opened = scene.session.Open(EditorType());
    REQUIRE(opened);
    const MemberPath grid(GeneratedType<SettingsProbeEditor>::Schema(), "gridSize");
    const ObjectHandle targets[] = {opened.Value()};
    auto begun = scene.session.Commands().BeginInteractive(scene.Header(), targets, grid.View());
    REQUIRE(begun.IsSuccess());
    const CommandHeader drag = scene.Header(begun.transactionId);
    REQUIRE(scene.session.Commands()
                .UpdateInteractive(drag, Int32Value(scene.fixture.allocator, 20))
                .IsSuccess());
    REQUIRE(scene.session.Commands()
                .UpdateInteractive(drag, Int32Value(scene.fixture.allocator, 24))
                .IsSuccess());
    CHECK(scene.Editor().gridSize == 10);
    CHECK(scene.session.LastWrite().writes == 0);
    scene.WithProxy<SettingsProbeEditor>(
        EditorType(),
        [](const SettingsProbeEditor& value) noexcept { CHECK(value.gridSize == 24); });

    // 확정 Finalized는 끌기 수가 아직 1일 때 온다 — 그래도 쓴다(31.4 세부 9).
    REQUIRE(scene.session.Commands()
                .CommitInteractive(drag, Int32Value(scene.fixture.allocator, 28))
                .IsSuccess());
    CHECK(scene.Editor().gridSize == 28);
    CHECK(scene.session.LastWrite().writes == 1);
}

TEST(SettingsSession_ProjectFileKeepsComments) {
    SessionFolder folder("project");
    StringBuilder<> projectConfig(folder.allocator);
    REQUIRE(projectConfig.TryAppendFormat("{}/Config", folder.project.View()));
    REQUIRE(WriteText(folder.allocator, projectConfig.View(), "Game.json5",
                      "// Project rules\n"
                      "{\n"
                      "  ProbeRules: {\n"
                      "    maxPlayers: 6, // tuned\n"
                      "    title: 'Probe',\n"
                      "  },\n"
                      "}\n"));
    SessionScene scene(folder.Options());
    REQUIRE(config::LoadConfigFiles(*scene.fixture.config, platform::PhysicalFileSystem()));
    REQUIRE(scene.fixture.config->Sync());
    REQUIRE(scene.Rules().maxPlayers == 6);
    REQUIRE(scene.session.Start());
    auto opened = scene.session.Open(RulesType());
    REQUIRE(opened);
    scene.WithProxy<SettingsProbeRules>(RulesType(), [](const SettingsProbeRules& value) noexcept {
        CHECK(value.maxPlayers == 6);
        CHECK(value.title.View() == "Probe");
    });

    const MemberPath players(GeneratedType<SettingsProbeRules>::Schema(), "maxPlayers");
    REQUIRE(scene.Set(opened.Value(), players, Int32Value(scene.fixture.allocator, 8)).IsSuccess());
    CHECK(scene.Rules().maxPlayers == 8);
    CHECK(scene.session.Differs(opened.Value(), players.View()));
    bool existed = false;
    const String text = ReadText(folder.allocator, projectConfig.View(), "Game.json5", existed);
    CHECK(existed);
    CHECK(text.View().Contains("// Project rules"));
    CHECK(text.View().Contains("maxPlayers: 8, // tuned"));
    CHECK(text.View().Contains("title: 'Probe'"));

    // 새 멤버(hardcore)는 그 섹션에 더해진다.
    const MemberPath hardcore(GeneratedType<SettingsProbeRules>::Schema(), "hardcore");
    REQUIRE(
        scene.Set(opened.Value(), hardcore, BoolValue(scene.fixture.allocator, true)).IsSuccess());
    CHECK(scene.Rules().hardcore);
    const String added = ReadText(folder.allocator, projectConfig.View(), "Game.json5", existed);
    CHECK(added.View().Contains("hardcore"));
    CHECK(added.View().Contains("// tuned"));
}

TEST(SettingsSession_ResetClearsTargetLayer) {
    SessionFolder folder("reset");
    SessionScene scene(folder.Options());
    REQUIRE(scene.session.Start());
    auto opened = scene.session.Open(EditorType());
    REQUIRE(opened);
    const MemberPath grid(GeneratedType<SettingsProbeEditor>::Schema(), "gridSize");
    const MemberPath snap(GeneratedType<SettingsProbeEditor>::Schema(), "snapScale");
    REQUIRE(scene.Set(opened.Value(), grid, Int32Value(scene.fixture.allocator, 16)).IsSuccess());
    CHECK(scene.session.Differs(opened.Value(), grid.View()));
    CHECK(!scene.session.Differs(opened.Value(), snap.View()));

    // 행 되돌리기: 층에서 지우고 다시 읽고 기록을 비운다.
    const ObjectHandle targets[] = {opened.Value()};
    REQUIRE(scene.session.Reset(targets, grid.View()));
    CHECK(scene.Editor().gridSize == 10);
    CHECK(!scene.session.Differs(opened.Value(), grid.View()));
    CHECK(scene.session.Document().History().UndoCount() == 0);
    CHECK(!scene.session.HasPending());
    scene.WithProxy<SettingsProbeEditor>(
        EditorType(),
        [](const SettingsProbeEditor& value) noexcept { CHECK(value.gridSize == 10); });

    // 절 Reset to Defaults: UserConfig 멤버 모두를 지운다.
    REQUIRE(scene.Set(opened.Value(), grid, Int32Value(scene.fixture.allocator, 12)).IsSuccess());
    const MemberPath workers(GeneratedType<SettingsProbeEditor>::Schema(), "workers");
    REQUIRE(scene.Set(opened.Value(), workers, Int32Value(scene.fixture.allocator, 6)).IsSuccess());
    REQUIRE(scene.session.ResetSection(EditorType()));
    CHECK(scene.Editor().gridSize == 10);
    CHECK(!scene.session.Differs(opened.Value(), grid.View()));
    CHECK(!scene.session.Differs(opened.Value(), workers.View()));
    CHECK(scene.session.Document().History().UndoCount() == 0);
}

// 프로젝트 층 되돌리기(31.4 세부 5): 파일이 없으면 지울 것이 없어 성공이고 파일을 만들지 않는다.
// 주석이 있는 섹션은 비어도 주석과 빈 객체가 남는다.
TEST(SettingsSession_ProjectResetKeepsCommentsAndNeedsNoFile) {
    SessionFolder folder("projectreset");
    StringBuilder<> projectConfig(folder.allocator);
    REQUIRE(projectConfig.TryAppendFormat("{}/Config", folder.project.View()));
    {
        SessionScene scene(folder.Options());
        REQUIRE(scene.session.Start());
        REQUIRE(scene.session.Open(RulesType()));
        REQUIRE(scene.session.ResetSection(RulesType()));
        CHECK(scene.session.LastWrite().error == ErrorCode::None);
        bool existed = true;
        static_cast<void>(ReadText(folder.allocator, projectConfig.View(), "Game.json5", existed));
        CHECK(!existed);
    }

    REQUIRE(WriteText(folder.allocator, projectConfig.View(), "Game.json5",
                      "{\n"
                      "  ProbeRules: {\n"
                      "    // tuned for the probe\n"
                      "    maxPlayers: 6,\n"
                      "  },\n"
                      "}\n"));
    SessionScene scene(folder.Options());
    REQUIRE(config::LoadConfigFiles(*scene.fixture.config, platform::PhysicalFileSystem()));
    REQUIRE(scene.fixture.config->Sync());
    REQUIRE(scene.session.Start());
    REQUIRE(scene.session.Open(RulesType()));
    REQUIRE(scene.session.ResetSection(RulesType()));
    CHECK(scene.Rules().maxPlayers == 4);
    bool existed = false;
    const String text = ReadText(folder.allocator, projectConfig.View(), "Game.json5", existed);
    CHECK(existed);
    CHECK(text.View() == "{\n"
                         "  ProbeRules: {\n"
                         "    // tuned for the probe\n"
                         "  },\n"
                         "}\n");
}

// 다시 읽기 대기 중 확정한 편집은 버리고(31.4 세부 10), 다른 절의 대리 값도 다시 읽어 버린 값이
// 다음 편집에 섞여 쓰이지 않는다.
TEST(SettingsSession_DiscardedEditDoesNotLeak) {
    SessionFolder folder("discard");
    SessionScene scene(folder.Options());
    REQUIRE(scene.session.Start());
    auto editor = scene.session.Open(EditorType());
    auto rules = scene.session.Open(RulesType());
    REQUIRE(editor && rules);
    const MemberPath players(GeneratedType<SettingsProbeRules>::Schema(), "maxPlayers");
    const ObjectHandle targets[] = {rules.Value()};
    auto begun = scene.session.Commands().BeginInteractive(scene.Header(), targets, players.View());
    REQUIRE(begun.IsSuccess());
    const CommandHeader drag = scene.Header(begun.transactionId);
    REQUIRE(scene.session.Commands()
                .UpdateInteractive(drag, Int32Value(scene.fixture.allocator, 9))
                .IsSuccess());

    // 끌기 중 다른 절(Editor)의 바깥 변경 — 끌기가 열려 있어 다시 읽기는 미뤄진다.
    REQUIRE(scene.fixture.config->AddLayerText(config::ConfigLayer::User, "external", "Editor",
                                               "<external>",
                                               R"({"SettingsProbe": {"snapScale": 2.5}})"));
    REQUIRE(scene.fixture.config->Sync());
    CHECK(scene.session.HasPending());
    REQUIRE(scene.session.Commands()
                .CommitInteractive(drag, Int32Value(scene.fixture.allocator, 9))
                .IsSuccess());
    CHECK(scene.Rules().maxPlayers == 4);
    CHECK(scene.session.LastWrite().writes == 0);

    scene.session.Flush();
    CHECK(!scene.session.HasPending());
    scene.WithProxy<SettingsProbeRules>(RulesType(), [](const SettingsProbeRules& value) noexcept {
        CHECK(value.maxPlayers == 4);
    });

    // 같은 절의 다른 필드를 쓰면 그 필드만 파일에 간다.
    const MemberPath hardcore(GeneratedType<SettingsProbeRules>::Schema(), "hardcore");
    REQUIRE(
        scene.Set(rules.Value(), hardcore, BoolValue(scene.fixture.allocator, true)).IsSuccess());
    CHECK(scene.Rules().hardcore);
    CHECK(scene.Rules().maxPlayers == 4);
    StringBuilder<> projectConfig(folder.allocator);
    REQUIRE(projectConfig.TryAppendFormat("{}/Config", folder.project.View()));
    bool existed = false;
    const String text = ReadText(folder.allocator, projectConfig.View(), "Game.json5", existed);
    CHECK(existed);
    CHECK(!text.View().Contains("maxPlayers"));
}

// 자기 쓰기의 Sync에 함께 든 같은 절의 바깥 변경은 그 절을 다시 읽기 대기에 둔다(31.4 세부 10).
TEST(SettingsSession_SelfWriteNoticesOutsideChange) {
    SessionFolder folder("selfwrite");
    SessionScene scene(folder.Options());
    REQUIRE(scene.session.Start());
    auto rules = scene.session.Open(RulesType());
    REQUIRE(rules);
    // Sync하지 않은 바깥 입력 — 다음 쓰기의 Sync가 함께 반영한다.
    REQUIRE(scene.fixture.config->AddLayerText(config::ConfigLayer::Session, "outside", "Game",
                                               "<outside>",
                                               R"({"ProbeRules": {"title": "Outside"}})"));
    const MemberPath players(GeneratedType<SettingsProbeRules>::Schema(), "maxPlayers");
    REQUIRE(scene.Set(rules.Value(), players, Int32Value(scene.fixture.allocator, 8)).IsSuccess());
    CHECK(scene.Rules().maxPlayers == 8);
    CHECK(scene.Rules().title.View() == "Outside");
    CHECK(scene.session.HasPending());
    scene.session.Flush();
    scene.WithProxy<SettingsProbeRules>(RulesType(), [](const SettingsProbeRules& value) noexcept {
        CHECK(value.title.View() == "Outside");
        CHECK(value.maxPlayers == 8);
    });
}

// Transaction 하나가 멤버 하나는 쓰고 다른 하나는 아래 층 값으로 되돌려도 바깥 변경이 아니다.
// 실행 취소 기록이 남는다(31.4 세부 10).
TEST(SettingsSession_MixedWriteKeepsHistory) {
    SessionFolder folder("mixed");
    SessionScene scene(folder.Options());
    REQUIRE(scene.session.Start());
    auto opened = scene.session.Open(EditorType());
    REQUIRE(opened);
    const MemberPath grid(GeneratedType<SettingsProbeEditor>::Schema(), "gridSize");
    const MemberPath workers(GeneratedType<SettingsProbeEditor>::Schema(), "workers");
    const ObjectHandle targets[] = {opened.Value()};
    const auto write = [&](int32 gridSize, int32 workerCount) noexcept {
        const CommandResult begun =
            scene.session.Commands().BeginTransaction(scene.Header(), "Mix");
        REQUIRE(begun.IsSuccess());
        REQUIRE(scene.session.Commands()
                    .SetProperty(scene.Header(begun.transactionId), targets, grid.View(),
                                 Int32Value(scene.fixture.allocator, gridSize))
                    .IsSuccess());
        REQUIRE(scene.session.Commands()
                    .SetProperty(scene.Header(begun.transactionId), targets, workers.View(),
                                 Int32Value(scene.fixture.allocator, workerCount))
                    .IsSuccess());
        REQUIRE(
            scene.session.Commands().EndTransaction(scene.Header(begun.transactionId)).IsSuccess());
    };

    // 쓰기 뒤 섞인 편집: gridSize는 새 값, workers는 기본값(2)으로 돌아온다.
    write(16, 6);
    CHECK(!scene.session.HasPending());
    write(24, 2);
    CHECK(scene.Editor().gridSize == 24);
    CHECK(scene.session.Differs(opened.Value(), grid.View()));
    CHECK(!scene.session.Differs(opened.Value(), workers.View()));
    CHECK(!scene.session.HasPending());
    scene.session.Flush();
    CHECK(scene.session.Document().History().UndoCount() == 2);

    // 실행 취소·다시 실행도 기록을 지우지 않는다(다시 실행이 섞인 쓰기를 한 번 더 한다).
    REQUIRE(scene.session.Commands().Undo(scene.Header()).IsSuccess());
    CHECK(!scene.session.HasPending());
    CHECK(scene.Editor().gridSize == 16);
    CHECK(scene.session.Differs(opened.Value(), workers.View()));
    REQUIRE(scene.session.Commands().Redo(scene.Header()).IsSuccess());
    CHECK(!scene.session.HasPending());
    REQUIRE(scene.session.Commands().Undo(scene.Header()).IsSuccess());
    REQUIRE(scene.session.Commands().Undo(scene.Header()).IsSuccess());
    CHECK(!scene.session.HasPending());
    CHECK(scene.Editor().gridSize == 10);
    CHECK(!scene.session.Differs(opened.Value(), grid.View()));
}

TEST(SettingsSession_ShadowedWriteIsCounted) {
    SessionFolder folder("shadow");
    SessionScene scene(folder.Options());
    REQUIRE(scene.fixture.config->AddLayerText(config::ConfigLayer::Session, "probe", "Editor",
                                               "<test>", R"({"SettingsProbe": {"gridSize": 40}})"));
    REQUIRE(scene.fixture.config->Sync());
    REQUIRE(scene.session.Start());
    auto opened = scene.session.Open(EditorType());
    REQUIRE(opened);
    const MemberPath grid(GeneratedType<SettingsProbeEditor>::Schema(), "gridSize");
    REQUIRE(scene.Set(opened.Value(), grid, Int32Value(scene.fixture.allocator, 16)).IsSuccess());

    // 사용자 층에는 들어갔지만 세션 층이 이긴다.
    CHECK(scene.session.LastWrite().shadowed == 1);
    CHECK(scene.Editor().gridSize == 40);
    CHECK(scene.session.Differs(opened.Value(), grid.View()));

    // 행 hook(세부 14 c1): 가린 멤버는 쓸 수 있고 가린 층 안내를 단다. 다른 멤버는 안내가 없다.
    const InspectorEditState shadowed = scene.session.EditState(opened.Value(), grid.View());
    CHECK(!shadowed.readOnly);
    CHECK(!shadowed.note.IsEmpty());
    const MemberPath snap(GeneratedType<SettingsProbeEditor>::Schema(), "snapScale");
    const InspectorEditState plain = scene.session.EditState(opened.Value(), snap.View());
    CHECK(!plain.readOnly);
    CHECK(plain.note.IsEmpty());
}

TEST(SettingsSession_ExternalChangeReloadsAndClearsHistory) {
    SessionFolder folder("external");
    SessionScene scene(folder.Options());
    REQUIRE(scene.session.Start());
    auto opened = scene.session.Open(EditorType());
    REQUIRE(opened);
    const MemberPath grid(GeneratedType<SettingsProbeEditor>::Schema(), "gridSize");
    REQUIRE(scene.Set(opened.Value(), grid, Int32Value(scene.fixture.allocator, 16)).IsSuccess());
    REQUIRE(scene.session.Document().History().UndoCount() == 1);
    const uint64 revision = scene.session.Document().Revision();

    // 바깥 변경(다른 출처의 사용자 층 입력)은 기록부가 쉬므로 그 Sync에서 바로 다시 읽는다.
    REQUIRE(scene.fixture.config->AddLayerText(config::ConfigLayer::User, "external", "Editor",
                                               "<external>",
                                               R"({"SettingsProbe": {"snapScale": 2.5}})"));
    REQUIRE(scene.fixture.config->Sync());
    CHECK(!scene.session.HasPending());
    CHECK(scene.session.Document().History().UndoCount() == 0);
    CHECK(scene.session.Document().Revision() > revision);
    scene.WithProxy<SettingsProbeEditor>(EditorType(),
                                         [](const SettingsProbeEditor& value) noexcept {
                                             CHECK(value.snapScale == 2.5f);
                                             CHECK(value.gridSize == 16);
                                         });
    CHECK(scene.session.LastWrite().writes == 1);
}

TEST(SettingsSession_NoProjectIsReadOnly) {
    // 봉인 모드: 프로젝트 폴더·사용자 층이 없다.
    SessionScene scene;
    REQUIRE(scene.session.Start());
    CHECK(!scene.session.Target().CanWrite(SettingsContainer::ProjectSettings));
    CHECK(!scene.session.Target().CanWrite(SettingsContainer::EditorPreferences));
    auto rules = scene.session.Open(RulesType());
    REQUIRE(rules);
    const MemberPath players(GeneratedType<SettingsProbeRules>::Schema(), "maxPlayers");
    const CommandResult refused =
        scene.Set(rules.Value(), players, Int32Value(scene.fixture.allocator, 8));
    CHECK(refused.status == CommandStatus::Rejected);
    CHECK(scene.Rules().maxPlayers == 4);
    const ObjectHandle targets[] = {rules.Value()};
    CHECK(scene.session.Reset(targets, players.View()).Error() == ErrorCode::PermissionDenied);
    CHECK(scene.session.ResetSection(RulesType()).Error() == ErrorCode::PermissionDenied);
    CHECK(scene.session.LastWrite().writes == 0);
}

TEST(SettingsSession_EditorPreferencesRefusesNonUserMember) {
    SessionFolder folder("member");
    SessionScene scene(folder.Options());
    REQUIRE(scene.session.Start());
    auto opened = scene.session.Open(EditorType());
    REQUIRE(opened);

    // locked는 UserConfig가 아니다 — Editor Preferences에서 쓸 수 없다(31.4 세부 6).
    const MemberPath locked(GeneratedType<SettingsProbeEditor>::Schema(), "locked");
    const CommandResult refused =
        scene.Set(opened.Value(), locked, BoolValue(scene.fixture.allocator, true));
    CHECK(refused.status == CommandStatus::Rejected);
    CHECK(!scene.Editor().locked);
    const ObjectHandle targets[] = {opened.Value()};
    CHECK(scene.session.Reset(targets, locked.View()).Error() == ErrorCode::PermissionDenied);

    // 행 hook(세부 14 c1)이 행을 막고 "Not a user setting"을 단다. UserConfig 멤버는 열려 있다.
    const InspectorEditState lockedState = scene.session.EditState(opened.Value(), locked.View());
    CHECK(lockedState.readOnly);
    CHECK(!lockedState.note.IsEmpty());
    const MemberPath grid(GeneratedType<SettingsProbeEditor>::Schema(), "gridSize");
    const InspectorEditState gridState = scene.session.EditState(opened.Value(), grid.View());
    CHECK(!gridState.readOnly);
    CHECK(gridState.note.IsEmpty());

    // 담긴 형 바꾸기(value 통째)도 받지 않는다.
    const PathStep whole[] = {{MemberId(GeneratedType<SettingsSectionObject>::Schema(), "value")}};
    CHECK(!scene.session.Document().CheckEdit(targets, PropertyPath{whole},
                                              Int32Value(scene.fixture.allocator, 0)));
}

TEST(SettingsSession_StartTwiceAndUnknownSection) {
    SessionScene scene;
    JsonDocument exported(scene.fixture.allocator);
    CHECK(scene.session.Open(EditorType()).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.session.ExportConfigValue(EditorType(), exported).Error() == ErrorCode::NotReady);
    REQUIRE(scene.session.Start());
    CHECK(scene.session.Start().Error() == ErrorCode::AlreadyExists);
    CHECK(scene.session.Open(GeneratedType<SettingsSectionObject>::Id()).Error() ==
          ErrorCode::NotFound);
    // 열지 않은 절은 config 값을 내보내지 않는다(self-test가 연 절 행과 견준다 — 31장 세부 15).
    CHECK(scene.session.ExportConfigValue(EditorType(), exported).Error() == ErrorCode::NotFound);
    auto first = scene.session.Open(EditorType());
    auto second = scene.session.Open(EditorType());
    REQUIRE(first && second);
    CHECK(first.Value() == second.Value());
    CHECK(scene.session.Document().Proxies().Size() == 1);
    REQUIRE(scene.session.ExportConfigValue(EditorType(), exported).IsOk());
    CHECK(exported.Root().Find("gridSize").IsNumber());
}

// 쓰기 알림(31장 세부 14 c3 — 셸 없이 수만 센다): 가린 쓰기는 보고서에 첫 가린 필드·층·출처를
// 싣고 가려짐 알림 하나, 재시작 대기가 늘면 재시작 알림 하나(같은 대기 안의 다시 쓰기는 늘지 않아
// 새 알림이 없다). 셸이 없으면 재시작 요청은 NotReady다.
TEST(SettingsSession_NoticesShadowAndRestart) {
    SessionFolder folder("notices");
    SessionScene scene(folder.Options());
    REQUIRE(scene.fixture.config->AddLayerText(config::ConfigLayer::Session, "probe", "Editor",
                                               "<test>", R"({"SettingsProbe": {"gridSize": 40}})"));
    REQUIRE(scene.fixture.config->Sync());
    REQUIRE(scene.fixture.config->CompleteStartup());
    REQUIRE(scene.session.Start());
    SettingsRestartNotice restart(scene.fixture.allocator);
    SettingsNotices notices(scene.fixture.allocator, scene.session, nullptr, restart);
    auto opened = scene.session.Open(EditorType());
    REQUIRE(opened);

    const MemberPath grid(GeneratedType<SettingsProbeEditor>::Schema(), "gridSize");
    REQUIRE(scene.Set(opened.Value(), grid, Int32Value(scene.fixture.allocator, 16)).IsSuccess());
    const SettingsWriteReport& shadowed = scene.session.LastWrite();
    CHECK(shadowed.shadowed == 1);
    CHECK(shadowed.shadowField == "gridSize");
    CHECK(shadowed.shadowLayer == config::ConfigLayer::Session);
    CHECK(shadowed.shadowSource == "<test>");
    CHECK(shadowed.type == EditorType());
    CHECK(!shadowed.restartAdded);
    CHECK(notices.ShadowNotices() == 1);
    CHECK(notices.RestartNotices() == 0);
    CHECK(notices.FailureNotices() == 0);

    // workers는 RestartRequired다 — 시작 봉인 뒤 사용자 층 변경은 재시작 대기다.
    const MemberPath workers(GeneratedType<SettingsProbeEditor>::Schema(), "workers");
    REQUIRE(scene.Set(opened.Value(), workers, Int32Value(scene.fixture.allocator, 6)).IsSuccess());
    CHECK(scene.session.LastWrite().restartAdded);
    CHECK(scene.session.LastWrite().pendingRestarts == 1);
    CHECK(scene.session.CountPendingRestarts() == 1);
    CHECK(notices.RestartNotices() == 1);
    REQUIRE(scene.Set(opened.Value(), workers, Int32Value(scene.fixture.allocator, 7)).IsSuccess());
    CHECK(!scene.session.LastWrite().restartAdded);
    CHECK(notices.RestartNotices() == 1);

    // 마지막으로 쓴 대리 값과 견주므로, 가려진 gridSize는 다른 필드를 쓸 때 다시 쓰이지 않는다.
    CHECK(scene.session.LastWrite().shadowed == 0);
    CHECK(scene.session.LastWrite().shadowField.IsEmpty());
    CHECK(notices.ShadowNotices() == 1);

    CHECK(notices.RequestRestart().Error() == ErrorCode::NotReady);
}

// 설정 객체의 플랫폼별 값도 Inspector 플랫폼별 값 행이다(29장 ST6d8): 덮어쓰기 더하기·값
// 쓰기·지우기가 각각 프로젝트 층 파일에 반영되고 undo가 되돌린다.
TEST(SettingsSession_PlatformOverrideRows) {
    SessionFolder folder("platform");
    StringBuilder<> projectConfig(folder.allocator);
    REQUIRE(projectConfig.TryAppendFormat("{}/Config", folder.project.View()));
    SessionScene scene(folder.Options());
    Allocator& allocator = scene.fixture.allocator;
    REQUIRE(scene.session.Start());
    auto opened = scene.session.Open(RulesType());
    REQUIRE(opened);
    InspectorValueEditors editors(allocator);
    REQUIRE(RegisterDefaultValueEditors(editors));
    auto shaper = SharedPtr<SettingsTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made =
        SharedPtr<InspectorView>::TryMake(allocator, allocator, shaper.Value(), ui::Platform{});
    REQUIRE(made);
    InspectorView& view = *made.Value();
    REQUIRE(view.Initialize(
        {.editors = &editors, .defaults = &scene.session, .editGate = &scene.session}));
    const ObjectHandle targets[] = {opened.Value()};
    REQUIRE(view.SetTargets({.document = &scene.session.Document(),
                             .commands = &scene.session.Commands(),
                             .objects = targets}));

    constexpr StringView PoolRow = "SettingsSectionObject/Rules/value/poolSize";
    constexpr StringView AndroidRow = "SettingsSectionObject/Rules/value/poolSize/Android";
    auto android = scene.fixture.names.TryIntern("Android");
    REQUIRE(android);
    const auto overrideOf = [&]() noexcept {
        const int32* size = scene.Rules().poolSize.perPlatform.Find(android.Value());
        return size != nullptr ? *size : -1;
    };
    const auto saved = [&](StringView text) noexcept {
        bool existed = false;
        return ReadText(allocator, projectConfig.View(), "Game.json5", existed)
                   .View()
                   .Contains(text) ||
               ReadText(allocator, projectConfig.View(), "Game.json", existed)
                   .View()
                   .Contains(text);
    };

    REQUIRE(view.FindField(PoolRow).IsValid());
    auto written = view.FindField(PoolRow).Set(Int32Value(allocator, 64));
    REQUIRE((written && written.Value().IsSuccess()));
    CHECK(scene.Rules().poolSize.defaultValue == 64);
    CHECK(!saved("Android"));

    auto added = view.FindField(PoolRow).AddPlatform("Android");
    REQUIRE((added && added.Value().IsSuccess()));
    CHECK(overrideOf() == 64);
    CHECK(saved("Android"));
    view.FlushPending();
    REQUIRE(view.FindField(AndroidRow).IsValid());
    written = view.FindField(AndroidRow).Set(Int32Value(allocator, 32));
    REQUIRE((written && written.Value().IsSuccess()));
    CHECK(overrideOf() == 32);
    CHECK(scene.Rules().poolSize.defaultValue == 64);

    auto removed = view.FindField(AndroidRow).RemovePlatform();
    REQUIRE((removed && removed.Value().IsSuccess()));
    CHECK(overrideOf() == -1);
    CHECK(!saved("Android"));
    view.FlushPending();
    CHECK(!view.FindField(AndroidRow).IsValid());

    REQUIRE(scene.session.Commands().Undo(scene.Header()).IsSuccess());
    CHECK(overrideOf() == 32);
    CHECK(saved("Android"));
    view.FlushPending();
    CHECK(view.FindField(AndroidRow).IsValid());
    REQUIRE(view.SetTargets({}));
}

} // namespace settings_session_tests_file
