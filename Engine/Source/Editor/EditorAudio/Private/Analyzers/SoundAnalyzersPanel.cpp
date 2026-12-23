#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundAnalyzersPanel.h"

#include "../EditorAudioLog.h"
#include "SoundAnalyzers.h"
#include "SoundMeterView.h"
#include "SoundOscilloscopeView.h"
#include "SoundSpectrumView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAudio/SoundGraphEditorUserSettings.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MeterText = Loc("SoundAnalyzers.Meter", "Meter");
constexpr TextLiteral OscilloscopeText = Loc("SoundAnalyzers.Oscilloscope", "Oscilloscope");
constexpr TextLiteral SpectrumText = Loc("SoundAnalyzers.Spectrum", "Spectrum");
constexpr TextLiteral NoneText = Loc("SoundAnalyzers.NoneShown", "No analyzers are shown");
constexpr float SectionGap = 4.0f;
constexpr float SectionMinHeight = 60.0f;
constexpr float MeterShare = 1.2f;
constexpr float OscilloscopeShare = 1.0f;
constexpr float SpectrumShare = 1.0f;

void Show(ui::Element& element, bool shown) noexcept {
    const ui::Visibility visibility = shown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    if (element.GetVisibility() != visibility) {
        element.SetVisibility(visibility);
    }
}

} // namespace

SoundAnalyzersPanel::SoundAnalyzersPanel(Allocator& allocator) noexcept : allocator_(allocator) {
}

SoundAnalyzersPanel::~SoundAnalyzersPanel() noexcept = default;

Result<void> SoundAnalyzersPanel::Initialize(const SharedPtr<ui::TextShaper>& shaper,
                                             const SharedPtr<SoundAnalyzers>& analyzers) noexcept {
    if (root_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper || !analyzers) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shaper_ = shaper;
    analyzers_ = analyzers;
    const SharedPtr<const SoundAnalyzers> read = analyzers;
    auto root = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto sections = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto meter = SharedPtr<SoundMeterView>::TryMake(allocator_, allocator_, shaper, read);
    auto scope = SharedPtr<SoundOscilloscopeView>::TryMake(allocator_, allocator_, shaper, read);
    auto spectrum = SharedPtr<SoundSpectrumView>::TryMake(allocator_, allocator_, shaper, read);
    if (!root || !sections || !meter || !scope || !spectrum) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto none = ui::MakePlainLabel(allocator_, shaper, Text(NoneText), ui::NormalFontSize);
    if (!none) {
        return Result<void>::Failure(none.Error());
    }

    sections_ = sections.Value();
    sections_->SetOrientation(ui::StackDirection::Vertical);
    auto ready = meter.Value()->Initialize();
    if (ready) {
        ready = scope.Value()->Initialize();
    }

    if (ready) {
        ready = spectrum.Value()->Initialize();
    }

    if (!ready) {
        return ready;
    }

    auto meterSection = AddSection(MeterText, MeterShare, meter.Value());
    if (!meterSection) {
        return Result<void>::Failure(meterSection.Error());
    }

    auto scopeSection = AddSection(OscilloscopeText, OscilloscopeShare, scope.Value());
    if (!scopeSection) {
        return Result<void>::Failure(scopeSection.Error());
    }

    auto spectrumSection = AddSection(SpectrumText, SpectrumShare, spectrum.Value());
    if (!spectrumSection) {
        return Result<void>::Failure(spectrumSection.Error());
    }

    ready = root.Value()->TryAddSlot(none.Value(), {.before = SectionGap,
                                                    .after = SectionGap,
                                                    .crossBefore = SectionGap,
                                                    .crossAfter = SectionGap});
    if (ready) {
        ready = root.Value()->TryAddSlot(sections_, {.rule = ui::StackSizeRule::Fill});
    }

    if (!ready) {
        return ready;
    }

    none_ = Move(none.Value());
    meter_ = Move(meter.Value());
    oscilloscope_ = Move(scope.Value());
    spectrum_ = Move(spectrum.Value());
    meterSection_ = Move(meterSection.Value());
    oscilloscopeSection_ = Move(scopeSection.Value());
    spectrumSection_ = Move(spectrumSection.Value());
    root_ = Move(root.Value());
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>>
SoundAnalyzersPanel::AddSection(TextLiteral name, float share,
                                const SharedPtr<ui::Element>& view) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Made::Failure(stack.Error());
    }

    auto title = ui::MakePlainLabel(allocator_, shaper_, Text(name), ui::NormalFontSize);
    if (!title) {
        return Made::Failure(title.Error());
    }

    title.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    auto added = stack.Value()->TryAddSlot(title.Value(), {.before = SectionGap,
                                                           .after = SectionGap,
                                                           .crossBefore = SectionGap,
                                                           .crossAfter = SectionGap});
    if (added) {
        added = stack.Value()->TryAddSlot(view, {.rule = ui::StackSizeRule::Fill,
                                                 .after = SectionGap,
                                                 .crossBefore = SectionGap,
                                                 .crossAfter = SectionGap});
    }

    if (added) {
        added = sections_->AddSlot(stack.Value(), {.value = share, .minSize = SectionMinHeight});
    }

    return added ? Made::Success(SharedPtr<ui::Element>(stack.Value()))
                 : Made::Failure(added.Error());
}

void SoundAnalyzersPanel::Update(const SoundGraphEditorUserSettings& settings) noexcept {
    if (!root_) {
        return;
    }

    Show(*meterSection_, settings.showMeter);
    Show(*oscilloscopeSection_, settings.showOscilloscope);
    Show(*spectrumSection_, settings.showSpectrum);
    Show(*none_, !settings.showMeter && !settings.showOscilloscope && !settings.showSpectrum);

    const float windowMs = analyzers_->Oscilloscope().Settings().windowMs;
    analyzers_->SetScopeSettings({.windowMs = settings.scopeWindowMs,
                                  .trigger = settings.scopeTrigger,
                                  .threshold = settings.scopeThreshold});
    analyzers_->SetAnalyzesSpectrum(settings.showSpectrum);
    if (windowMs != analyzers_->Oscilloscope().Settings().windowMs) {
        if (auto shown = oscilloscope_->ShowWindowLength(); !shown) {
            Log::Warning(LogEditorAudio,
                         "The time shown by the oscilloscope could not be written ({Error})",
                         ErrorCodeName(shown.Error()));
        }
    }

    meter_->Refresh();
    oscilloscope_->Refresh();
    spectrum_->Refresh();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
