#include "TextureEditorCommands.h"

#include "TextureEditorPreferences.h"
#include "TexturePreviewPanel.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <EditorTexture/TextureEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>

// 텍스처 편집기 명령이다(Docs/Design/TextureEditor.ko.md 3장 2·3).
namespace rocks::editor {

namespace {

constexpr TextLiteral TextureCommandCategory =
    Loc("TextureEditor.Commands.Category", "Texture Editor");

// 명령 정의 한 줄이다.
struct TextureCommandRow {
    Guid id;
    TextLiteral label;
    TextLiteral description;
    ui::CommandChords chords{};
};

constexpr TextureCommandRow TextureCommandRows[] = {
    {TextureScaleToFitCommand,
     Loc("TextureEditor.Commands.ScaleToFit", "Scale To Fit"),
     Loc("TextureEditor.Commands.ScaleToFitToolTip",
         "Shrinks the texture until all of it is visible"),
     {.primary = {.key = input::Key::F},
      .secondary = {.key = input::Key::Digit0, .control = true}}},
    {TextureScaleToFillCommand, Loc("TextureEditor.Commands.ScaleToFill", "Scale To Fill"),
     Loc("TextureEditor.Commands.ScaleToFillToolTip", "Scales the texture to fill the viewport")},
    {TextureActualSizeCommand,
     Loc("TextureEditor.Commands.ActualSize", "Scale To 100%"),
     Loc("TextureEditor.Commands.ActualSizeToolTip", "Shows one texel on each screen pixel"),
     {.primary = {.key = input::Key::Digit1, .control = true}, .secondary = {}}},
    {TextureZoomInCommand,
     Loc("TextureEditor.Commands.ZoomIn", "Zoom In"),
     Loc("TextureEditor.Commands.ZoomInToolTip", "Magnifies the texture"),
     {.primary = {.key = input::Key::Equals, .control = true},
      .secondary = {.key = input::Key::NumpadAdd, .control = true}}},
    {TextureZoomOutCommand,
     Loc("TextureEditor.Commands.ZoomOut", "Zoom Out"),
     Loc("TextureEditor.Commands.ZoomOutToolTip", "Shrinks the texture"),
     {.primary = {.key = input::Key::Minus, .control = true},
      .secondary = {.key = input::Key::NumpadSubtract, .control = true}}},
    {TextureRedChannelCommand, Loc("TextureEditor.Commands.Red", "Red Channel"),
     Loc("TextureEditor.Commands.RedToolTip", "Shows or hides the red channel")},
    {TextureGreenChannelCommand, Loc("TextureEditor.Commands.Green", "Green Channel"),
     Loc("TextureEditor.Commands.GreenToolTip", "Shows or hides the green channel")},
    {TextureBlueChannelCommand, Loc("TextureEditor.Commands.Blue", "Blue Channel"),
     Loc("TextureEditor.Commands.BlueToolTip", "Shows or hides the blue channel")},
    {TextureAlphaChannelCommand, Loc("TextureEditor.Commands.Alpha", "Alpha Channel"),
     Loc("TextureEditor.Commands.AlphaToolTip", "Shows or hides the alpha channel")},
    {TextureDesaturateCommand, Loc("TextureEditor.Commands.Desaturate", "Desaturation"),
     Loc("TextureEditor.Commands.DesaturateToolTip", "Shows the texture in shades of gray")},
    {TextureFixedMipCommand, Loc("TextureEditor.Commands.FixedMip", "Mip Level"),
     Loc("TextureEditor.Commands.FixedMipToolTip",
         "Shows one mip level. Otherwise the mip level follows the zoom")},
    {TextureNextMipCommand,
     Loc("TextureEditor.Commands.NextMip", "Next Mip Level"),
     Loc("TextureEditor.Commands.NextMipToolTip", "Shows the next smaller mip level"),
     {.primary = {.key = input::Key::PageDown}, .secondary = {}}},
    {TexturePreviousMipCommand,
     Loc("TextureEditor.Commands.PreviousMip", "Previous Mip Level"),
     Loc("TextureEditor.Commands.PreviousMipToolTip", "Shows the next larger mip level"),
     {.primary = {.key = input::Key::PageUp}, .secondary = {}}},
    {TextureSolidBackgroundCommand, Loc("TextureEditor.Commands.SolidBackground", "Solid Color"),
     Loc("TextureEditor.Commands.SolidBackgroundToolTip",
         "Draws a single color behind the texture")},
    {TextureCheckeredBackgroundCommand,
     Loc("TextureEditor.Commands.CheckeredBackground", "Checkered"),
     Loc("TextureEditor.Commands.CheckeredBackgroundToolTip",
         "Draws a checkered pattern behind the texture")},
    {TextureCheckeredFillBackgroundCommand,
     Loc("TextureEditor.Commands.CheckeredFillBackground", "Checkered (Fill)"),
     Loc("TextureEditor.Commands.CheckeredFillBackgroundToolTip",
         "Draws a checkered pattern over the whole viewport")},
    {TextureDrawBorderCommand, Loc("TextureEditor.Commands.DrawBorder", "Draw Border"),
     Loc("TextureEditor.Commands.DrawBorderToolTip", "Draws a line around the texture")},
    {TextureDefaultSamplingCommand,
     Loc("TextureEditor.Commands.DefaultSampling", "Default Sampling"),
     Loc("TextureEditor.Commands.DefaultSamplingToolTip",
         "Blends neighboring texels when the texture is magnified")},
    {TextureNearestSamplingCommand,
     Loc("TextureEditor.Commands.NearestSampling", "Nearest-Point Sampling"),
     Loc("TextureEditor.Commands.NearestSamplingToolTip",
         "Shows each texel as a square when the texture is magnified")},
    {TextureReimportCommand, Loc("TextureEditor.Commands.Reimport", "Reimport"),
     Loc("TextureEditor.Commands.ReimportToolTip", "Reimports the texture from file")},
    {TextureSettingsCommand, Loc("TextureEditor.Commands.Settings", "Advanced Settings..."),
     Loc("TextureEditor.Commands.SettingsToolTip",
         "Opens the advanced settings for the texture editor")},
};

static_assert(sizeof(TextureCommandRows) / sizeof(TextureCommandRows[0]) ==
              TextureEditorCommandCount);

// Zoom In·Out 한 번의 단계 수다(1.41배 — 휠 한 칸은 1.09배다).
constexpr int32 TextureCommandZoomSteps = TextureZoomStepsPerOctave / 2;

using PanelRef = WeakPtr<TexturePreviewPanel>;

// 보기를 바꿀 수 있는 화면이다(창이 없어졌거나 놓였으면 null).
SharedPtr<TexturePreviewPanel> LiveTexturePanel(const PanelRef& panel) noexcept {
    SharedPtr<TexturePreviewPanel> live = panel.Lock();
    return live && !live->IsReleased() ? live : SharedPtr<TexturePreviewPanel>{};
}

// 켜진 동안만 부르는 명령을 짓는다. run은 화면을 움직이고, checked는 체크 상태를 답한다.
template <class Run>
ui::CommandAction TexturePanelAction(const PanelRef& panel, Run run) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([panel, run]() noexcept {
                if (const SharedPtr<TexturePreviewPanel> live = LiveTexturePanel(panel)) {
                    run(*live);
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda(
                [panel]() noexcept { return static_cast<bool>(LiveTexturePanel(panel)); })};
}

template <class Run, class Checked>
ui::CommandAction TexturePanelToggle(const PanelRef& panel, Run run, Checked checked) noexcept {
    ui::CommandAction action = TexturePanelAction(panel, run);
    action.isChecked = Delegate<bool()>::CreateLambda([panel, checked]() noexcept {
        const SharedPtr<TexturePreviewPanel> live = LiveTexturePanel(panel);
        return live && checked(*live);
    });
    return action;
}

// 텍스처가 준비된 동안만 켜지는 명령이다(mip은 준비된 텍스처에만 있다).
template <class Run>
ui::CommandAction TextureReadyAction(const PanelRef& panel, Run run) noexcept {
    ui::CommandAction action = TexturePanelAction(panel, run);
    action.canExecute = Delegate<bool()>::CreateLambda([panel]() noexcept {
        const SharedPtr<TexturePreviewPanel> live = LiveTexturePanel(panel);
        return live && live->Info() != nullptr;
    });
    return action;
}

ui::CommandAction TextureFitAction(const PanelRef& panel, TextureEditorPreferences* preferences,
                                   TextureViewFit fit) noexcept {
    return TexturePanelToggle(
        panel,
        [preferences, fit](TexturePreviewPanel& shown) noexcept {
            shown.SetFit(fit);
            // 저장하지 못한 까닭은 preferences가 남긴다 — 이 창의 맞춤은 바뀌었다.
            (void)preferences->SetFit(fit);
        },
        [fit](const TexturePreviewPanel& shown) noexcept { return shown.Layout().Fit() == fit; });
}

ui::CommandAction TextureChannelAction(const PanelRef& panel,
                                       render::TextureInspectorChannel channel) noexcept {
    ui::CommandAction action = TexturePanelToggle(
        panel,
        [channel](TexturePreviewPanel& shown) noexcept { shown.PressChannel(channel, false); },
        [channel](const TexturePreviewPanel& shown) noexcept {
            return (shown.State().channels & static_cast<uint32>(channel)) != 0;
        });
    action.canExecute = Delegate<bool()>::CreateLambda([panel]() noexcept {
        const SharedPtr<TexturePreviewPanel> live = LiveTexturePanel(panel);
        return live && live->UsesChannels();
    });
    return action;
}

// 사용자 설정을 바꾸는 명령이다. 바꾼 창은 바로 다시 그리고 다른 창은 다음 확인 때 따른다.
template <class Run, class Checked>
ui::CommandAction TextureSettingAction(const PanelRef& panel, TextureEditorPreferences* preferences,
                                       Run run, Checked checked) noexcept {
    return TexturePanelToggle(
        panel,
        [preferences, run](TexturePreviewPanel& shown) noexcept {
            (void)run(*preferences);
            shown.Refresh();
        },
        [preferences, checked](const TexturePreviewPanel&) noexcept {
            return checked(preferences->Values());
        });
}

ui::CommandAction TextureBackgroundAction(const PanelRef& panel,
                                          TextureEditorPreferences* preferences,
                                          TextureViewBackground background) noexcept {
    return TextureSettingAction(
        panel, preferences,
        [background](TextureEditorPreferences& stored) noexcept {
            return stored.SetBackground(background);
        },
        [background](const TextureEditorSettings& values) noexcept {
            return values.background == background;
        });
}

ui::CommandAction TextureSamplingAction(const PanelRef& panel,
                                        TextureEditorPreferences* preferences,
                                        TextureViewSampling sampling) noexcept {
    return TextureSettingAction(
        panel, preferences,
        [sampling](TextureEditorPreferences& stored) noexcept {
            return stored.SetSampling(sampling);
        },
        [sampling](const TextureEditorSettings& values) noexcept {
            return values.sampling == sampling;
        });
}

ui::CommandAction TextureReimportAction(const PanelRef& panel,
                                        AssetWindowReimport* reimport) noexcept {
    return {.execute = Delegate<void()>::CreateLambda([panel, reimport]() noexcept {
                if (reimport != nullptr && LiveTexturePanel(panel)) {
                    // 시작한 뒤의 실패는 창이 알린다. 시작하지 못하는 까닭은 canExecute가 막는다.
                    (void)reimport->Request(AssetReimportMode::Recorded);
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([panel, reimport]() noexcept {
                return reimport != nullptr && LiveTexturePanel(panel) && reimport->CanReimport();
            })};
}

ui::CommandAction TextureSettingsAction(const PanelRef& panel,
                                        const TextureEditorCommandServices& services) noexcept {
    const TextureSettingsOpener* open = services.openSettings;
    config::ConfigContext* settings = services.settings;
    return {.execute = Delegate<void()>::CreateLambda([panel, open, settings]() noexcept {
                if (open != nullptr && settings != nullptr && LiveTexturePanel(panel)) {
                    open->ExecuteIfBound(*settings);
                }
            }),
            .canExecute = Delegate<bool()>::CreateLambda([panel, open, settings]() noexcept {
                return open != nullptr && open->IsBound() && settings != nullptr &&
                       LiveTexturePanel(panel);
            })};
}

} // namespace

Result<void> DefineTextureEditorCommands(ui::CommandSet& set) noexcept {
    for (const TextureCommandRow& row : TextureCommandRows) {
        if (set.Find(row.id) != nullptr) {
            continue;
        }

        if (auto added = set.Add(row.id, Text(row.label), Text(row.description), row.chords,
                                 Text(TextureCommandCategory));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::CommandList>> MakeTextureEditorCommandList(
    Allocator& allocator, const SharedPtr<ui::CommandSet>& set, const ui::BindingManager& bindings,
    const SharedPtr<TexturePreviewPanel>& panel, TextureEditorPreferences& preferences,
    const TextureEditorCommandServices& services) noexcept {
    if (!set || !panel) {
        return Result<SharedPtr<ui::CommandList>>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *set, bindings);
    if (!made) {
        return Result<SharedPtr<ui::CommandList>>::Failure(made.Error());
    }

    ui::CommandList& list = *made.Value();
    const PanelRef weak(panel);
    TextureEditorPreferences* stored = &preferences;
    Result<void> mapped = Result<void>::Success();
    const auto map = [&](Guid id, ui::CommandAction&& action) noexcept {
        if (mapped) {
            mapped = list.Map(id, Move(action));
        }
    };

    // 목록은 셋을 참조로 쥔다 — 첫 명령의 canExecute가 셋을 함께 쥔다.
    ui::CommandAction fit = TextureFitAction(weak, stored, TextureViewFit::ScaleToFit);
    fit.canExecute = Delegate<bool()>::CreateLambda(
        [weak, set]() noexcept { return static_cast<bool>(LiveTexturePanel(weak)); });
    map(TextureScaleToFitCommand, Move(fit));
    map(TextureScaleToFillCommand, TextureFitAction(weak, stored, TextureViewFit::ScaleToFill));
    map(TextureActualSizeCommand, TexturePanelToggle(
                                      weak,
                                      [stored](TexturePreviewPanel& shown) noexcept {
                                          shown.SetZoomStep(0);
                                          (void)stored->SetFit(TextureViewFit::Custom);
                                      },
                                      [](const TexturePreviewPanel& shown) noexcept {
                                          return shown.Layout().Fit() == TextureViewFit::Custom &&
                                                 shown.Layout().ZoomStep() == 0;
                                      }));
    ui::CommandAction zoomIn = TexturePanelAction(
        weak, [](TexturePreviewPanel& shown) noexcept { shown.ZoomBy(TextureCommandZoomSteps); });
    zoomIn.repeat = true;
    map(TextureZoomInCommand, Move(zoomIn));
    ui::CommandAction zoomOut = TexturePanelAction(
        weak, [](TexturePreviewPanel& shown) noexcept { shown.ZoomBy(-TextureCommandZoomSteps); });
    zoomOut.repeat = true;
    map(TextureZoomOutCommand, Move(zoomOut));

    map(TextureRedChannelCommand, TextureChannelAction(weak, render::TextureInspectorChannel::Red));
    map(TextureGreenChannelCommand,
        TextureChannelAction(weak, render::TextureInspectorChannel::Green));
    map(TextureBlueChannelCommand,
        TextureChannelAction(weak, render::TextureInspectorChannel::Blue));
    map(TextureAlphaChannelCommand,
        TextureChannelAction(weak, render::TextureInspectorChannel::Alpha));
    map(TextureDesaturateCommand,
        TexturePanelToggle(
            weak,
            [](TexturePreviewPanel& shown) noexcept {
                shown.SetDesaturated(!shown.State().desaturate);
            },
            [](const TexturePreviewPanel& shown) noexcept { return shown.State().desaturate; }));

    ui::CommandAction fixedMip = TextureReadyAction(weak, [](TexturePreviewPanel& shown) noexcept {
        shown.SetMipFixed(!shown.State().fixedMip);
    });
    fixedMip.isChecked = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<TexturePreviewPanel> live = LiveTexturePanel(weak);
        return live && live->State().fixedMip;
    });
    map(TextureFixedMipCommand, Move(fixedMip));
    map(TextureNextMipCommand,
        TextureReadyAction(weak, [](TexturePreviewPanel& shown) noexcept { shown.StepMip(1); }));
    map(TexturePreviousMipCommand,
        TextureReadyAction(weak, [](TexturePreviewPanel& shown) noexcept { shown.StepMip(-1); }));

    map(TextureSolidBackgroundCommand,
        TextureBackgroundAction(weak, stored, TextureViewBackground::SolidColor));
    map(TextureCheckeredBackgroundCommand,
        TextureBackgroundAction(weak, stored, TextureViewBackground::Checkered));
    map(TextureCheckeredFillBackgroundCommand,
        TextureBackgroundAction(weak, stored, TextureViewBackground::CheckeredFill));
    map(TextureDrawBorderCommand,
        TextureSettingAction(
            weak, stored,
            [](TextureEditorPreferences& values) noexcept {
                return values.SetDrawBorder(!values.Values().drawBorder);
            },
            [](const TextureEditorSettings& values) noexcept { return values.drawBorder; }));
    map(TextureDefaultSamplingCommand,
        TextureSamplingAction(weak, stored, TextureViewSampling::Default));
    map(TextureNearestSamplingCommand,
        TextureSamplingAction(weak, stored, TextureViewSampling::NearestPoint));
    map(TextureReimportCommand, TextureReimportAction(weak, services.reimport));
    map(TextureSettingsCommand, TextureSettingsAction(weak, services));

    return mapped ? Result<SharedPtr<ui::CommandList>>::Success(Move(made.Value()))
                  : Result<SharedPtr<ui::CommandList>>::Failure(mapped.Error());
}

} // namespace rocks::editor
