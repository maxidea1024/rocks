#include "EditorBudgetParts.h"

#include <Core/Diagnostics/LogEvent.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/Logs/OutputLog.h>
#include <ToolElements/Menus/MenuBar.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::ui::budget {

namespace {

// 측정용 고정 문구다(번역하지 않는다 — 측정 장면의 합성 글자).
constexpr TextLiteral EditorBudgetMenus[] = {Invariant("File"), Invariant("Edit"),
                                             Invariant("Window"), Invariant("Tools"),
                                             Invariant("Help")};
constexpr StringView EditorBudgetLogCategory = "Budget";
constexpr StringView EditorBudgetIconPath = "Common/Image";
// 로그 줄 열에 하나가 Warning이다.
constexpr uint64 EditorBudgetWarningEvery = 10;

} // namespace

EditorBudgetParts::EditorBudgetParts(Allocator& allocator) noexcept : allocator_(allocator) {
}

EditorBudgetParts::~EditorBudgetParts() noexcept {
    Release();
}

void EditorBudgetParts::Release() noexcept {
    log_.Reset();
    sink_.Reset();
    gridSource_.Reset();
    treeSource_.Reset();
    logLines_ = 0;
}

Result<SharedPtr<Element>> EditorBudgetParts::MakeMenuBar(BudgetSceneContext& context) noexcept {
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

Result<SharedPtr<Element>> EditorBudgetParts::MakeToolBar(BudgetSceneContext& context) noexcept {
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

Result<SharedRef<BudgetRowSource>>
EditorBudgetParts::MakeTreeSource(BudgetSceneContext& context) noexcept {
    auto source = SharedRef<BudgetRowSource>::TryMake(context.allocator, context.allocator,
                                                      context.font, EditorBudgetTreeItems, true);
    if (source) {
        treeSource_ = source.Value().AsSharedPtr();
    }

    return source;
}

Result<SharedPtr<Element>> EditorBudgetParts::MakeGrid(BudgetSceneContext& context) noexcept {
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

Result<SharedPtr<Element>> EditorBudgetParts::MakeLog(BudgetSceneContext& context) noexcept {
    Allocator& allocator = context.allocator;
    logLines_ = 0;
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

Result<void> EditorBudgetParts::WriteLogLine(uint64 index) noexcept {
    StringBuilder<> message(allocator_);
    if (auto written = message.TryAppendFormat("Budget log line {} for the editor scene", index);
        !written) {
        return written;
    }

    LogEvent event;
    event.level = index % EditorBudgetWarningEvery == 0 ? LogLevel::Warning : LogLevel::Info;
    event.category = EditorBudgetLogCategory;
    event.message = message.View();
    return sink_->Write(event);
}

Result<void> EditorBudgetParts::Update(uint64 frame) noexcept {
    if (!log_ || !gridSource_ || !sink_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto written = WriteLogLine(logLines_++); !written) {
        return written;
    }

    // 실시간 타이머(OutputLogRefreshSeconds)를 기다리지 않고 프레임마다 다시 읽는다.
    log_->Refresh();
    return gridSource_->Update(frame, EditorBudgetValueUpdates);
}

ListView* EditorBudgetParts::LogList() const noexcept {
    return log_ ? log_->List() : nullptr;
}

} // namespace rocks::ui::budget
