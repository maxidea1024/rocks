#pragma once

#include <Base/Compiler.h>

// Inspector 패널 시험 장면이다(InspectorPanelTests.cpp — 트리와 선택,
// InspectorPanelEditTests.cpp — 컴포넌트 편집이 같이 쓴다).
#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../Private/ComponentTree/ComponentTreeView.h"
#include "../Private/InspectorActorLayout.h"
#include "../Private/InspectorNameArea.h"
#include "../Private/InspectorPanel.h"
#include "InspectorTestFixture.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/CommonText.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks::editor::inspector_panel_test {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using inspector_test_fixture::InspectorTestShaper;

// 레벨 장면의 패널과 Actor 둘이다(첫 Actor는 루트와 그 아래 컴포넌트).
struct InspectorPanelScene {
    explicit InspectorPanelScene(AssetEnv& env) noexcept
        : scene(env), editors(env.allocator), layouts(env.allocator), state(env.allocator),
          generic(env.allocator), commands(env.allocator) {
    }

    ~InspectorPanelScene() {
        panel.Reset();
        genericToken.Reset();
    }

    // shell은 컴포넌트 편집에 쓰는 셸 부품이다(비면 셸 밖 패널).
    bool Start(AssetEnv& env, const InspectorPanelShell& shell = {}) noexcept {
        auto shaper = SharedPtr<InspectorTestShaper>::TryMake(env.allocator, env.allocator);
        if (!scene.Start(env) || !shaper || !RegisterDefaultValueEditors(editors) ||
            !RegisterDefaultClassLayouts(layouts)) {
            return false;
        }

        auto made = SharedPtr<InspectorPanel>::TryMake(
            env.allocator, env.allocator, *scene.levels, *scene.levels, shaper.Value(),
            ui::Platform{}, editors, layouts, InspectorAssetContext{}, StringView("Inspector"),
            state, preferences);
        if (!made) {
            return false;
        }

        made.Value()->SetShell(shell);
        if (!made.Value()->Initialize()) {
            return false;
        }

        panel = made.Value();
        return true;
    }

    // 셸 Generic 셋(이름 바꾸기 F2·지우기 Delete·복제 Ctrl+D)을 commands에 등록한다. Start 앞에
    // 부르고 Start에 {.commands = &commands}를 준다.
    bool RegisterGeneric() noexcept {
        if (!generic.Add(GenericRenameCommand, ui::CommonText::Rename, ui::CommonText::Rename,
                         {.primary = {.key = input::Key::F2}, .secondary = {}}) ||
            !generic.Add(GenericDeleteCommand, ui::CommonText::Delete, ui::CommonText::Delete,
                         {.primary = {.key = input::Key::Delete}, .secondary = {}}) ||
            !generic.Add(GenericDuplicateCommand, ui::CommonText::Duplicate,
                         ui::CommonText::Duplicate,
                         {.primary = {.key = input::Key::D, .control = true}, .secondary = {}})) {
            return false;
        }

        auto registered = commands.RegisterSet(GenericCommandSetName, generic);
        if (!registered) {
            return false;
        }

        genericToken = Move(registered.Value());
        return true;
    }

    // 레벨을 열고 Actor를 둔다.
    bool OpenLevel() noexcept {
        if (!scene.levels->Open(FixedId(MainLevelId))) {
            return false;
        }

        first = scene.Spawn();
        second = scene.Spawn();
        if (first.IsNull() || second.IsNull()) {
            return false;
        }

        root = scene.GiveRoot(first);
        auto added = Level().AddComponent<SceneComponent>(first);
        if (root.IsNull() || !added) {
            return false;
        }

        child = added.Value();
        const ObjectHandle under = root;
        return Level()
            .With<SceneComponent>(
                child, [under](SceneComponent& value) noexcept { return value.AttachTo(under); })
            .IsOk();
    }

    World& Level() noexcept {
        return *scene.levels->GetWorld();
    }

    WorldDocument& Document() noexcept {
        return *scene.levels->Document();
    }

    bool Select(Span<const ObjectHandle> handles) noexcept {
        return scene.levels->Commands()
                   .Select(scene.Header(), {.mode = SelectionMode::Replace, .handles = handles})
                   .status == CommandStatus::Success;
    }

    bool SelectionIs(Span<const ObjectHandle> expected) noexcept {
        const Span<const ObjectHandle> actual = Document().Selection().Elements();
        if (actual.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < actual.Size(); ++index) {
            if (actual[index] != expected[index]) {
                return false;
            }
        }

        return true;
    }

    bool TreeShown() const noexcept {
        return panel->Components()->GetVisibility() == ui::Visibility::Visible;
    }

    // 사용자가 트리에서 그 행 하나만 고른 것과 같다.
    void PickRow(ObjectHandle object) noexcept {
        ComponentTreeView& tree = *panel->Components();
        const uint32 item = tree.Model().FindByObject(object);
        REQUIRE(item != ComponentTreeNoItem);
        auto row = tree.Tree()->FindIndex(tree.Model().Item(item).key);
        REQUIRE(row);
        CHECK(tree.Tree()->NavigateToIndex(row.Value(), 0).IsOk());
    }

    StringView ShownName() const noexcept {
        return panel->View()->NameArea()->NameLabel()->GetText();
    }

    LevelScene scene;
    InspectorValueEditors editors;
    InspectorClassLayouts layouts;
    InspectorViewState state;
    InspectorPreferences preferences;
    ui::CommandSet generic;
    EditorCommands commands;
    CommandSetToken genericToken;
    SharedPtr<InspectorPanel> panel;
    ObjectHandle first{};
    ObjectHandle second{};
    ObjectHandle root{};
    ObjectHandle child{};
};

} // namespace rocks::editor::inspector_panel_test

#endif
