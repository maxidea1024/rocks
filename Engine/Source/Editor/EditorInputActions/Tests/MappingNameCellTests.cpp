#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/InputEditorCVars.h"
#include "InputCellScene.h"

#include <Config/ConfigContext.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Input/InputEvent.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 매핑 이름 칸 시험이다(Docs/Design/InputActions 9.7절 — IA6c5): 열린 입력 에셋 전체와 견주기,
// 자기 이름, 담긴 액션, 길이, 검사 끄기.
using namespace rocks;
using namespace rocks::input_cell_test;
using ui::EditableTextBox;

namespace mapping_name_cell_tests_file {

namespace {

constexpr StringView Row = "Name";
constexpr ContextId SettingContext{0x4d4e414d45ull, 1};

struct NameScene : CellScene {
    explicit NameScene(AssetEnv& testEnv) noexcept : CellScene(testEnv) {
        // Fire의 이름은 "Shoot"이고 이 시험의 창은 Jump다.
        ready = ready && NameAction(AssetId{fire}, "Shoot") && NameAction(AssetId{jump}, "Leap") &&
                Show(AssetId{jump});
    }

    bool NameAction(AssetId asset, StringView name) noexcept {
        auto document = editing.OpenDocument(asset);
        return document && EditObject<input::InputAction>(
                               *document.Value(), ObjectOf(asset), "settings",
                               [&](input::InputAction& value) noexcept {
                                   return Assign(value.settings.mappingSettings, name);
                               });
    }

    // 바인딩이 액션 대신 자기 이름을 쓰게 한다. list는 0이면 기본, 1부터 프로필이다.
    bool NameBinding(uint32 list, uint32 index, StringView name) noexcept {
        return EditObject<input::InputContext>(
            *target.document, target.context, "data", [&](input::InputContext& value) noexcept {
                auto& bindings = list == 0 ? value.data.bindings
                                           : value.data.profileOverrides[list - 1].bindings;
                bindings[index].settingBehavior = input::MappingSettingBehavior::Override;
                return Assign(bindings[index].mappingSettings, name);
            });
    }

    Result<void> Assign(Optional<input::PlayerMappingSettings>& settings,
                        StringView name) noexcept {
        input::PlayerMappingSettings mapping(env.allocator);
        auto assigned = mapping.name.TryAssign(name);
        if (assigned) {
            settings = Move(mapping);
        }

        return assigned;
    }

    // name을 치고 Enter를 누른다.
    void Enter(EditableTextBox& box, StringView name) noexcept {
        // 초점이 있는 칸만 글을 받는다.
        box.Editor().OnFocusReceived(0);
        box.Editor().SelectAllText();
        for (usize index = 0; index < name.ByteCount(); ++index) {
            (void)box.Editor().SendKey(
                0, input::InputEvent::Text(static_cast<uint8>(name.Data()[index])));
        }

        (void)box.Editor().SendKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    }

    StringView JumpName() noexcept {
        return Read<input::InputAction>(ObjectOf(AssetId{jump}))
            ->settings.mappingSettings->name.View();
    }
};

// 초기화한 설정 문맥 하나다.
struct SettingScene {
    SettingScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, SettingContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(editor::RegisterInputEditorCVars(*config));
        REQUIRE(config->Sync());
    }

    ~SettingScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

} // namespace

// 다른 액션이 쓰는 이름은 까닭과 함께 막고, 새 이름과 자기 이름은 쓴다.
TEST(MappingNameCell_RefusesNamesOfOtherAssets) {
    AssetEnv env;
    NameScene scene(env);
    REQUIRE(scene.ready);
    auto* box = scene.Cell<EditableTextBox>(Row);
    REQUIRE(box != nullptr);
    CHECK(box->Editor().GetText() == "Leap");
    scene.Enter(*box, "Shoot");
    CHECK(box->HasError() && scene.JumpName() == "Leap");
    auto shown = ResolveText(box->ErrorText(), TextContextSnapshot::Source());
    REQUIRE(shown);
    CHECK(shown.Value().value.View().Contains("Fire"));

    scene.Enter(*box, "Hop");
    CHECK(!box->HasError() && scene.JumpName() == "Hop");
    // 다른 액션이 이름을 놓으면 곧바로 쓸 수 있다.
    REQUIRE(scene.NameAction(AssetId{scene.fire}, "Blast"));
    box = scene.Cell<EditableTextBox>(Row);
    REQUIRE(box != nullptr);
    scene.Enter(*box, "Shoot");
    CHECK(scene.JumpName() == "Shoot");
}

// 컨텍스트의 바인딩과 담긴 액션의 이름도 견준다.
TEST(MappingNameCell_ChecksContexts) {
    AssetEnv env;
    NameScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.NameBinding(0, 1, "Base"));
    REQUIRE(scene.EmbedAction(Guid{5, 5}, "Inner"));
    auto* box = scene.Cell<EditableTextBox>(Row);
    REQUIRE(box != nullptr);
    scene.Enter(*box, "Base");
    CHECK(box->HasError() && scene.JumpName() == "Leap");
    scene.Enter(*box, "Inner");
    CHECK(box->HasError() && scene.JumpName() == "Leap");
}

// 컨텍스트 창의 매핑 행: 자기 자리의 이름은 다시 쓸 수 있고, 같은 컨텍스트의 다른 매핑과 프로필의
// 이름은 막는다.
TEST(MappingNameCell_KnowsItsPlace) {
    AssetEnv env;
    NameScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(editor::AddInputMappingProfile(scene.target));
    REQUIRE(editor::AddInputMapping(scene.target, 0, scene.aim));
    REQUIRE(scene.NameBinding(0, 0, "First") && scene.NameBinding(0, 1, "Second"));
    REQUIRE(scene.NameBinding(1, 0, "Profile"));
    REQUIRE(scene.ShowContext());
    const StringView names[] = {"First", "Second", "Profile"};
    for (usize row = 0; row < 3; ++row) {
        for (const StringView name : names) {
            auto* box = scene.Cell<EditableTextBox>(Row, row);
            REQUIRE(box != nullptr);
            CHECK(box->Editor().GetText() == names[row]);
            scene.Enter(*box, name);
            CHECK(box->HasError() == (name != names[row]));
        }
    }
}

// CVar로 견주기를 끄면 겹친 이름도 쓴다. 긴 이름은 여전히 막는다.
TEST(MappingNameCell_CheckCanBeTurnedOff) {
    AssetEnv env;
    NameScene scene(env);
    REQUIRE(scene.ready);
    SettingScene settings;
    CHECK(editor::ValidatesMappingNames());
    REQUIRE(settings.config->AddAssignment(config::ConfigLayer::Console, "test",
                                           "input.editor.validate_mapping_names", "false"));
    REQUIRE(settings.config->Sync());
    CHECK(!editor::ValidatesMappingNames());
    auto* box = scene.Cell<EditableTextBox>(Row);
    REQUIRE(box != nullptr);
    scene.Enter(*box, "Shoot");
    CHECK(!box->HasError() && scene.JumpName() == "Shoot");

    String longName(env.allocator);
    REQUIRE(longName.TryAssign("Shoot"));
    while (longName.View().ByteCount() < 1024) {
        REQUIRE(longName.TryAppend("12345678901234567890"));
    }

    box->Editor().OnFocusReceived(0);
    REQUIRE(box->Editor().SetText(longName.View()));
    (void)box->Editor().SendKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    CHECK(box->HasError() && scene.JumpName() == "Shoot");
}

} // namespace mapping_name_cell_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
