#include "ShellContent.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Style/StrataStyle.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/TextContext.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Logs/OutputLog.h>
#include <UiCore/Brush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuContext.h>

namespace rocks::editor {

namespace {

// 셸이 쓰는 모듈 이름(패널 소유자)이다.
constexpr StringView ShellModuleName = "EditorFramework";
// 기본 배치에서 아래 Output Log가 차지하는 높이 비율이다.
constexpr float ShellLogPanelShare = 0.3f;

// StrataStyle 값을 찾는다(부모 EditorStyle까지). 없으면 계약 위반이라 Error와 NotFound다.
template <typename T>
Result<T> FindShellStyle(const ShellResources& resources, StringView key) noexcept {
    const T* found = resources.styles.FindStyle<T>(resources.strata, key);
    if (!found) {
        Log::Error(LogEditorFramework, "Shell style '{Key}' is missing from {Set}", key,
                   StrataStyleName);
        return Result<T>::Failure(ErrorCode::NotFound);
    }

    return Result<T>::Success(*found);
}

// text 레이블을 만들어 여백 Frame에 담는다. labelOut을 주면 레이블을 돌려준다(self-test 표본 영역).
Result<SharedPtr<ui::Frame>>
MakeFramedLabel(Allocator& allocator, const PanelLabelFactory& makeLabel, StringView text,
                const ui::Brush& brush, Vec4 padding,
                SharedPtr<ui::TextLabel>* labelOut = nullptr) noexcept {
    auto label = makeLabel.Execute(text, ui::FontStyle{});
    if (!label) {
        return Result<SharedPtr<ui::Frame>>::Failure(label.Error());
    }

    if (labelOut != nullptr) {
        *labelOut = label.Value();
    }

    auto frame = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!frame) {
        return frame;
    }

    if (auto built = frame.Value()->Construct(
            {.content = label.Value(), .brush = brush, .padding = padding});
        !built) {
        return Result<SharedPtr<ui::Frame>>::Failure(built.Error());
    }

    return frame;
}

ui::Brush NoBrush() noexcept {
    ui::Brush none;
    none.mode = ui::BrushMode::None;
    return none;
}

// 빈 패널 내용을 만드는 함수다(안내 글자 하나 — hint는 ShellTexts가 쥔 문자열).
PanelContentFactory HintPanel(const PanelLabelFactory& makeLabel, StringView hint,
                              Vec4 padding) noexcept {
    const PanelLabelFactory* labels = &makeLabel;
    return PanelContentFactory::CreateLambda(
        [labels, hint,
         padding](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
            auto frame = MakeFramedLabel(context.allocator, *labels, hint, NoBrush(), padding);
            if (!frame) {
                return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
            }

            return Result<SharedPtr<ui::Element>>::Success(frame.Value());
        });
}

// Output Log 패널 내용을 만드는 함수다(21.3절 3): 고리를 읽는 OutputLog(콘솔 입력 없음 — STD39).
// 만든 부품은 log.view가 약하게 기억한다.
PanelContentFactory OutputLogPanel(ShellOutputLog& log) noexcept {
    ShellOutputLog* source = &log;
    return PanelContentFactory::CreateLambda(
        [source](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
            Allocator& allocator = context.allocator;
            const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                         .writeClipboardText = &platform::WriteClipboardText};
            auto view =
                SharedPtr<ui::OutputLog>::TryMake(allocator, allocator, source->shaper, clipboard);
            if (!view) {
                return Result<SharedPtr<ui::Element>>::Failure(view.Error());
            }

            if (auto ready = view.Value()->Initialize({.sink = source->sink}); !ready) {
                Log::Error(LogEditorFramework, "The Output Log panel could not be built ({Error})",
                           ErrorCodeName(ready.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
            }

            source->view = WeakPtr<ui::OutputLog>(view.Value());
            return Result<SharedPtr<ui::Element>>::Success(view.Value());
        });
}

} // namespace

Result<ShellContent> BuildShellContent(Allocator& allocator, const PanelLabelFactory& makeLabel,
                                       const ShellResources& resources) noexcept {
    ShellContent content;
    auto area = SharedPtr<ui::DockManager>::TryMake(allocator, allocator);
    if (!area) {
        return Result<ShellContent>::Failure(area.Error());
    }

    auto statusBrush =
        FindShellStyle<ui::StyleBrush>(resources, StrataStyleKeys::StatusBarBackground);
    auto statusPadding = FindShellStyle<Vec4>(resources, StrataStyleKeys::StatusBarPadding);
    if (!statusBrush || !statusPadding) {
        return Result<ShellContent>::Failure(ErrorCode::NotFound);
    }

    auto status = MakeFramedLabel(allocator, makeLabel, resources.texts.Get(ShellText::StatusReady),
                                  NoBrush(), statusPadding.Value(), &content.statusText);
    if (!status) {
        return Result<ShellContent>::Failure(status.Error());
    }

    // 테마를 따르는 바탕이다(테마가 바뀌면 다시 풀린다).
    if (auto styled = status.Value()->SetStyleBrush(statusBrush.Value()); !styled) {
        return Result<ShellContent>::Failure(styled.Error());
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    if (!stack) {
        return Result<ShellContent>::Failure(stack.Error());
    }

    auto added = stack.Value()->TryAddSlot(area.Value(), ui::Fill(1));
    if (added) {
        added = stack.Value()->TryAddSlot(status.Value(), ui::Auto);
    }

    if (!added) {
        return Result<ShellContent>::Failure(added.Error());
    }

    content.area = area.Value();
    content.statusBar = status.Value();
    content.root = stack.Value();
    return Result<ShellContent>::Success(Move(content));
}

Result<void> RegisterShellPanels(PanelRegistry& panels, const PanelLabelFactory& makeLabel,
                                 const ShellResources& resources, ShellOutputLog& log) noexcept {
    auto hintPadding = FindShellStyle<Vec4>(resources, StrataStyleKeys::PanelHintPadding);
    if (!hintPadding) {
        return Result<void>::Failure(hintPadding.Error());
    }

    const ShellTexts& texts = resources.texts;
    // 고리가 없으면 안내 패널이다(STD40 — 조용히 빈 목록을 보이지 않는다).
    if (!log.sink) {
        Log::Warning(LogEditorFramework,
                     "The host gave no log ring; the Output Log panel shows a notice instead");
    }

    PanelDesc descs[] = {
        {.id = LogPanelId,
         .displayName = ShellTextDesc(ShellText::OutputLogName),
         .owner = ShellModuleName,
         .makeContent = log.sink ? OutputLogPanel(log)
                                 : HintPanel(makeLabel, texts.Get(ShellText::OutputLogUnavailable),
                                             hintPadding.Value())},
        {.id = PartsPanelId,
         .displayName = ShellTextDesc(ShellText::ToolPartsName),
         .owner = ShellModuleName,
         .makeContent =
             HintPanel(makeLabel, texts.Get(ShellText::ToolPartsHint), hintPadding.Value())}};
    for (PanelDesc& desc : descs) {
        const StringView id = desc.id;
        if (auto registered = panels.Register(Move(desc)); !registered) {
            Log::Error(LogEditorFramework,
                       "Shell panel '{Panel}' could not be registered ({Error})", id,
                       ErrorCodeName(registered.Error()));
            return registered;
        }
    }

    // 기본 배치다(21.3절 — UE처럼 Output Log는 아래 따로): Tool Parts를 열고 그 아래에 Output Log를
    // 붙인다. 바꾸면 ShellLayoutVersion을 올린다(STD32).
    Result<void> placed = panels.Open(PartsPanelId);
    if (placed) {
        placed = panels.Dock(LogPanelId, PartsPanelId, ui::DockSide::Bottom, ShellLogPanelShare);
    }

    if (!placed) {
        Log::Error(LogEditorFramework, "The default shell panel layout could not be made ({Error})",
                   ErrorCodeName(placed.Error()));
    }

    return placed;
}

Result<SharedPtr<ui::MenuBar>> BuildShellMenu(Allocator& allocator, ui::Application& app,
                                              platform::Window& window, PanelRegistry& panels,
                                              ShellLayout& layout,
                                              const PanelLabelFactory& makeLabel,
                                              const ShellTexts& texts) noexcept {
    const PanelLabelFactory* labels = &makeLabel;
    auto context = SharedPtr<ui::MenuContext>::TryMake(
        allocator, allocator, app,
        // 셸 레이블 factory는 아직 StringView를 받는다(Docs/Design/Localization 9.2b절 LZ2b3 —
        // LZ2c에서 Text). 넘기는 셸 문구는 셸 문맥으로 이미 푼 FromValue라 원문 문맥으로 풀어도
        // 같은 글자다.
        ui::MenuLabelFactory::CreateLambda(
            [labels](const Text& text,
                     const ui::FontStyle& font) noexcept -> Result<SharedPtr<ui::TextLabel>> {
                auto resolved = ResolveText(text, TextContextSnapshot::Source());
                if (!resolved) {
                    Log::Error(LogEditorFramework, "Shell menu text could not be resolved: {Error}",
                               ErrorCodeName(resolved.Error()));
                    return Result<SharedPtr<ui::TextLabel>>::Failure(resolved.Error());
                }

                return labels->Execute(resolved.Value().value.View(), font);
            }));
    if (!context) {
        return Result<SharedPtr<ui::MenuBar>>::Failure(context.Error());
    }

    auto bar = SharedPtr<ui::MenuBar>::TryMake(allocator, allocator, context.Value());
    if (!bar) {
        return bar;
    }

    platform::Window* owner = &window;
    PanelRegistry* registry = &panels;
    ShellLayout* layouts = &layout;
    const ShellTexts* strings = &texts;
    auto added = bar.Value()->AddMenu(
        Text::FromValue(texts.Get(ShellText::MenuFile)),
        ui::MenuFill::CreateLambda([owner,
                                    strings](ui::MenuBuilder& menu) noexcept -> Result<void> {
            menu.AddEntry(Text::FromValue(strings->Get(ShellText::FileExit)),
                          {.execute = Delegate<void()>::CreateLambda(
                               [owner]() noexcept { owner->RequestClose(); }),
                           .toolTip = Text::FromValue(strings->Get(ShellText::FileExitToolTip))},
                          {.key = input::Key::F4, .alt = true});
            return Result<void>::Success();
        }));
    if (added) {
        // Transaction 연결(ST4) 전이라 비활성이다.
        added = bar.Value()->AddMenu(
            Text::FromValue(texts.Get(ShellText::MenuEdit)),
            ui::MenuFill::CreateLambda([strings](ui::MenuBuilder& menu) noexcept -> Result<void> {
                const auto disabled = []() noexcept {
                    return Delegate<bool()>::CreateLambda([]() noexcept { return false; });
                };
                menu.AddEntry(Text::FromValue(strings->Get(ShellText::EditUndo)),
                              {.canExecute = disabled()});
                menu.AddEntry(Text::FromValue(strings->Get(ShellText::EditRedo)),
                              {.canExecute = disabled()});
                return Result<void>::Success();
            }));
    }

    if (added) {
        added = bar.Value()->AddMenu(
            Text::FromValue(texts.Get(ShellText::MenuWindow)),
            ui::MenuFill::CreateLambda([registry, layouts,
                                        strings](ui::MenuBuilder& menu) noexcept -> Result<void> {
                // 패널 목록이다(열려 있으면 체크 표시 — UE Window 메뉴처럼 누르면 열고 앞으로).
                for (usize index = 0; index < registry->Count(); ++index) {
                    const StringView id = registry->IdAt(index);
                    menu.AddEntry(
                        Text::FromValue(registry->DisplayNameAt(index)),
                        {.execute = Delegate<void()>::CreateLambda([registry, id]() noexcept {
                             if (auto opened = registry->Open(id); !opened) {
                                 Log::Warning(LogEditorFramework,
                                              "Panel '{Panel}' could not be opened ({Error})", id,
                                              ErrorCodeName(opened.Error()));
                             }
                         }),
                         .isChecked = Delegate<bool()>::CreateLambda(
                             [registry, id]() noexcept { return registry->IsOpen(id); }),
                         .check = ui::MenuCheckKind::Check});
                }

                // 배치 저장·되돌리기다(20.4절 4 — 실패는 Warning, 실행을 멈추지 않는다).
                menu.AddSeparator();
                menu.AddEntry(
                    Text::FromValue(strings->Get(ShellText::WindowSaveLayout)),
                    {.execute = Delegate<void()>::CreateLambda([layouts]() noexcept {
                         if (auto saved = layouts->Save(); !saved) {
                             Log::Warning(LogEditorFramework,
                                          "The panel layout could not be saved ({Error})",
                                          ErrorCodeName(saved.Error()));
                         }
                     }),
                     .canExecute = Delegate<bool()>::CreateLambda(
                         [layouts]() noexcept { return layouts->CanSave(); }),
                     .toolTip = Text::FromValue(strings->Get(ShellText::WindowSaveLayoutToolTip))});
                menu.AddEntry(Text::FromValue(strings->Get(ShellText::WindowResetLayout)),
                              {.execute = Delegate<void()>::CreateLambda([layouts]() noexcept {
                                   if (auto reset = layouts->Reset(); !reset) {
                                       Log::Warning(LogEditorFramework,
                                                    "The panel layout could not be reset ({Error})",
                                                    ErrorCodeName(reset.Error()));
                                   }
                               }),
                               .canExecute = Delegate<bool()>::CreateLambda(
                                   [layouts]() noexcept { return layouts->HasDefault(); }),
                               .toolTip = Text::FromValue(
                                   strings->Get(ShellText::WindowResetLayoutToolTip))});
                return Result<void>::Success();
            }));
    }

    if (added) {
        added = bar.Value()->AddMenu(
            Text::FromValue(texts.Get(ShellText::MenuHelp)),
            ui::MenuFill::CreateLambda([strings](ui::MenuBuilder& menu) noexcept -> Result<void> {
                menu.AddEntry(Text::FromValue(strings->Get(ShellText::HelpAbout)),
                              {.execute = Delegate<void()>::CreateLambda([]() noexcept {
                                   Log::Info(LogEditorFramework, "Rocks Strata (editor shell)");
                               })});
                return Result<void>::Success();
            }));
    }

    if (added) {
        added = bar.Value()->RegisterAccelerators();
    }

    if (!added) {
        return Result<SharedPtr<ui::MenuBar>>::Failure(added.Error());
    }

    return bar;
}

} // namespace rocks::editor
