#pragma once

#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/Instances/MaterialInstanceDetails.h"
#include "../Private/MaterialMaskCell.h"
#include "../Private/MaterialReferenceCell.h"
#include "MaterialInstanceTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Localization/TextContext.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridCustomFilter.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>

// 인스턴스 세부 패널의 시험대다: 패널 하나와 실제 Inspector 보기. 줄은 화면 없이 원본에서 찾는다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

inline constexpr StringView DetailsBasePath = "/Game/Instances/M_Base";

// 시험의 clipboard다.
inline String& DetailsClipboard() noexcept {
    static SystemAllocator allocator;
    static String text(allocator);
    return text;
}

// DetailsClipboard를 쓰는 플랫폼이다.
inline ui::Platform DetailsClipboardPlatform() noexcept {
    return {.readClipboardText =
                [](String& out) noexcept { return out.TryAssign(DetailsClipboard().View()); },
            .writeClipboardText =
                [](StringView text) noexcept { return DetailsClipboard().TryAssign(text); }};
}

// root 아래의 skip번째 T다. 없으면 null이다.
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

// 실제 Inspector 보기 하나와 그 줄을 찾는 함수들이다. 화면은 MakeContent를 받은 쪽이 놓는다.
struct InspectorPanel {
    explicit InspectorPanel(Allocator& allocator) noexcept
        : allocator(allocator), editors(allocator) {
        auto text = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        if (text && editor::RegisterDefaultValueEditors(editors) &&
            editor::RegisterMaterialReferenceCell(editors) &&
            editor::RegisterMaterialMaskCell(editors)) {
            shaper = text.Value();
        }
    }

    editor::AssetDetailsFactory Factory() noexcept {
        return editor::AssetDetailsFactory::CreateRaw(this, &InspectorPanel::MakeContent);
    }

    Result<editor::AssetDetailsContent> MakeContent(const editor::AssetDetailsArgs& args) noexcept {
        using ContentResult = Result<editor::AssetDetailsContent>;
        auto made =
            SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, args.shaper, platform);
        if (!made) {
            return ContentResult::Failure(made.Error());
        }

        if (auto started = made.Value()->Initialize({.editors = &editors,
                                                     .instanceLayouts = args.instanceLayouts,
                                                     .emptyText = args.emptyText,
                                                     .customFilter = args.customFilter});
            !started) {
            return ContentResult::Failure(started.Error());
        }

        shown = made.Value();
        filter = args.customFilter;
        editor::AssetDetailsContent content;
        content.element = SharedPtr<ui::Element>(shown);
        content.release = Delegate<void()>::CreateLambda([this]() noexcept {
            // 문서는 아직 살아 있다. 구독까지 푼다.
            CHECK(shown->SetTargets({}));
            shown.Reset();
        });
        content.retarget = Delegate<Result<void>(const editor::AssetDetailsTargets&)>::CreateLambda(
            [this](const editor::AssetDetailsTargets& targets) noexcept {
                return shown->SetTargets({.document = targets.document,
                                          .commands = targets.commands,
                                          .objects = targets.objects,
                                          .defaults = targets.defaults});
            });
        return ContentResult::Success(Move(content));
    }

    ui::PropertyGridSource& Source() noexcept {
        return shown->Grid()->Source();
    }

    static bool Shows(const ui::PropertyGridText& name, StringView expected) noexcept {
        auto text = ResolveText(name.text, TextContextSnapshot::Source());
        return text && text.Value().value.View() == expected;
    }

    uint32 CountOf(uint64 parent) noexcept {
        return parent == 0 ? Source().RootCount() : Source().ChildCount(parent);
    }

    uint64 KeyAt(uint64 parent, uint32 index) noexcept {
        return parent == 0 ? Source().RootKey(index) : Source().ChildKey(parent, index);
    }

    // 이름을 바깥부터 따라간 줄이다. 없으면 0이다.
    uint64 Find(std::initializer_list<StringView> path) noexcept {
        uint64 key = 0;
        for (const StringView name : path) {
            uint64 found = 0;
            for (uint32 index = 0; found == 0 && index < CountOf(key); ++index) {
                const uint64 child = KeyAt(key, index);
                ui::PropertyGridItem item;
                if (Source().Describe(child, item) && Shows(item.displayName, name)) {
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

    // parent 바로 아래의 이름이 차례로 names인가다.
    bool Lists(uint64 parent, std::initializer_list<StringView> names) noexcept {
        bool isSame = CountOf(parent) == names.size();
        uint32 index = 0;
        for (const StringView name : names) {
            ui::PropertyGridItem item;
            isSame = isSame && Source().Describe(KeyAt(parent, index++), item) &&
                     Shows(item.displayName, name);
        }

        if (!isSame) {
            PrintNames(parent);
        }

        return isSame;
    }

    // 어긋난 목록의 실제 이름을 찍는다.
    void PrintNames(uint64 parent) noexcept {
        for (uint32 index = 0; index < CountOf(parent); ++index) {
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
    }

    // 이름을 따라간 줄의 전체 폭 내용에서 number번째 T다. 만든 내용은 panel이 쥔다.
    template <class T>
    T* FindInRow(std::initializer_list<StringView> path, usize number = 0) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(Find(path), item)) {
            return nullptr;
        }

        auto element = Source().MakeWholeRowElement(item, allocator);
        row = element ? element.Value() : SharedPtr<ui::Element>();
        return FindElement<T>(row.Get(), number);
    }

    // 값 칸에서 찾는 것이다.
    template <class T>
    T* FindInValue(std::initializer_list<StringView> path, usize number = 0) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(Find(path), item)) {
            return nullptr;
        }

        auto element = Source().MakeValueElement(item, allocator);
        row = element ? element.Value() : SharedPtr<ui::Element>();
        return FindElement<T>(row.Get(), number);
    }

    Allocator& allocator;
    // 보기에 주는 플랫폼이다. clipboard가 드는 시험은 만들기 전에 채운다.
    ui::Platform platform{};
    editor::InspectorValueEditors editors;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<editor::InspectorView> shown;
    // 마지막으로 만든 줄의 내용이다.
    SharedPtr<ui::Element> row;
    SharedPtr<ui::PropertyGridCustomFilter> filter;
};

// 세부 패널과 그 Inspector 보기다. 소멸: 패널(보기를 놓는다) → 값 칸 등록부.
struct DetailsPanel : InspectorPanel {
    explicit DetailsPanel(MaterialInstanceBench& bench,
                          editor::MaterialInstanceDetailsView view =
                              editor::MaterialInstanceDetailsView::Parameters) noexcept
        : InspectorPanel(bench.env.allocator), bench(bench) {
        auto made = SharedPtr<editor::MaterialInstanceDetails>::TryMake(allocator, allocator);
        if (!made || !shaper) {
            return;
        }

        details = Move(made.Value());
        editor::MaterialInstanceDetailsArgs args;
        args.details.allocator = &allocator;
        args.details.shaper = shaper;
        args.makeDetails = Factory();
        args.editing = bench.instances.Get();
        args.view = view;
        args.packages = bench.set.Get();
        args.catalog = &bench.catalog.Catalog();
        args.readPath = Delegate<Result<void>(AssetId, String&)>::CreateLambda(
            [](AssetId, String& out) noexcept { return out.TryAssign(DetailsBasePath); });
        args.saveSibling = Delegate<void()>::CreateLambda([this]() noexcept { ++siblings; });
        args.saveChild = Delegate<void()>::CreateLambda([this]() noexcept { ++children; });
        args.saveLayerChild = Delegate<void(Guid, editor::MaterialLayerSlot)>::CreateLambda(
            [this](Guid layer, editor::MaterialLayerSlot slot) noexcept {
                ++layerChildren;
                childLayer = layer;
                childSlot = slot;
            });
        args.onOnlyOverriddenChanged = Delegate<void(bool)>::CreateLambda(
            [this](bool isOnly) noexcept { savedOnlyOverridden = isOnly; });
        args.platform = DetailsClipboardPlatform();
        args.notify = Delegate<void(Text)>::CreateLambda([this](Text) noexcept { ++problems; });
        ready = details->Start(Move(args)).IsOk() && shown;
        bench.instances->SetOnRowsChanged(
            MaterialInstanceEditing::ChangeHandler::CreateLambda([this]() noexcept {
                if (details) {
                    details->NoteRowsChanged();
                }
            }));
    }

    ~DetailsPanel() {
        if (bench.instances) {
            bench.instances->SetOnRowsChanged({});
        }

        if (details) {
            details->Stop();
        }
    }

    MaterialInstanceBench& bench;
    SharedPtr<editor::MaterialInstanceDetails> details;
    uint32 siblings = 0;
    uint32 children = 0;
    uint32 layerChildren = 0;
    Guid childLayer{};
    editor::MaterialLayerSlot childSlot = editor::MaterialLayerSlot::Layer;
    uint32 problems = 0;
    Optional<bool> savedOnlyOverridden;
    bool ready = false;
};

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
