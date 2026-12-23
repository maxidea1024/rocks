#include "SettingsEditorTestFixture.h"

#include "../Private/SessionSectionEditing.h"
#include "../Private/SettingsSession.h"
#include "../Private/SettingsSessionHost.h"

#include <Core/Module/ModuleEntry.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Inspector/InspectorEditGate.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/PropertyPath.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <UiFramework/Application/Commands.h>
#include <stdio.h>

// 다른 화면이 설정 절 하나를 고치는 창구 시험이다(Docs/Design/RocksStrata 31장 세부 17): 편집이
// config 값에 가고 되돌아옴, 설정 화면과 같은 세션·대리 객체, 마지막 것을 놓으면 세션이 내려감,
// 없는 절, 쓸 층이 없음, 바깥 변경 다시 읽기, Undo·Redo 명령 목록.
namespace settings_section_editing_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::settings_editor_test;
using world_fixture::SettingsProbeEditor;

namespace {

Result<void> RegisterProbeTypes(ModuleRegistration& registration, const ModuleLease&) noexcept {
    if (auto fixtures = generated::WorldTestFixtures::RegisterModuleTypes(registration);
        !fixtures) {
        return fixtures;
    }

    return generated::SettingsEditor::RegisterModuleTypes(registration);
}

// 시험 설정 struct와 대리 클래스의 형식을 등록하는 모듈 하나다.
const ModuleEntry& SectionProbeEntry() noexcept {
    static constexpr ModuleEntry entry = []() constexpr noexcept {
        ModuleEntry made = ::rocks::detail::MakeModuleEntry<::rocks::DefaultModuleImplementation>(
            "SettingsSectionProbe");
        made.registerTypes = &RegisterProbeTypes;
        return made;
    }();
    return entry;
}

constexpr ModuleTableRow SectionProbeRows[] = {
    {"SettingsSectionProbe", &SectionProbeEntry, nullptr, 0, LoadingPhase::Default},
};

TypeId EditorSettingsType() noexcept {
    return GeneratedType<SettingsProbeEditor>::Id();
}

// 사용자 층 폴더다(현재 폴더 아래 — 끝나면 지운다).
struct UserFolder {
    explicit UserFolder(const char* tag) noexcept {
        const int count = snprintf(path, sizeof(path), "rocks-settings-section-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        bytes = count > 0 ? static_cast<usize>(count) : 0;
        made = bytes != 0 && bytes < sizeof(path) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path, bytes);
        CHECK(made);
    }

    ~UserFolder() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), path, bytes));
        }
    }

    config::ConfigContextOptions Options() const noexcept {
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.projectName = "Game";
        options.userDataDir = StringView(path, bytes);
        return options;
    }

    char path[96] = {};
    usize bytes = 0;
    bool made = false;
};

// 로더·세션 host와 config 문맥이다.
struct SectionScene {
    explicit SectionScene(const config::ConfigContextOptions& options = {}) noexcept
        : fixture(options), sections(fixture.allocator),
          host(fixture.allocator, sections, platform::PhysicalFileSystem()) {
        auto created = ModuleLoader::TryCreate(fixture.allocator, ModuleTable(SectionProbeRows));
        if (created) {
            loader = Move(created.Value());
            ready = loader->Load("SettingsSectionProbe").IsOk();
        }
    }

    Result<UniquePtr<SettingsSectionEditing>> Edit(TypeId type) noexcept {
        return SessionSectionEditing::Make(fixture.allocator, host, *fixture.config, *loader, type);
    }

    int32 GridSize() const noexcept {
        return fixture.config->Get<SettingsProbeEditor>().gridSize;
    }

    // value.gridSize를 쓴다.
    bool SetGrid(SettingsSectionEditing& editing, int32 value) noexcept {
        PathStep steps[2];
        steps[0].fieldId = FieldId(GeneratedType<SettingsSectionObject>::Schema(), "value");
        steps[1].fieldId = FieldId(GeneratedType<SettingsProbeEditor>::Schema(), "gridSize");
        CommandHeader header;
        header.requestId = ++requests;
        header.document = editing.Document().Id();
        header.expectedRevision = AnyRevision;
        FieldValue field(fixture.allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle targets[] = {editing.Object()};
        return editing.Commands()
            .SetProperty(header, targets, PropertyPath{Span<const PathStep>(steps, 2)}, field)
            .IsSuccess();
    }

    static Guid FieldId(const TypeSchema& schema, StringView tool) noexcept {
        for (const FieldSchema& field : schema.fields) {
            const Span<const char> name = EffectiveToolName(field);
            if (StringView(name.Data(), name.Size()) == tool) {
                return field.id;
            }
        }

        return Guid{};
    }

    SettingsFixture fixture;
    SettingsSections sections;
    UniquePtr<ModuleLoader> loader;
    SettingsSessionHost host;
    uint64 requests = 0;
    bool ready = false;
};

} // namespace

// 편집은 설정 화면과 같은 세션에 간다: config 값과 다른 창구의 값이 함께 바뀌고, 창구를 모두 놓으면
// 세션이 내려간다. 새 세션은 쓴 값을 읽는다.
TEST(SettingsSectionEditing_WritesThroughSharedSession) {
    UserFolder folder("shared");
    SectionScene scene(folder.Options());
    REQUIRE(scene.ready);
    auto first = scene.Edit(EditorSettingsType());
    REQUIRE(first);
    auto screen = scene.host.Acquire(scene.fixture.config.Get(), scene.loader.Get());
    REQUIRE(screen);
    auto shown = screen.Value()->Open(EditorSettingsType());
    REQUIRE(shown);
    CHECK(shown.Value() == first.Value()->Object());
    CHECK(&screen.Value()->Document() == &first.Value()->Document());
    auto second = scene.Edit(EditorSettingsType());
    REQUIRE(second);
    CHECK(scene.host.Users() == 3);

    CHECK(first.Value()->CanWrite());
    REQUIRE(scene.SetGrid(*first.Value(), 24));
    CHECK(scene.GridSize() == 24);
    const auto* value = static_cast<const SettingsProbeEditor*>(second.Value()->Value());
    REQUIRE(value != nullptr);
    CHECK(value->gridSize == 24);

    first.Value() = nullptr;
    second.Value() = nullptr;
    CHECK(scene.host.Users() == 1);
    scene.host.Release();
    CHECK(scene.host.Session() == nullptr);

    auto again = scene.Edit(EditorSettingsType());
    REQUIRE(again);
    value = static_cast<const SettingsProbeEditor*>(again.Value()->Value());
    REQUIRE(value != nullptr);
    CHECK(value->gridSize == 24);
}

// 사용자 층이 없으면 열리지만 쓸 수 없다. 등록하지 않은 형식은 NotFound이고 세션을 쥐지 않는다.
TEST(SettingsSectionEditing_ReadOnlyAndUnknownSection) {
    SectionScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Edit(GeneratedType<SettingsSectionObject>::Id()).Error() == ErrorCode::NotFound);
    CHECK(scene.host.Users() == 0);
    CHECK(scene.host.Session() == nullptr);

    auto editing = scene.Edit(EditorSettingsType());
    REQUIRE(editing);
    CHECK(!editing.Value()->CanWrite());
    CHECK(!scene.SetGrid(*editing.Value(), 24));
    CHECK(scene.GridSize() == 10);
}

// 명령 목록의 Undo·Redo는 설정 기록을 움직이고, 할 것이 없어도 키를 먹는다. Generic 집합이 없으면
// 목록이 없다.
TEST(SettingsSectionEditing_UndoCommands) {
    UserFolder folder("undo");
    SectionScene scene(folder.Options());
    REQUIRE(scene.ready);
    auto editing = scene.Edit(EditorSettingsType());
    REQUIRE(editing);
    EditorCommands commands(scene.fixture.allocator);
    auto none = editing.Value()->MakeUndoCommands(&commands);
    REQUIRE(none);
    CHECK(none.Value() == nullptr);
    none = editing.Value()->MakeUndoCommands(nullptr);
    REQUIRE(none);
    CHECK(none.Value() == nullptr);

    ui::CommandSet generic(scene.fixture.allocator);
    constexpr ui::KeyChord UndoKey{.key = input::Key::Z, .control = true};
    constexpr ui::KeyChord RedoKey{.key = input::Key::Y, .control = true};
    REQUIRE(generic.Add(GenericUndoCommand, Text::FromValue("Undo"), {},
                        {.primary = UndoKey, .secondary = {}}));
    REQUIRE(generic.Add(GenericRedoCommand, Text::FromValue("Redo"), {},
                        {.primary = RedoKey, .secondary = {}}));
    auto token = commands.RegisterSet(GenericCommandSetName, generic);
    REQUIRE(token);
    auto list = editing.Value()->MakeUndoCommands(&commands);
    REQUIRE(list);
    REQUIRE(list.Value() != nullptr);
    REQUIRE(scene.SetGrid(*editing.Value(), 24));
    CHECK(list.Value()->Process(UndoKey, false));
    CHECK(scene.GridSize() == 10);
    CHECK(list.Value()->Process(UndoKey, false));
    CHECK(list.Value()->Process(RedoKey, false));
    CHECK(scene.GridSize() == 24);
}

} // namespace settings_section_editing_tests_file
