#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/InputContextLayout.h"
#include "../Private/InputKeyBox.h"
#include "../Private/InputMappingRow.h"
#include "InputContextScene.h"

#include <EditorFramework/Shell/ShellAssetEvents.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Localization/TextContext.h>
#include <Object/PropertyPath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/TextLabel.h>

// 입력 컨텍스트 창의 매핑 배치 시험이다(Docs/Design/InputActions 9.4절 규칙 1–10 — IA6c4b). 실제
// Inspector 보기에 걸고 줄은 화면 없이 원본에서 찾는다.
using namespace rocks;
using namespace rocks::input_context_test;
using editor::InputDropSide;
using editor::InputMappingRowPlace;

namespace input_context_layout_tests_file {

namespace {

constexpr StringView List = "Mappings";
constexpr StringView Profiles = "Mapping Profile Overrides";

template <class T>
T* FindElement(ui::Element* root, usize& skip) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* self = ui::ElementCast<T>(root); self != nullptr && skip-- == 0) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* found = FindElement<T>(root->ChildAt(index), skip)) {
            return found;
        }
    }

    return nullptr;
}

// 단추를 누른다.
void Click(ui::Button& button) noexcept {
    (void)button.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)button.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
}

// 편집 장면과 그 컨텍스트를 보이는 Inspector 보기다. 소멸: 보기 → 배치 → 장면.
struct LayoutScene : EditingScene {
    explicit LayoutScene(AssetEnv& testEnv, bool isReadOnly = false) noexcept
        : EditingScene(testEnv), editors(testEnv.allocator), events(testEnv.allocator),
          layoutMemory(testEnv.allocator), notice(testEnv.allocator) {
        if (!ready) {
            return;
        }

        target.document->SetReadOnly(isReadOnly);
        ready = Show();
    }

    ~LayoutScene() {
        row.Reset();
        if (view) {
            CHECK(view->SetTargets({}));
            view.Reset();
        }

        if (layout) {
            layout->Release();
        }
    }

    ui::PropertyGridSource& Source() noexcept {
        view->FlushPending();
        return view->Grid()->Source();
    }

    static bool Shows(const Text& text, StringView expected) noexcept {
        auto shown = ResolveText(text, TextContextSnapshot::Source());
        return shown && shown.Value().value.View() == expected;
    }

    uint32 CountOf(uint64 parent) noexcept {
        return parent == 0 ? Source().RootCount() : Source().ChildCount(parent);
    }

    uint64 KeyAt(uint64 parent, uint32 index) noexcept {
        return parent == 0 ? Source().RootKey(index) : Source().ChildKey(parent, index);
    }

    // 범주부터 이름을 따라간 줄이다. 없으면 0이다. 같은 이름이면 앞의 것이다.
    uint64 Find(std::initializer_list<StringView> path) noexcept {
        uint64 key = 0;
        for (const StringView name : path) {
            uint64 found = 0;
            for (uint32 index = 0; found == 0 && index < CountOf(key); ++index) {
                ui::PropertyGridItem item;
                const uint64 child = KeyAt(key, index);
                if (Source().Describe(child, item) && Shows(item.displayName.text, name)) {
                    found = child;
                }
            }

            if (found == 0) {
                return 0;
            }

            key = found;
        }

        return key;
    }

    // path 바로 아래의 이름이 차례로 names인지다. 다르면 실제 이름을 찍는다.
    bool Lists(std::initializer_list<StringView> path,
               std::initializer_list<StringView> names) noexcept {
        const uint64 parent = Find(path);
        if (parent == 0) {
            printf("  no such row\n");
            return false;
        }

        bool isSame = CountOf(parent) == names.size();
        uint32 index = 0;
        for (const StringView name : names) {
            ui::PropertyGridItem item;
            isSame = isSame && Source().Describe(KeyAt(parent, index++), item) &&
                     Shows(item.displayName.text, name);
        }

        for (index = 0; !isSame && index < CountOf(parent); ++index) {
            ui::PropertyGridItem item;
            if (!Source().Describe(KeyAt(parent, index), item)) {
                continue;
            }

            if (auto text = ResolveText(item.displayName.text, TextContextSnapshot::Source())) {
                const StringView name = text.Value().value.View();
                printf("  row %u: '%.*s'\n", index, static_cast<int>(name.ByteCount()),
                       name.Data());
            }
        }

        return isSame;
    }

    // 줄 전체 내용이나 값 칸에서 number번째 T다. 만든 내용은 다음에 찾을 때까지 산다.
    template <class T>
    T* FindIn(std::initializer_list<StringView> path, usize number = 0,
              bool isValue = false) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(Find(path), item)) {
            return nullptr;
        }

        auto element = isValue ? Source().MakeValueElement(item, env.allocator)
                               : Source().MakeWholeRowElement(item, env.allocator);
        row = element ? element.Value() : SharedPtr<ui::Element>();
        return FindElement<T>(row.Get(), number);
    }

    bool IsExpanded(std::initializer_list<StringView> path) noexcept {
        return view->Grid()->IsExpanded(Find(path));
    }

    // 줄의 number번째 단추를 누른다. 없거나 꺼졌으면 거짓이다.
    bool Press(std::initializer_list<StringView> path, usize number) noexcept {
        auto* button = FindIn<ui::Button>(path, number);
        if (button == nullptr || !button->IsEnabled()) {
            return false;
        }

        Click(*button);
        return true;
    }

    // document의 object에서 field 하나를 change로 고친다(다른 화면의 편집을 흉내 낸다).
    template <class T, class Change>
    bool EditObject(editor::EditDocument& document, ObjectHandle object, StringView field,
                    const Change& change) noexcept {
        ObjectRegistry& registry = Packages().Registry();
        const ObjectAccessContext access = Packages().Access();
        PropertyPathBuffer path;
        if (!ParsePropertyPath(registry, access, object, field, path)) {
            return false;
        }

        const Guid fields[] = {path.View().steps[0].fieldId};
        const auto apply = [&](ObjectHandle handle, uint32) noexcept -> Result<bool> {
            auto borrowed = registry.ResolveForWrite<T>(access, handle);
            auto value = borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
            if (!value) {
                return Result<bool>::Failure(value.Error());
            }

            const Result<void> changed = change(*value.Value());
            return changed ? Result<bool>::Success(true) : Result<bool>::Failure(changed.Error());
        };
        editor::CommandHeader header;
        header.document = document.Id();
        return edits
            .EditFields(header, Span<const ObjectHandle>(&object, 1), fields,
                        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                            [&apply](ObjectHandle handle, uint32 index) noexcept {
                                return apply(handle, index);
                            }),
                        "Edit")
            .IsSuccess();
    }

    SharedPtr<ui::TextShaper> shaper;
    editor::InspectorValueEditors editors;
    editor::ShellAssetEvents events;
    // 배치가 쓰는 메모리다.
    test::NFailAllocator layoutMemory;
    SharedPtr<editor::InputContextLayout> layout;
    SharedPtr<editor::InspectorView> view;
    SharedPtr<ui::Element> row;
    String notice;
    uint32 notices = 0;

private:
    bool Show() noexcept {
        Allocator& allocator = env.allocator;
        auto text = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        auto made = SharedPtr<editor::InputContextLayout>::TryMake(allocator, layoutMemory);
        if (!text || !made || !editor::RegisterDefaultValueEditors(editors)) {
            return false;
        }

        shaper = text.Value();
        layout = made.Value();
        auto started = layout->Start(
            {.document = target.document,
             .commands = target.commands,
             .context = target.context,
             .assets = &scene.session,
             .assetEvents = &events,
             .notify =
                 Delegate<void(const Text&)>::CreateLambda([this](const Text& shown) noexcept {
                     ++notices;
                     auto resolved = ResolveText(shown, TextContextSnapshot::Source());
                     CHECK(resolved && notice.TryAssign(resolved.Value().value.View()));
                 })});
        auto shown =
            SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!started || !shown ||
            !shown.Value()->Initialize(
                {.editors = &editors, .instanceLayouts = layout->Layouts()})) {
            return false;
        }

        view = shown.Value();
        view->SetAssetContext({.assets = &scene.session});
        const ObjectHandle objects[] = {target.context};
        return view
            ->SetTargets(
                {.document = target.document, .commands = target.commands, .objects = objects})
            .IsOk();
    }
};

} // namespace

// 매핑은 액션마다 묶이고 묶음은 처음 나온 차례다. 배열 필드의 행은 없다.
TEST(InputContextLayout_GroupsMappingsByAction) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Lists({List}, {List, Profiles}));
    CHECK(scene.Lists({List, List}, {"Jump", "Fire"}));
    CHECK(scene.Lists({"Registration"}, {"Registration Tracking Mode"}));

    REQUIRE(editor::AddInputMapping(scene.target, BaseInputMappings, scene.jump));
    REQUIRE(editor::SetInputMappingKey(scene.target, BaseInputMappings, 2, "SpaceBar"));
    CHECK(scene.Lists({List, List}, {"Jump", "Fire"}));
    CHECK(scene.Lists({List, List, "Jump"}, {"None", "Space Bar"}));
    CHECK(scene.Lists({List, List, "Fire"}, {"None"}));

    REQUIRE(scene.Undo() && scene.Undo());
    CHECK(scene.Lists({List, List, "Jump"}, {"None"}));
    REQUIRE(scene.Redo());
    CHECK(scene.Lists({List, List, "Jump"}, {"None", "None"}));
}

// 머리의 더하기는 빈 매핑을 끝에 더하고, 빈 매핑이 끝에 있는 동안 꺼진다. 비우기는 모두 지운다.
TEST(InputContextLayout_HeaderAddsAndClears) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Press({List, List}, 0));
    CHECK(scene.BindingsAre({scene.jump, scene.fire, Guid{}}));
    CHECK(scene.Lists({List, List}, {"Jump", "Fire", "None"}));
    CHECK(!scene.Press({List, List}, 0));
    CHECK(scene.BindingsAre({scene.jump, scene.fire, Guid{}}));

    REQUIRE(scene.Press({List, List}, 1));
    CHECK(scene.Bindings().IsEmpty());
    CHECK(scene.Lists({List, List}, {}));
    CHECK(!scene.Press({List, List}, 1));
    CHECK(scene.Undo() && scene.Lists({List, List}, {"Jump", "Fire", "None"}));
}

// 묶음의 더하기는 그 액션의 매핑을 더하고 접힌 묶음을 펼친다. 지우기는 묶음을, 행의 지우기는 매핑
// 하나를 지운다.
TEST(InputContextLayout_GroupAddsExpandsAndRemoves) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    CHECK(!scene.IsExpanded({List, List, "Jump", "None"}));
    REQUIRE(scene.view->Grid()->SetExpanded(scene.Find({List, List, "Jump"}), false));
    auto* collapsed = scene.FindIn<editor::InputMappingRow>({List, List, "Jump"});
    REQUIRE(collapsed != nullptr && collapsed->AddButton());
    Click(*collapsed->AddButton());
    CHECK(scene.BindingsAre({scene.jump, scene.fire, scene.jump}));
    CHECK(scene.IsExpanded({List, List, "Jump"}));

    // 펼친 것은 한 번뿐이다. 다시 접고 다른 것을 고쳐도 접힌 채다.
    REQUIRE(scene.view->Grid()->SetExpanded(scene.Find({List, List, "Jump"}), false));
    scene.layout->ChangeKey(BaseInputMappings, 1, input::InputKey::FromKey(input::Key::F));
    CHECK(!scene.IsExpanded({List, List, "Jump"}));

    auto* mapping = scene.FindIn<editor::InputMappingRow>({List, List, "Jump", "None"});
    REQUIRE(mapping != nullptr && mapping->AddButton().Get() == nullptr);
    Click(*mapping->RemoveButton());
    CHECK(scene.BindingsAre({scene.fire, scene.jump}));

    auto* group = scene.FindIn<editor::InputMappingRow>({List, List, "Jump"});
    REQUIRE(group != nullptr && group->AddButton());
    Click(*group->RemoveButton());
    CHECK(scene.BindingsAre({scene.fire}) && scene.ActionsAre({scene.fire}));
    CHECK(scene.Lists({List, List}, {"Fire"}));
}

// 액션을 바꾸면 묶음의 이름이 바뀐다. 이미 있던 액션이면 한 묶음이 되고 알린다.
TEST(InputContextLayout_ChangesActionAndTellsCombining) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.FindIn<editor::InspectorAssetEntryBox>({List, List, "Jump"}) != nullptr);
    scene.layout->ChangeAction(BaseInputMappings, scene.jump, AssetId{scene.aim});
    CHECK(scene.Lists({List, List}, {"Aim", "Fire"}));
    CHECK(scene.notices == 0);

    scene.layout->ChangeAction(BaseInputMappings, scene.aim, AssetId{scene.fire});
    CHECK(scene.Lists({List, List}, {"Fire"}));
    CHECK(scene.Lists({List, List, "Fire"}, {"None", "None"}));
    CHECK(scene.notices == 1);
    CHECK(scene.notice.View() ==
          "'Fire' already has mappings in this context. They were combined.");

    // 비우면 묶음이 "None"이 된다.
    scene.layout->ChangeAction(BaseInputMappings, scene.fire, {});
    CHECK(scene.Lists({List, List}, {"None"}));
    CHECK(scene.ActionsAre({}));
}

// 고를 수 없는 에셋은 아무것도 바꾸지 않고 알린다.
TEST(InputContextLayout_TellsFailedChange) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    scene.layout->ChangeAction(BaseInputMappings, scene.jump, AssetId{Guid{7, 7}});
    CHECK(scene.BindingsAre({scene.jump, scene.fire}));
    CHECK(scene.notices == 1 && scene.notice.View().StartsWith("The input context could not"));
}

// 키를 바꾸면 줄을 둔 채 이름과 칸이 새 키다. 되돌려도 같다.
TEST(InputContextLayout_ChangesKeyInPlace) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    auto* box = scene.FindIn<editor::InputKeyBox>({List, List, "Jump", "None"});
    REQUIRE(box != nullptr);
    scene.layout->ChangeKey(BaseInputMappings, 0, input::InputKey::FromKey(input::Key::Space));
    CHECK(scene.Bindings()[0].key.View() == "SpaceBar");
    CHECK(scene.Lists({List, List, "Jump"}, {"Space Bar"}));
    CHECK(scene.Lists({List, List, "Fire"}, {"None"}));
    CHECK(box->Label()->GetText() == "Space Bar");

    REQUIRE(scene.Undo());
    CHECK(scene.Lists({List, List, "Jump"}, {"None"}));
    CHECK(box->Label()->GetText() == "None");

    // 줄도 그대로라 그 단추가 듣는다.
    auto* mapping = scene.FindIn<editor::InputMappingRow>({List, List, "Jump", "None"});
    REQUIRE(mapping != nullptr);
    scene.layout->ChangeKey(BaseInputMappings, 0, input::InputKey::FromKey(input::Key::F));
    Click(*mapping->RemoveButton());
    CHECK(scene.BindingsAre({scene.fire}));
}

// 프로필의 이름을 바꾸어도 줄은 그대로다. 글상자를 떠나며 확정한 이름이 누르던 단추를 없애지
// 않는다.
TEST(InputContextLayout_RenamesProfileInPlace) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Press({List, Profiles}, 0));
    auto* title = scene.FindIn<ui::TextLabel>({List, Profiles, "Unnamed Profile"});
    REQUIRE(title != nullptr && title->GetText() == "Unnamed Profile");
    const SharedPtr<ui::Element> header = scene.row;
    auto* add = scene.FindIn<ui::Button>({List, Profiles, "Unnamed Profile", List});
    REQUIRE(add != nullptr);
    CHECK(scene.EditObject<input::InputContext>(
        *scene.target.document, scene.target.context, "data",
        [](input::InputContext& context) noexcept {
            return context.data.profileOverrides[0].profile.TryAssign("Lefty");
        }));
    CHECK(scene.Lists({List, Profiles}, {"Lefty"}));
    CHECK(title->GetText() == "Lefty");
    Click(*add);
    CHECK(scene.Context()->data.profileOverrides[0].bindings.Size() == 1);
}

// 액션을 바꾸면 접어 둔 묶음도 새 이름으로 펼쳐진다.
TEST(InputContextLayout_ChangedActionIsExpanded) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.view->Grid()->SetExpanded(scene.Find({List, List, "Fire"}), false));
    scene.layout->ChangeAction(BaseInputMappings, scene.jump, AssetId{scene.fire});
    CHECK(scene.IsExpanded({List, List, "Fire"}));
}

// 액션의 규칙이 많아도 매핑은 보인다. 요약은 앞의 것만 적는다.
TEST(InputContextLayout_ShortensLongActionRules) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    constexpr uint32 Rules = 200;
    const auto document = scene.editing.OpenDocument(AssetId{scene.jump});
    REQUIRE(document);
    CHECK(scene.EditObject<input::InputAction>(
        *document.Value(), scene.Context()->actions[0], "settings",
        [](input::InputAction& action) noexcept {
            Result<void> added = Result<void>::Success();
            for (uint32 count = 0; added && count < Rules; ++count) {
                input::InputModifier modifier(action.settings.modifiers.GetAllocator());
                modifier.kind = input::InputModifierKind::Negate;
                added = action.settings.modifiers.TryPushBack(Move(modifier));
            }

            return added;
        }));
    auto* label =
        scene.FindIn<ui::TextLabel>({List, List, "Jump", "None", "Action Modifiers"}, 0, true);
    REQUIRE(label != nullptr);
    CHECK(StringView(label->GetText()).EndsWith("Negate, and 192 more"));
}

// 메모리가 모자라 매핑을 짓지 못해도 숨긴 필드 행이 나오지 않는다. 다음 편집에서 다시 짓는다.
TEST(InputContextLayout_FailureKeepsFieldsHidden) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    scene.layoutMemory.FailFromAttempt(1);
    REQUIRE(editor::AddInputMapping(scene.target, BaseInputMappings, scene.aim));
    CHECK(scene.Find({List, List}) == 0);
    CHECK(scene.Lists({"Registration"}, {"Registration Tracking Mode"}));
    // 남은 맨 위 줄은 등록 방식의 범주뿐이다.
    CHECK(scene.CountOf(0) == 1);

    scene.layoutMemory.DisableFailure();
    REQUIRE(editor::AddInputMapping(scene.target, BaseInputMappings, scene.aim));
    CHECK(scene.Lists({List, List}, {"Jump", "Fire", "Aim"}));
}

// 다시 짓기 전에 만든 줄은 더는 고치지 않는다.
TEST(InputContextLayout_DropsStaleRows) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.FindIn<editor::InputKeyBox>({List, List, "Jump", "None"}) != nullptr);
    auto* stale = scene.FindIn<editor::InputMappingRow>({List, List, "Jump", "None"});
    REQUIRE(stale != nullptr);
    const SharedPtr<ui::Element> kept = scene.row;
    scene.layout->AddMapping(BaseInputMappings, scene.jump);
    Click(*stale->RemoveButton());
    CHECK(scene.BindingsAre({scene.jump, scene.fire, scene.jump}));
}

// 펼친 매핑은 트리거, 모디파이어, 액션의 것(있는 것만), 설정 차례다.
TEST(InputContextLayout_ShowsMappingFieldsAndActionRules) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Lists({List, List, "Jump", "None"}, {"Triggers", "Modifiers", "Setting Behavior",
                                                     "Player Mappable Key Settings"}));

    // 액션을 고치면 그 매핑의 화면도 바뀐다. 액션은 다른 패키지다.
    const auto document = scene.editing.OpenDocument(AssetId{scene.jump});
    REQUIRE(document);
    CHECK(scene.EditObject<input::InputAction>(*document.Value(), scene.Context()->actions[0],
                                               "settings", [](input::InputAction& action) noexcept {
                                                   input::InputTrigger trigger;
                                                   trigger.type = input::InputTriggerType::Hold;
                                                   trigger.holdTime = 0.5f;
                                                   return action.settings.triggers.TryPushBack(
                                                       trigger);
                                               }));
    CHECK(scene.Lists({List, List, "Jump", "None"},
                      {"Triggers", "Modifiers", "Action Triggers", "Setting Behavior",
                       "Player Mappable Key Settings"}));
    auto* label =
        scene.FindIn<ui::TextLabel>({List, List, "Jump", "None", "Action Triggers"}, 0, true);
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "Hold (0.5 s)");
    CHECK(scene.Lists({List, List, "Fire", "None"}, {"Triggers", "Modifiers", "Setting Behavior",
                                                     "Player Mappable Key Settings"}));
}

// 묶음과 매핑을 끌어 옮긴다. 다른 화면 차례나 다른 묶음의 줄은 받지 않는다.
TEST(InputContextLayout_DropsRows) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    auto* jump = scene.FindIn<editor::InputMappingRow>({List, List, "Jump"});
    REQUIRE(jump != nullptr);
    const InputMappingRowPlace moved = jump->Place();
    auto* fire = scene.FindIn<editor::InputMappingRow>({List, List, "Fire"});
    REQUIRE(fire != nullptr);
    const InputMappingRowPlace onto = fire->Place();
    scene.layout->Drop(moved, onto, InputDropSide::Above);
    CHECK(scene.BindingsAre({scene.jump, scene.fire}));
    scene.layout->Drop(moved, onto, InputDropSide::Below);
    CHECK(scene.BindingsAre({scene.fire, scene.jump}));
    CHECK(scene.Lists({List, List}, {"Fire", "Jump"}));

    // 화면을 다시 지었으므로 앞의 자리는 뜻이 없다.
    scene.layout->Drop(onto, moved, InputDropSide::Below);
    CHECK(scene.BindingsAre({scene.fire, scene.jump}));
}

// 프로필의 매핑도 같은 모양이다.
TEST(InputContextLayout_ShowsProfiles) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Lists({List, Profiles}, {}));
    REQUIRE(scene.Press({List, Profiles}, 0));
    REQUIRE(scene.Context()->data.profileOverrides.Size() == 1);
    CHECK(scene.Lists({List, Profiles}, {"Unnamed Profile"}));
    CHECK(scene.Lists({List, Profiles, "Unnamed Profile"}, {"Profile", List}));

    REQUIRE(scene.Press({List, Profiles, "Unnamed Profile", List}, 0));
    scene.layout->ChangeAction(0, {}, AssetId{scene.aim});
    CHECK(scene.Lists({List, Profiles, "Unnamed Profile", List}, {"Aim"}));
    CHECK(scene.Lists({List, List}, {"Jump", "Fire"}));
    CHECK(scene.ActionsAre({scene.jump, scene.fire, scene.aim}));

    REQUIRE(scene.Press({List, Profiles, "Unnamed Profile"}, 0));
    CHECK(scene.Context()->data.profileOverrides.IsEmpty());
    CHECK(scene.ActionsAre({scene.jump, scene.fire}));
    REQUIRE(scene.Undo());
    REQUIRE(scene.Press({List, Profiles}, 1));
    CHECK(scene.Lists({List, Profiles}, {}));
}

// 액션 에셋의 이름을 바꾸면 묶음의 이름도 바뀐다.
TEST(InputContextLayout_FollowsActionRename) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    AssetOperationReport report(env.allocator);
    REQUIRE(scene.scene.session.Rename("/Game/Jump", "Leap", report));
    scene.events.Publish(scene.events.Revision() + 1);
    CHECK(scene.Lists({List, List}, {"Leap", "Fire"}));
}

// 읽기 전용이면 보이기만 한다.
TEST(InputContextLayout_ReadOnlyDisablesRows) {
    AssetEnv env;
    LayoutScene scene(env, true);
    REQUIRE(scene.ready);
    CHECK(scene.Lists({List, List}, {"Jump", "Fire"}));
    CHECK(!scene.Press({List, List}, 0) && !scene.Press({List, List}, 1));
    auto* group = scene.FindIn<editor::InputMappingRow>({List, List, "Jump"});
    REQUIRE(group != nullptr);
    CHECK(!group->AddButton()->IsEnabled() && !group->RemoveButton()->IsEnabled());
    auto* key = scene.FindIn<editor::InputKeyBox>({List, List, "Jump", "None"});
    REQUIRE(key != nullptr);
    CHECK(!key->IsEnabled());
    scene.layout->AddMapping(BaseInputMappings, {});
    CHECK(scene.BindingsAre({scene.jump, scene.fire}) && scene.notices == 1);
}

// 상한을 넘는 매핑은 숨기고 몇 개인지 알린다. 필드 행으로 돌아가지 않는다.
TEST(InputContextLayout_TellsHiddenMappings) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    // 하나씩 더하면 그때마다 다시 지으므로 한 번에 더한다.
    constexpr uint32 Added = 300;
    CHECK(scene.EditObject<input::InputContext>(
        *scene.target.document, scene.target.context, "data",
        [&](input::InputContext& context) noexcept {
            Result<void> added = Result<void>::Success();
            for (uint32 count = 0; added && count < Added; ++count) {
                input::InputBinding binding(scene.env.allocator);
                binding.action = scene.jump;
                added = context.data.bindings.TryPushBack(Move(binding));
            }

            return added;
        }));

    const uint64 category = scene.Find({List});
    REQUIRE(category != 0 && scene.CountOf(category) == 3);
    ui::PropertyGridItem item;
    REQUIRE(scene.Source().Describe(scene.KeyAt(category, 2), item));
    auto text = ResolveText(item.displayName.text, TextContextSnapshot::Source());
    REQUIRE(text);
    // 묶음 상한 256에서 머리 둘과 Jump를 빼면 매핑 253개가 보인다. 숨은 것은 Jump 48개와 Fire다.
    CHECK(text.Value().value.View() ==
          "49 more entries are not shown because the list is too long.");
    CHECK(scene.Lists({List, Profiles}, {}));
}

// 두 번 시작하지 못하고, 놓은 뒤에는 아무 일도 하지 않는다.
TEST(InputContextLayout_StartsOnceAndReleases) {
    AssetEnv env;
    LayoutScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.layout
              ->Start({.document = scene.target.document,
                       .commands = scene.target.commands,
                       .assets = &scene.scene.session})
              .Error() == ErrorCode::AlreadyExists);
    auto other = SharedPtr<editor::InputContextLayout>::TryMake(env.allocator, env.allocator);
    REQUIRE(other);
    CHECK(other.Value()->Start({}).Error() == ErrorCode::InvalidArgument);

    REQUIRE(scene.view->SetTargets({}));
    scene.layout->Release();
    scene.layout->AddMapping(BaseInputMappings, {});
    scene.layout->AddProfile();
    CHECK(scene.BindingsAre({scene.jump, scene.fire}) && scene.notices == 0);
    scene.layout->Release();
}

} // namespace input_context_layout_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
