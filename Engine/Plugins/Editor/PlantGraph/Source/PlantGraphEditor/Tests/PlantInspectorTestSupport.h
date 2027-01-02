#pragma once

#include "PlantGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>

// 세부 정보를 진짜 Inspector로 만드는 시험 장면이다(Docs/Design/Foliage 21.9절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::plant_graph_editor_test {

template <class T>
T* FindElement(ui::Element* root) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* const self = ui::ElementCast<T>(root)) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* const found = FindElement<T>(root->ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

// 세부 내용이 진짜 Inspector인 장면이다. views는 만든 차례다.
struct PlantInspectorScene : PlantGraphEditorScene {
    static constexpr usize MaxViews = 4;

    PlantInspectorScene(const char* project, const char* engine) noexcept
        : PlantGraphEditorScene(project, engine), editors(allocator) {
        details.Reset();
        auto made = extensions.RegisterAssetDetails(
            {.make = editor::AssetDetailsFactory::CreateLambda(
                 [this](const editor::AssetDetailsArgs& args) noexcept {
                     return MakeInspector(args);
                 }),
             .lease = {}});
        ready = ready && editor::RegisterDefaultValueEditors(editors) && made;
        if (made) {
            details = Move(made.Value());
        }
    }

    ~PlantInspectorScene() noexcept {
        CloseContent();
        for (SharedPtr<editor::InspectorView>& view : views) {
            view.Reset();
        }
    }

    Result<editor::AssetDetailsContent>
    MakeInspector(const editor::AssetDetailsArgs& args) noexcept {
        using Made = Result<editor::AssetDetailsContent>;
        auto made = SharedPtr<editor::InspectorView>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper), ui::Platform{});
        if (!made || madeViews >= MaxViews) {
            return Made::Failure(made ? ErrorCode::CapacityExceeded : made.Error());
        }

        editor::InspectorView* const view = made.Value().Get();
        view->SetAssetContext({.assets = &scene.session});
        const auto showAsset = [view, document = args.document, commands = args.commands,
                                object = args.object]() noexcept {
            return view->SetTargets({.document = document,
                                     .commands = commands,
                                     .objects = Span<const ObjectHandle>(&object, 1)});
        };
        auto shown =
            view->Initialize({.editors = &editors, .instanceLayouts = args.instanceLayouts});
        shown = shown ? showAsset() : Move(shown);
        if (!shown) {
            return Made::Failure(shown.Error());
        }

        views[madeViews++] = made.Value();
        return Made::Success(
            {.element = SharedPtr<ui::Element>(made.Value()),
             .release =
                 Delegate<void()>::CreateLambda([view]() noexcept { CHECK(view->SetTargets({})); }),
             .retarget = Delegate<Result<void>(const editor::AssetDetailsTargets&)>::CreateLambda(
                 [view, showAsset](const editor::AssetDetailsTargets& next) noexcept {
                     return next.document == nullptr
                                ? showAsset()
                                : view->SetTargets({.document = next.document,
                                                    .commands = next.commands,
                                                    .objects = next.objects,
                                                    .defaults = next.defaults});
                 })});
    }

    ui::PropertyGridSource& Source(usize view) const noexcept {
        return views[view]->Grid()->Source();
    }

    // persistId의 끝이 "/tag"인 줄이다. 없으면 0이다.
    uint64 FindBelow(usize view, uint64 parent, StringView tag) const noexcept {
        for (uint32 index = 0; index < Source(view).ChildCount(parent); ++index) {
            const uint64 key = Source(view).ChildKey(parent, index);
            ui::PropertyGridItem item;
            if (Source(view).Describe(key, item) && item.persistId.EndsWith(tag)) {
                return key;
            }

            if (const uint64 found = FindBelow(view, key, tag); found != 0) {
                return found;
            }
        }

        return 0;
    }

    uint64 Find(usize view, StringView tag) const noexcept {
        for (uint32 index = 0; index < Source(view).RootCount(); ++index) {
            if (const uint64 found = FindBelow(view, Source(view).RootKey(index), tag);
                found != 0) {
                return found;
            }
        }

        return 0;
    }

    SharedPtr<ui::Element> Cell(usize view, StringView tag) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = Find(view, tag);
        if (key == 0 || !Source(view).Describe(key, item)) {
            return {};
        }

        auto made = Source(view).MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    bool IsRowEnabled(usize view, StringView tag) const noexcept {
        ui::PropertyGridItem item;
        const uint64 key = Find(view, tag);
        return key != 0 && Source(view).Describe(key, item) && item.enabled;
    }

    editor::InspectorValueEditors editors;
    SharedPtr<editor::InspectorView> views[MaxViews];
    usize madeViews = 0;
};

} // namespace rocks::plant_graph_editor_test

#endif // ROCKS_WITH_EDITOR_DATA
