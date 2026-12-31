#pragma once

// 팔레트에 타입 여럿을 넣은 식생 패널이다(Docs/Design/Foliage 11.9절, 11.14절 FL3a6b).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/Mode/FoliageQuestion.h"
#include "../Private/Panel/FoliagePaletteBar.h"
#include "../Private/Panel/FoliagePaletteCommands.h"
#include "../Private/Panel/FoliagePalettePane.h"
#include "../Private/Panel/FoliagePaletteRow.h"
#include "../Private/Panel/FoliagePaletteTile.h"
#include "../Private/Panel/FoliagePaletteViews.h"
#include "../Private/Panel/FoliageTypeAdder.h"
#include "FoliagePanelTestSupport.h"

#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::test::foliage_palette_panel_support {

using namespace rocks::test::foliage_panel_support;

inline constexpr ui::KeyChord UndoKey{.key = input::Key::Z, .control = true};
inline constexpr ui::KeyChord RedoKey{.key = input::Key::Y, .control = true};

// 저장하라고 한 타입을 남긴다.
class RecordingSaving final : public editor::ShellContentSaving {
public:
    explicit RecordingSaving(Allocator& allocator) noexcept : saved(allocator) {
    }

    bool HasDirtyUnder(Span<const StringView>) const noexcept override {
        return false;
    }

    bool SaveUnder(Span<const StringView>) noexcept override {
        return true;
    }

    bool SaveAssets(Span<const AssetId> assets) noexcept override {
        ++calls;
        saved.Clear();
        return saved.TryAppend(assets).IsOk();
    }

    void ConfirmSaveDirty(Continuation&& next) noexcept override {
        next.ExecuteIfBound();
    }

    Array<AssetId> saved;
    uint32 calls = 0;
};

// root 아래(자기 포함)에서 match가 참인 첫 T다.
template <class T, class Match>
T* FindPart(ui::Element* root, const Match& match) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* const self = ui::ElementCast<T>(root); self != nullptr && match(*self)) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* const found = FindPart<T>(root->ChildAt(index), match)) {
            return found;
        }
    }

    return nullptr;
}

struct PaletteScene : PanelScene {
    explicit PaletteScene(AssetEnv& env) noexcept : PanelScene(env), saver(env.allocator) {
        saving = &saver;
    }

    // 상자 타입과 함께 모드를 켜고 패널을 연다.
    bool Start() noexcept {
        const auto define = [this](const Guid& id, StringView name,
                                   const ui::KeyChord& key) noexcept {
            return genericSet
                .Add(id, Text::FromValue(name), Text::FromValue(name),
                     {.primary = key, .secondary = {}}, Text::FromValue("Generic"))
                .IsOk();
        };
        const bool isDefined =
            define(editor::GenericDeleteCommand, "Delete", {.key = input::Key::Delete}) &&
            define(editor::GenericUndoCommand, "Undo", UndoKey) &&
            define(editor::GenericRedoCommand, "Redo", RedoKey);
        auto token = commands.RegisterSet(editor::GenericCommandSetName, genericSet);
        if (!isDefined || !token) {
            return false;
        }

        genericToken = Move(token.Value());
        return EnterWithBush() && Open();
    }

    // "/Game/Foliage/<name>"에 액터 타입을 만들어 저장한다. 못 만들면 0이다.
    AssetId MakeType(StringView path) noexcept {
        return MakeAsset(path, GeneratedType<FoliageTypeActor>::Id());
    }

    AssetId MakeAsset(StringView path, const TypeId& type) noexcept {
        editor::AssetOperationReport report(allocator);
        const auto made =
            level.base.session.CreateAsset(path, type, {}, report, editor::AssetNameChoice::Exact);
        CHECK(made);
        return made ? report.id : AssetId{};
    }

    // 타입을 만들어 팔레트에 더하고 화면을 맞춘다.
    AssetId AddType(StringView path) noexcept {
        const AssetId type = MakeType(path);
        Adder().Add(Span<const AssetId>(&type, 1));
        return Update() ? type : AssetId{};
    }

    // 모드의 일이 끝난 뒤 두 프레임을 그린다. 둘째에서 목록이 새 줄을 놓는다.
    bool Update() noexcept {
        return Settle() && Show() && Show();
    }

    FoliagePalettePane& Pane() noexcept {
        return *Panel().Types()->Palette();
    }

    FoliagePaletteViews& Views() noexcept {
        return Pane().Views();
    }

    FoliageTypeAdder& Adder() noexcept {
        return Pane().Adder();
    }

    FoliagePaletteCommands& Commands() noexcept {
        return Pane().Commands();
    }

    bool IsEnabled(const AssetId& type) noexcept {
        const FoliageToolType* const entry = Mode()->Session().Types().Find(type);
        return entry != nullptr && entry->isEnabled;
    }

    // type의 줄이나 타일이다. 화면에 없으면 null이다.
    FoliagePaletteEntry* Entry(const AssetId& type) noexcept {
        const FoliagePaletteItem* const item = Views().Items().Find(type);
        return item == nullptr ? nullptr
                               : FindPart<FoliagePaletteEntry>(
                                     &Views().Active(), [item](const FoliagePaletteEntry& entry) {
                                         return entry.Item().key == item->key;
                                     });
    }

    bool Choose(const AssetId& type, bool isChosen = true) noexcept {
        const FoliagePaletteItem* const item = Views().Items().Find(type);
        return item != nullptr && Views().Active().SetItemSelection(item->key, isChosen);
    }

    // 고른 타입이 expected와 같은지다. 차례도 본다.
    bool HasChosen(Span<const AssetId> expected) noexcept {
        const Span<const AssetId> chosen = Commands().Chosen();
        bool isSame = chosen.Size() == expected.Size();
        for (usize index = 0; isSame && index < chosen.Size(); ++index) {
            isSame = chosen[index] == expected[index];
        }

        return isSame;
    }

    bool SetLook(bool showsList) noexcept {
        FoliagePaletteLook look = Mode()->PaletteLook();
        look.showsList = showsList;
        Mode()->SetPaletteLook(look);
        return Update();
    }

    // 고른 줄의 메뉴를 연다.
    bool OpenMenu() noexcept {
        return Views().ContextMenu()->OpenAt({}, PanelUser).IsOk() && Show();
    }

    // 열린 메뉴의 항목이다. 없으면 null이다.
    static ui::MenuRow* MenuEntry(ui::MenuAnchor& menu, StringView label) noexcept {
        return menu.MenuContentRef() ? FindPart<ui::MenuRow>(menu.MenuContentRef().Get(),
                                                             [label](const ui::MenuRow& row) {
                                                                 return row.LabelText() == label;
                                                             })
                                     : nullptr;
    }

    // 항목이 있고 누를 수 있으면 누른다.
    bool PressMenu(ui::MenuAnchor& menu, StringView label) noexcept {
        ui::MenuRow* const row = MenuEntry(menu, label);
        if (row == nullptr || !row->IsEnabled()) {
            return false;
        }

        row->Invoke();
        return true;
    }

    // 묻는 창 대신 answer로 답하고 물은 횟수를 센다.
    void Answer(bool answer) noexcept {
        Mode()->SetAsk(FoliageAsk::CreateLambda(
            [this, answer](const ui::Element&, const SharedPtr<ui::TextShaper>&,
                           const FoliageQuestion&, Delegate<void()>&& accept) noexcept {
                ++questions;
                if (answer) {
                    accept.ExecuteIfBound();
                }
            }));
    }

    // Asset Browser에서 끄는 것이다.
    ui::DragEvent Drag(const AssetId& asset, const TypeId& type) noexcept {
        auto made = SharedPtr<editor::AssetDragOperation>::TryMake(allocator, allocator, nullptr);
        const editor::AssetDragItem item{.path = "/Game/A", .asset = asset, .type = type};
        CHECK(made && made.Value()->Initialize(Span<const editor::AssetDragItem>(&item, 1),
                                               Text::FromValue("A")));
        ui::DragEvent event;
        event.operation =
            made ? SharedPtr<ui::DragOperation>(made.Value()) : SharedPtr<ui::DragOperation>();
        return event;
    }

    RecordingSaving saver;
    ui::CommandSet genericSet{allocator};
    editor::CommandSetToken genericToken;
    uint32 questions = 0;
};

} // namespace rocks::test::foliage_palette_panel_support
#endif
