#pragma once

#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../../Inspector/Private/Editors/InspectorAssetMenu.h"
#include "../Private/InputContextLayout.h"
#include "../Private/InputCurveCleanup.h"
#include "../Private/InputFieldCells.h"
#include "InputContextScene.h"
#include "InputViewTestSupport.h"

#include <Base/Compiler.h>
#include <CurveAssets/CurveAssetConstants.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Text/TextLabel.h>

// 입력 필드의 값 칸을 실제 Inspector 보기에서 다루는 시험의 장면이다(Docs/Design/InputActions
// 9.6·9.7절 — IA6c5). 창과 같은 재료를 쓴다: 컨텍스트에는 매핑 배치, 모든 입력 에셋에는 커브
// 정리.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::input_cell_test {

using namespace rocks::input_context_test;
using namespace rocks::input_view_test;

// 소멸: 보기 → 배치 → 정리 → 장면.
struct CellScene : EditingScene {
    explicit CellScene(AssetEnv& testEnv) noexcept
        : EditingScene(testEnv), editors(testEnv.allocator), events(testEnv.allocator) {
        auto text = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(testEnv.allocator,
                                                                          testEnv.allocator);
        ready = ready && text && editor::RegisterDefaultValueEditors(editors) &&
                editor::RegisterInputFieldCells(editors);
        if (text) {
            shaper = text.Value();
        }
    }

    ~CellScene() {
        Hide();
    }

    // asset의 대표 객체다. 패키지를 연다.
    ObjectHandle ObjectOf(AssetId asset) noexcept {
        auto package = Packages().Open(asset);
        auto object = package ? Packages().Registry().FindChild(Packages().Access(),
                                                                package.Value(), StringView())
                              : Result<ObjectHandle>::Failure(package.Error());
        return object ? object.Value() : ObjectHandle{};
    }

    // 컨텍스트 안에 매핑 이름이 name인 액션 하나를 담는다. id는 그 액션의 실효 id다.
    bool EmbedAction(const Guid& id, StringView name) noexcept {
        ObjectRegistry& registry = Packages().Registry();
        const ObjectAccessContext access = Packages().Access();
        auto made = registry.NewObject<input::InputAction>(access, TypeIdOf<input::InputAction>(),
                                                           target.context, "Embedded");
        if (!made) {
            return false;
        }

        input::InputAction* action = Pointer<input::InputAction>(registry, made.Value().Handle());
        action->id = id;
        input::PlayerMappingSettings mapping(env.allocator);
        if (!mapping.name.TryAssign(name)) {
            return false;
        }

        action->settings.mappingSettings = Move(mapping);
        return EditObject<input::InputContext>(
            *target.document, target.context, "actions", [&](input::InputContext& value) noexcept {
                return registry.AddReference(access, target.context, value.actions,
                                             made.Value().Handle());
            });
    }

    template <class T>
    const T* Read(ObjectHandle object) noexcept {
        return Pointer<T>(Packages().Registry(), object);
    }

    // asset의 창을 연다. 앞에서 연 창은 닫는다.
    bool Show(AssetId asset, bool isReadOnly = false) noexcept {
        auto opened = editing.OpenDocument(asset);
        const ObjectHandle object = ObjectOf(asset);
        return opened && Show(*opened.Value(), object, isReadOnly);
    }

    bool ShowContext(bool isReadOnly = false) noexcept {
        return Show(*target.document, target.context, isReadOnly);
    }

    void Hide() noexcept {
        cell.Reset();
        if (view) {
            CHECK(view->SetTargets({}));
            view.Reset();
        }

        if (layout) {
            layout->Release();
            layout.Reset();
        }

        cleanup.Release();
    }

    ui::PropertyGridSource& Source() noexcept {
        view->FlushPending();
        return view->Grid()->Source();
    }

    // 이름이 name인 number번째 줄이다(깊이 우선). 없으면 0이다.
    uint64 Find(StringView name, usize number = 0) noexcept {
        ui::PropertyGridSource& source = Source();
        for (uint32 index = 0; index < source.RootCount(); ++index) {
            if (const uint64 found = FindBelow(source, source.RootKey(index), name, number)) {
                return found;
            }
        }

        return 0;
    }

    // 그 줄의 값 칸에서 첫 T다. 만든 칸은 다음 칸을 만들 때까지 산다.
    template <class T>
    T* Cell(StringView name, usize number = 0) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(Find(name, number), item)) {
            return nullptr;
        }

        auto made = Source().MakeValueElement(item, env.allocator);
        cell = made ? made.Value() : SharedPtr<ui::Element>();
        usize skip = 0;
        return FindElement<T>(cell.Get(), skip);
    }

    // 지금 칸의 맨 아래 줄 글이다. 숨었으면 빈 글이다.
    StringView Note() noexcept {
        const usize count = cell ? cell->ChildCount() : 0;
        auto* label =
            count > 0 ? ui::ElementCast<ui::TextLabel>(cell->ChildAt(count - 1)) : nullptr;
        return label != nullptr && label->GetVisibility() == ui::Visibility::Visible
                   ? label->GetText()
                   : StringView();
    }

    bool UndoDocument() noexcept {
        editor::CommandHeader header;
        header.document = shown->Id();
        return edits.Undo(header).IsSuccess();
    }

    bool RedoDocument() noexcept {
        editor::CommandHeader header;
        header.document = shown->Id();
        return edits.Redo(header).IsSuccess();
    }

    SharedPtr<ui::TextShaper> shaper;
    ui::Platform platform{};
    editor::InspectorValueEditors editors;
    editor::ShellAssetEvents events;
    editor::InputCurveCleanup cleanup;
    SharedPtr<editor::InputContextLayout> layout;
    SharedPtr<editor::InspectorView> view;
    SharedPtr<ui::Element> cell;
    editor::EditDocument* shown = nullptr;

private:
    bool Show(editor::EditDocument& document, ObjectHandle object, bool isReadOnly) noexcept {
        Hide();
        shown = &document;
        document.SetReadOnly(isReadOnly);
        if (!cleanup.Start({.packages = &Packages(),
                            .document = &document,
                            .commands = &edits,
                            .object = object})) {
            return false;
        }

        Allocator& allocator = env.allocator;
        Span<const editor::InspectorInstanceLayout> layouts;
        if (object == target.context) {
            auto made = SharedPtr<editor::InputContextLayout>::TryMake(allocator, allocator);
            if (!made || !made.Value()->Start({.document = &document,
                                               .commands = &edits,
                                               .context = object,
                                               .assets = &scene.session,
                                               .assetEvents = &events})) {
                return false;
            }

            layout = made.Value();
            layouts = layout->Layouts();
        }

        auto made =
            SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, shaper, platform);
        if (!made || !made.Value()->Initialize({.editors = &editors, .instanceLayouts = layouts})) {
            return false;
        }

        view = made.Value();
        view->SetAssetContext({.assets = &scene.session});
        return view
            ->SetTargets({.document = &document,
                          .commands = &edits,
                          .objects = Span<const ObjectHandle>(&object, 1)})
            .IsOk();
    }

    static uint64 FindBelow(ui::PropertyGridSource& source, uint64 key, StringView name,
                            usize& skip) noexcept {
        ui::PropertyGridItem item;
        if (source.Describe(key, item) && ShowsText(item.displayName.text, name) && skip-- == 0) {
            return key;
        }

        for (uint32 index = 0; index < source.ChildCount(key); ++index) {
            if (const uint64 found = FindBelow(source, source.ChildKey(key, index), name, skip)) {
                return found;
            }
        }

        return 0;
    }
};

} // namespace rocks::input_cell_test

#endif // ROCKS_WITH_EDITOR_DATA
