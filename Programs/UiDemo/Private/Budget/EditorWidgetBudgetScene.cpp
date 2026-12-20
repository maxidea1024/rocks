#include "EditorWidgetBudgetScene.h"

#include "../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiBudgetModels/BudgetStatusModel.generated.h>
#include <UiWidget/Core/NativeWidgetHost.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Layout/HorizontalBoxWidget.generated.h>
#include <UiWidget/Layout/VerticalBoxWidget.generated.h>
#include <UiWidget/Lists/TreeViewWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::ui::budget {

namespace {

constexpr StringView EditorWidgetRootName = "Editor";
constexpr StringView EditorWidgetColumnsName = "Columns";
constexpr StringView EditorWidgetTreeName = "Tree";
constexpr StringView EditorWidgetStatusName = "Status";
constexpr StringView EditorWidgetMenuName = "MenuBar";
constexpr StringView EditorWidgetToolsName = "ToolBar";
constexpr StringView EditorWidgetGridName = "Details";
constexpr StringView EditorWidgetLogName = "OutputLog";
// 부품을 담는 NativeWidgetHost 수(메뉴·도구·격자·로그)다.
constexpr usize EditorWidgetHostedParts = 4;

// stack에 child를 layout 칸으로 둔다.
template <class Panel>
Result<void> EditorWidgetAdd(gallery::GalleryWidgetHost& host, ObjectHandle stack,
                             ObjectHandle child, const StackSlot& layout) noexcept {
    return host.Edit<Panel>(stack, [&](Panel& panel) noexcept {
        auto added = panel.AddAt(host.Objects(), child, layout);
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    });
}

} // namespace

EditorWidgetBudgetScene::EditorWidgetBudgetScene(Allocator& allocator) noexcept
    : allocator_(allocator), parts_(allocator), hosts_(allocator) {
}

EditorWidgetBudgetScene::~EditorWidgetBudgetScene() noexcept {
    ReleaseRoot();
    ClearHostedParts();
    bindings_.Reset();
    status_.Reset();
    parts_.Release();
}

StringView EditorWidgetBudgetScene::CaseName(uint32) const noexcept {
    return "EditorWidget";
}

Result<ObjectHandle> EditorWidgetBudgetScene::HostElement(const SharedPtr<Element>& content,
                                                          StringView name) noexcept {
    gallery::GalleryWidgetHost& host = Host();
    auto made = host.Construct(GeneratedType<NativeWidgetHost>::Id(), name);
    if (!made) {
        return made;
    }

    if (auto kept = hosts_.TryPushBack(made.Value()); !kept) {
        return Result<ObjectHandle>::Failure(kept.Error());
    }

    auto set =
        host.Edit<NativeWidgetHost>(made.Value(), [&content](NativeWidgetHost& widget) noexcept {
            return widget.SetContent(content);
        });
    if (!set) {
        return Result<ObjectHandle>::Failure(set.Error());
    }

    return made;
}

void EditorWidgetBudgetScene::ClearHostedParts() noexcept {
    for (const ObjectHandle hosted : hosts_) {
        auto cleared = Host().Edit<NativeWidgetHost>(
            hosted, [](NativeWidgetHost& widget) noexcept { return widget.SetContent({}); });
        if (!cleared) {
            Log::Warning(LogUiDemo, "A hosted budget editor part could not be cleared ({Error})",
                         ErrorCodeName(cleared.Error()));
        }
    }

    hosts_.Clear();
}

Result<SharedPtr<Element>> EditorWidgetBudgetScene::Build(BudgetSceneContext& context,
                                                          uint32) noexcept {
    if (auto ready = PrepareHost(context); !ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    ReleaseRoot();
    ClearHostedParts();
    gallery::GalleryWidgetHost& host = Host();
    ObjectRegistry& objects = host.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    if (auto reserved = hosts_.TryReserve(EditorWidgetHostedParts); !reserved) {
        return Result<SharedPtr<Element>>::Failure(reserved.Error());
    }

    auto menu = parts_.MakeMenuBar(context);
    if (!menu) {
        return menu;
    }

    auto tools = parts_.MakeToolBar(context);
    if (!tools) {
        return tools;
    }

    auto source = parts_.MakeTreeSource(context);
    if (!source) {
        return Result<SharedPtr<Element>>::Failure(source.Error());
    }

    auto grid = parts_.MakeGrid(context);
    if (!grid) {
        return grid;
    }

    auto log = parts_.MakeLog(context);
    if (!log) {
        return log;
    }

    auto menuHost = HostElement(menu.Value(), EditorWidgetMenuName);
    auto toolHost = HostElement(tools.Value(), EditorWidgetToolsName);
    auto gridHost = HostElement(grid.Value(), EditorWidgetGridName);
    auto logHost = HostElement(log.Value(), EditorWidgetLogName);
    auto root = host.Construct(GeneratedType<VerticalBoxWidget>::Id(), EditorWidgetRootName);
    auto columns =
        host.Construct(GeneratedType<HorizontalBoxWidget>::Id(), EditorWidgetColumnsName);
    auto tree = host.Construct(GeneratedType<TreeViewWidget>::Id(), EditorWidgetTreeName);
    auto label = host.Construct(GeneratedType<TextLabelWidget>::Id(), EditorWidgetStatusName);
    if (const ErrorCode error =
            FirstBudgetFailure(menuHost, toolHost, gridHost, logHost, root, columns, tree, label);
        error != ErrorCode::None) {
        return Result<SharedPtr<Element>>::Failure(error);
    }

    Result<void> made = host.Edit<TreeViewWidget>(tree.Value(), [&](TreeViewWidget& view) noexcept {
        auto set = view.SetSource(source.Value());
        if (!set) {
            return set;
        }

        return view.SetRowHeight(EditorBudgetRowHeight);
    });
    if (made) {
        made = host.Edit<TextLabelWidget>(label.Value(), [](TextLabelWidget& text) noexcept {
            return text.SetFontSize(BudgetFont.size);
        });
    }

    // 세 칸은 Element 판 Splitter 비율과 같은 Fill 가중치다.
    const StackSlot treeSlot{.rule = StackSizeRule::Fill, .weight = EditorBudgetTreeShare};
    const StackSlot gridSlot{.rule = StackSizeRule::Fill, .weight = EditorBudgetGridShare};
    const StackSlot logSlot{.rule = StackSizeRule::Fill, .weight = EditorBudgetLogShare};
    if (made) {
        made = EditorWidgetAdd<HorizontalBoxWidget>(host, columns.Value(), tree.Value(), treeSlot);
    }

    if (made) {
        made =
            EditorWidgetAdd<HorizontalBoxWidget>(host, columns.Value(), gridHost.Value(), gridSlot);
    }

    if (made) {
        made =
            EditorWidgetAdd<HorizontalBoxWidget>(host, columns.Value(), logHost.Value(), logSlot);
    }

    if (made) {
        made = EditorWidgetAdd<VerticalBoxWidget>(host, root.Value(), menuHost.Value(), {});
    }

    if (made) {
        made = EditorWidgetAdd<VerticalBoxWidget>(host, root.Value(), toolHost.Value(), {});
    }

    if (made) {
        made = EditorWidgetAdd<VerticalBoxWidget>(host, root.Value(), columns.Value(),
                                                  {.rule = StackSizeRule::Fill});
    }

    if (made) {
        made = EditorWidgetAdd<VerticalBoxWidget>(host, root.Value(), label.Value(), {});
    }

    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    // 상태 글은 모델 결합이다(첫 값 "Ready" — 앞 경우의 결합·모델은 놓는다).
    bindings_.Reset();
    status_.Reset();

    auto status =
        objects.NewObject<BudgetStatusModel>(access, GeneratedType<BudgetStatusModel>::Id());
    if (!status) {
        return Result<SharedPtr<Element>>::Failure(status.Error());
    }

    status_ = Move(status.Value());
    auto bindings = UniquePtr<WidgetFieldBindings>::TryMake(allocator_, objects);
    if (!bindings) {
        return Result<SharedPtr<Element>>::Failure(bindings.Error());
    }

    bindings_ = Move(bindings.Value());
    made = host.Edit<BudgetStatusModel>(status_.Handle(), [](BudgetStatusModel& model) noexcept {
        return model.SetMessage(Invariant("Ready"));
    });
    if (made) {
        auto bound = bindings_->Bind(status_.Handle(), "message", label.Value(),
                                     WidgetSetter(&TextLabelWidget::SetText));
        made = bound ? Result<void>::Success() : Result<void>::Failure(bound.Error());
    }

    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    auto content = TakeRoot(root.Value());
    if (!content) {
        return content;
    }

    // 모두 펼친다(살아 있는 보기에만 — 처음 한 번, 측정 밖).
    made = host.Edit<TreeViewWidget>(
        tree.Value(), [](TreeViewWidget& view) noexcept { return view.ExpandAll(); });
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    return content;
}

ListView* EditorWidgetBudgetScene::CountedView() const noexcept {
    return parts_.LogList();
}

BudgetTargets EditorWidgetBudgetScene::Targets() const noexcept {
    return {.gameUi = EditorBudgetGameUiTarget,
            .laneUi = EditorBudgetLaneUiTarget,
            .gpu = EditorBudgetGpuTarget};
}

Result<void> EditorWidgetBudgetScene::Update(uint64 frame) noexcept {
    if (status_.Handle().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto updated = parts_.Update(frame); !updated) {
        return updated;
    }

    StringBuilder<> message(allocator_);
    if (auto written = message.TryAppendFormat("Frame {}", frame); !written) {
        return written;
    }

    return Host().Edit<BudgetStatusModel>(
        status_.Handle(), [&message](BudgetStatusModel& model) noexcept {
            return model.SetMessage(Text::FromValue(message.View()));
        });
}

} // namespace rocks::ui::budget
