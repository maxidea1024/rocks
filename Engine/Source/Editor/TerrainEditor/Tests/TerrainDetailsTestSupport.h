#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorView.h>
#include <TestSupport/Test.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Controls/Button.h>

#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::details_support {

using namespace panel_support;

// 레벨의 객체를 보이는 Inspector 하나를 더한 장면이다. 배치는 layouts에 등록한다. Base는 지형
// 패널의 장면이다. 등록한 배치는 파생 장면이 CloseInspector 뒤에 놓는다.
template <typename Base>
struct DetailsSceneOf : Base {
    using Base::allocator;
    using Base::editors;
    using Base::Settle;
    using Base::shaper;
    using Base::tools;

    explicit DetailsSceneOf(AssetEnv& env) noexcept : Base(env), layouts(env.allocator) {
    }

    // 패널을 만들고 배치를 등록한 뒤에 부른다.
    bool OpenInspector() noexcept {
        auto view =
            SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!view || !view.Value()->Initialize({.editors = &editors, .layouts = &layouts})) {
            return false;
        }

        inspector = view.Value();
        return true;
    }

    void CloseInspector() noexcept {
        inspector.Reset();
    }

    bool Inspect(Span<const ObjectHandle> objects) noexcept {
        editor::EditorLevelSession& levels = *tools.setup.level.levels;
        const bool isSet = inspector
                               ->SetTargets({.document = levels.Document(),
                                             .commands = &levels.Commands(),
                                             .objects = objects})
                               .IsOk();
        inspector->FlushPending();
        return isSet;
    }

    ui::PropertyGridSource& Shown() noexcept {
        return inspector->Grid()->Source();
    }

    // 필드의 도구 이름이나 단추 줄의 이름이 name인 줄의 key다. 없으면 0이다.
    uint64 FindUnder(uint64 parent, StringView name) noexcept {
        for (uint32 index = 0; index < Shown().ChildCount(parent); ++index) {
            const uint64 key = Shown().ChildKey(parent, index);
            ui::PropertyGridItem item;
            if (Shown().Describe(key, item) &&
                (item.internalName == name || item.persistId.EndsWith(name))) {
                return key;
            }

            if (const uint64 found = FindUnder(key, name)) {
                return found;
            }
        }

        return 0;
    }

    uint64 FindShown(StringView name) noexcept {
        for (uint32 index = 0; index < Shown().RootCount(); ++index) {
            if (const uint64 found = FindUnder(Shown().RootKey(index), name)) {
                return found;
            }
        }

        return 0;
    }

    // 줄의 값 칸이나 줄 전체다. 없으면 null이다.
    SharedPtr<ui::Element> ShownCell(StringView name) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = FindShown(name);
        if (key == 0 || !Shown().Describe(key, item)) {
            return {};
        }

        auto whole = Shown().MakeWholeRowElement(item, allocator);
        if (whole && whole.Value()) {
            return whole.Value();
        }

        auto made = Shown().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    bool PressRow(StringView name) noexcept {
        const SharedPtr<ui::Element> cell = ShownCell(name);
        auto* const button = Part<ui::Button>(cell);
        if (button == nullptr) {
            return false;
        }

        PressElement(*button);
        return Settle();
    }

    editor::InspectorClassLayouts layouts;
    SharedPtr<editor::InspectorView> inspector;
};

} // namespace rocks::test::terrain_editor::details_support

#endif // ROCKS_WITH_EDITOR_DATA
