#include "EditorBudgetScene.h"

#include <Core/Diagnostics/LogEvent.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/Logs/OutputLog.h>
#include <ToolElements/Menus/MenuBar.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui::budget {

namespace {

// 측정용 고정 문구다(번역하지 않는다 — 측정 장면의 합성 글자).
constexpr TextLiteral EditorBudgetMenus[] = {Invariant("File"), Invariant("Edit"),
                                             Invariant("Window"), Invariant("Tools"),
                                             Invariant("Help")};
constexpr StringView EditorBudgetLogCategory = "Budget";
constexpr StringView EditorBudgetIconPath = "Common/Image";
constexpr float EditorBudgetRowHeight = 20.0f;
// 세 칸 비율(트리·격자·로그)이다.
constexpr float EditorBudgetTreeShare = 0.25f;
constexpr float EditorBudgetGridShare = 0.35f;
constexpr float EditorBudgetLogShare = 0.40f;

} // namespace

EditorBudgetScene::EditorBudgetScene(Allocator& allocator) noexcept : allocator_(allocator) {
}

EditorBudgetScene::~EditorBudgetScene() noexcept {
    // 격자·트리가 원본을 빌리므로 내용을 먼저 놓는다(창에서 떼어 낸 뒤 — 실행기 몫).
    root_.Reset();
    log_.Reset();
    status_.Reset();
}

StringView EditorBudgetScene::CaseName(uint32) const noexcept {
    return "Editor";
}

Result<SharedPtr<Element>> EditorBudgetScene::Build(BudgetSceneContext& context, uint32) noexcept {
    Allocator& allocator = context.allocator;
    font_ = &context.font;
    logLines_ = 0;
    auto root = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto split = SharedPtr<Splitter>::TryMake(allocator, allocator);
    auto status = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!root || !split || !status) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto menu = MakeMenuBar(context);
    auto tools = MakeToolBar(context);
    auto tree = MakeTree(context);
    auto grid = MakeGrid(context);
    auto log = MakeLog(context);
    if (!menu) {
        return menu;
    }

    if (!tools) {
        return tools;
    }

    if (!tree) {
        return tree;
    }

    if (!grid) {
        return grid;
    }

    if (!log) {
        return log;
    }

    split.Value()->SetOrientation(StackDirection::Horizontal);
    Result<void> made = split.Value()->AddSlot(tree.Value(), {.value = EditorBudgetTreeShare});
    if (made) {
        made = split.Value()->AddSlot(grid.Value(), {.value = EditorBudgetGridShare});
    }

    if (made) {
        made = split.Value()->AddSlot(log.Value(), {.value = EditorBudgetLogShare});
    }

    if (made) {
        made = font_->SetText(*status.Value(), "Ready", BudgetFont);
    }

    if (made) {
        made = root.Value()->TryAddSlot(menu.Value(), {});
    }

    if (made) {
        made = root.Value()->TryAddSlot(tools.Value(), {});
    }

    if (made) {
        made = root.Value()->TryAddSlot(split.Value(), {.rule = StackSizeRule::Fill});
    }

    if (made) {
        made = root.Value()->TryAddSlot(status.Value(), {});
    }

    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    status_ = status.Value();
    root_ = root.Value();
    return Result<SharedPtr<Element>>::Success(root_);
}

Result<SharedPtr<Element>> EditorBudgetScene::MakeMenuBar(BudgetSceneContext& context) noexcept {
    if (context.app == nullptr) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = context.allocator;
    auto menuContext = SharedPtr<MenuContext>::TryMake(
        allocator, allocator, *context.app,
        MenuLabelFactory::CreateLambda([&allocator, shaper = context.shaper](
                                           const Text& text, const FontStyle& font) noexcept {
            return MakeStyledLabel(allocator, shaper, text, font);
        }));
    if (!menuContext) {
        return Result<SharedPtr<Element>>::Failure(menuContext.Error());
    }

    auto bar = SharedPtr<MenuBar>::TryMake(allocator, allocator, menuContext.Value());
    if (!bar) {
        return Result<SharedPtr<Element>>::Failure(bar.Error());
    }

    for (const TextLiteral& name : EditorBudgetMenus) {
        auto added =
            bar.Value()->AddMenu(name, MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
                                     menu.AddEntry(Invariant("Entry"), {});
                                     return Result<void>::Success();
                                 }));
        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return Result<SharedPtr<Element>>::Success(bar.Value());
}

Result<SharedPtr<Element>> EditorBudgetScene::MakeToolBar(BudgetSceneContext& context) noexcept {
    ToolBarBuilder builder(context.allocator, context.shaper, {}, ToolBarKind::Normal);
    for (uint32 index = 0; index < EditorBudgetToolBarButtons; ++index) {
        StringBuilder<> label(context.allocator);
        if (auto written = label.TryAppendFormat("Tool {}", index + 1); !written) {
            return Result<SharedPtr<Element>>::Failure(written.Error());
        }

        builder.AddButton(Text::FromValue(label.View()),
                          VectorImageKey::FromPath(EditorBudgetIconPath),
                          {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
    }

    auto bar = builder.MakeToolBar();
    if (!bar) {
        return Result<SharedPtr<Element>>::Failure(bar.Error());
    }

    return Result<SharedPtr<Element>>::Success(bar.Value());
}

Result<SharedPtr<Element>> EditorBudgetScene::MakeTree(BudgetSceneContext& context) noexcept {
    Allocator& allocator = context.allocator;
    auto source = UniquePtr<BudgetRowSource>::TryMake(allocator, allocator, context.font,
                                                      EditorBudgetTreeItems, true);
    if (!source) {
        return Result<SharedPtr<Element>>::Failure(source.Error());
    }

    treeSource_ = Move(source.Value());
    auto tree = SharedPtr<TreeView>::TryMake(allocator, allocator, *treeSource_);
    if (!tree) {
        return Result<SharedPtr<Element>>::Failure(tree.Error());
    }

    Result<void> made = tree.Value()->SetRowHeight(EditorBudgetRowHeight);
    if (made) {
        made = tree.Value()->ExpandAll();
    }

    return made ? Result<SharedPtr<Element>>::Success(tree.Value())
                : Result<SharedPtr<Element>>::Failure(made.Error());
}

Result<SharedPtr<Element>> EditorBudgetScene::MakeGrid(BudgetSceneContext& context) noexcept {
    Allocator& allocator = context.allocator;
    auto source = UniquePtr<BudgetPropertySource>::TryMake(allocator, allocator, context.shaper);
    if (!source) {
        return Result<SharedPtr<Element>>::Failure(source.Error());
    }

    gridSource_ = Move(source.Value());
    if (auto ready = gridSource_->Initialize(); !ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    auto grid = SharedPtr<PropertyGrid>::TryMake(allocator, allocator, context.shaper, Platform{});
    if (!grid) {
        return Result<SharedPtr<Element>>::Failure(grid.Error());
    }

    if (auto ready = grid.Value()->Initialize({.source = gridSource_.Get(), .viewId = "Budget"});
        !ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<Element>>::Success(grid.Value());
}

Result<SharedPtr<Element>> EditorBudgetScene::MakeLog(BudgetSceneContext& context) noexcept {
    Allocator& allocator = context.allocator;
    auto sink = RingLogSink::Create(allocator, EditorBudgetLogLines);
    if (!sink) {
        return Result<SharedPtr<Element>>::Failure(sink.Error());
    }

    sink_ = sink.Value();
    for (usize line = 0; line < EditorBudgetLogLines; ++line) {
        if (auto written = WriteLogLine(logLines_++); !written) {
            return Result<SharedPtr<Element>>::Failure(written.Error());
        }
    }

    auto log = SharedPtr<OutputLog>::TryMake(allocator, allocator, context.shaper, Platform{});
    if (!log) {
        return Result<SharedPtr<Element>>::Failure(log.Error());
    }

    if (auto ready = log.Value()->Initialize({.sink = sink_}); !ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    log_ = log.Value();
    log_->Refresh();
    return Result<SharedPtr<Element>>::Success(log_);
}

Result<void> EditorBudgetScene::WriteLogLine(uint64 index) noexcept {
    StringBuilder<> message(allocator_);
    if (auto written = message.TryAppendFormat("Budget log line {} for the editor scene", index);
        !written) {
        return written;
    }

    LogEvent event;
    event.level = index % 10 == 0 ? LogLevel::Warning : LogLevel::Info;
    event.category = EditorBudgetLogCategory;
    event.message = message.View();
    return sink_->Write(event);
}

ListView* EditorBudgetScene::CountedView() const noexcept {
    return log_ ? log_->List() : nullptr;
}

BudgetTargets EditorBudgetScene::Targets() const noexcept {
    return {.gameUi = EditorBudgetGameUiTarget,
            .laneUi = EditorBudgetLaneUiTarget,
            .gpu = EditorBudgetGpuTarget};
}

Result<void> EditorBudgetScene::Update(uint64 frame) noexcept {
    if (!log_ || !gridSource_ || !status_ || font_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto written = WriteLogLine(logLines_++); !written) {
        return written;
    }

    // 실시간 타이머(OutputLogRefreshSeconds)를 기다리지 않고 프레임마다 다시 읽는다.
    log_->Refresh();
    if (auto updated = gridSource_->Update(frame, EditorBudgetValueUpdates); !updated) {
        return updated;
    }

    StringBuilder<> status(allocator_);
    if (auto written = status.TryAppendFormat("Frame {}", frame); !written) {
        return written;
    }

    return font_->SetText(*status_, status.View(), BudgetFont);
}

} // namespace rocks::ui::budget
