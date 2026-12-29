#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundAnalyzersPanel.h"

#include "../EditorAudioLog.h"
#include "SoundAnalyzers.h"
#include "SoundMeterView.h"
#include "SoundOscilloscopeView.h"
#include "SoundSpectrogramView.h"
#include "SoundSpectrumView.h"
#include "SoundVectorscopeView.h"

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
constexpr TextLiteral LoudnessText = Loc("SoundAnalyzers.Loudness", "Loudness");
constexpr TextLiteral OscilloscopeText = Loc("SoundAnalyzers.Oscilloscope", "Oscilloscope");
constexpr TextLiteral VectorscopeText = Loc("SoundAnalyzers.Vectorscope", "Vectorscope");
constexpr TextLiteral SpectrumText = Loc("SoundAnalyzers.Spectrum", "Spectrum");
constexpr TextLiteral SpectrogramText = Loc("SoundAnalyzers.Spectrogram", "Spectrogram");
constexpr TextLiteral NoneText = Loc("SoundAnalyzers.NoneShown", "No analyzers are shown");
constexpr float SectionGap = 4.0f;
constexpr float SectionMinHeight = 60.0f;
constexpr float MeterShare = 1.2f;
constexpr float DefaultShare = 1.0f;

bool ShowsSection(const SoundGraphEditorUserSettings& settings, SoundAnalyzerKind kind) noexcept {
    switch (kind) {
    case SoundAnalyzerKind::Meter:
        return settings.showMeter;
    case SoundAnalyzerKind::Loudness:
        return settings.showLoudness;
    case SoundAnalyzerKind::Oscilloscope:
        return settings.showOscilloscope;
    case SoundAnalyzerKind::Vectorscope:
        return settings.showVectorscope;
    case SoundAnalyzerKind::Spectrum:
        return settings.showSpectrum;
    case SoundAnalyzerKind::Spectrogram:
        return settings.showSpectrogram;
    }

    return false;
}

void Show(ui::Element& element, bool shown) noexcept {
    const ui::Visibility visibility = shown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    if (element.GetVisibility() != visibility) {
        element.SetVisibility(visibility);
    }
}

} // namespace

SoundAnalyzersPanel::SoundAnalyzersPanel(Allocator& allocator) noexcept
    : allocator_(allocator), loudness_(allocator) {
}

SoundAnalyzersPanel::~SoundAnalyzersPanel() noexcept {
    Release();
}

Result<void> SoundAnalyzersPanel::Initialize(const SharedPtr<ui::TextShaper>& shaper,
                                             const SharedPtr<SoundAnalyzers>& analyzers,
                                             ui::UiRenderer* renderer) noexcept {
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
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto meter = SharedPtr<SoundMeterView>::TryMake(allocator_, allocator_, shaper, read);
    auto scope = SharedPtr<SoundOscilloscopeView>::TryMake(allocator_, allocator_, shaper, read);
    auto vector = SharedPtr<SoundVectorscopeView>::TryMake(allocator_, allocator_, shaper, read);
    auto spectrum = SharedPtr<SoundSpectrumView>::TryMake(allocator_, allocator_, shaper, read);
    auto spectrogram =
        SharedPtr<SoundSpectrogramView>::TryMake(allocator_, allocator_, shaper, read);
    if (!root || !splitter || !meter || !scope || !vector || !spectrum || !spectrogram) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto none = ui::MakePlainLabel(allocator_, shaper, Text(NoneText), ui::NormalFontSize);
    if (!none) {
        return Result<void>::Failure(none.Error());
    }

    splitter_ = Move(splitter.Value());
    splitter_->SetOrientation(ui::StackDirection::Vertical);
    auto ready = meter.Value()->Initialize();
    if (ready) {
        ready = loudness_.Initialize(shaper, analyzers);
    }

    if (ready) {
        ready = scope.Value()->Initialize();
    }

    if (ready) {
        ready = vector.Value()->Initialize();
    }

    if (ready) {
        ready = spectrum.Value()->Initialize();
    }

    if (ready) {
        ready = spectrogram.Value()->Initialize(renderer);
    }

    if (ready) {
        ready = AddSection(SoundAnalyzerKind::Meter, MeterText, MeterShare, meter.Value());
    }

    if (ready) {
        ready =
            AddSection(SoundAnalyzerKind::Loudness, LoudnessText, DefaultShare, loudness_.Root());
    }

    if (ready) {
        ready = AddSection(SoundAnalyzerKind::Oscilloscope, OscilloscopeText, DefaultShare,
                           scope.Value());
    }

    if (ready) {
        ready = AddSection(SoundAnalyzerKind::Vectorscope, VectorscopeText, DefaultShare,
                           vector.Value());
    }

    if (ready) {
        ready =
            AddSection(SoundAnalyzerKind::Spectrum, SpectrumText, DefaultShare, spectrum.Value());
    }

    if (ready) {
        ready = AddSection(SoundAnalyzerKind::Spectrogram, SpectrogramText, DefaultShare,
                           spectrogram.Value());
    }

    if (ready) {
        ready = root.Value()->TryAddSlot(none.Value(), {.before = SectionGap,
                                                        .after = SectionGap,
                                                        .crossBefore = SectionGap,
                                                        .crossAfter = SectionGap});
    }

    if (ready) {
        ready = root.Value()->TryAddSlot(splitter_, {.rule = ui::StackSizeRule::Fill});
    }

    if (!ready) {
        return ready;
    }

    none_ = Move(none.Value());
    meter_ = Move(meter.Value());
    oscilloscope_ = Move(scope.Value());
    vectorscope_ = Move(vector.Value());
    spectrum_ = Move(spectrum.Value());
    spectrogram_ = Move(spectrogram.Value());
    root_ = Move(root.Value());
    return Result<void>::Success();
}

void SoundAnalyzersPanel::Release() noexcept {
    if (spectrogram_) {
        spectrogram_->Release();
    }

    root_.Reset();
}

Result<void> SoundAnalyzersPanel::AddSection(SoundAnalyzerKind kind, TextLiteral name, float share,
                                             const SharedPtr<ui::Element>& view) noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto title = ui::MakePlainLabel(allocator_, shaper_, Text(name), ui::NormalFontSize);
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    // 칸은 내용보다 낮을 수 있다. 넘친 글이 다음 칸에 겹치지 않게 한다.
    stack.Value()->SetClipToBounds(true);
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
        added = splitter_->AddSlot(stack.Value(), {.value = share, .minSize = SectionMinHeight});
    }

    if (added) {
        sections_[static_cast<usize>(kind)] = stack.Value();
    }

    return added;
}

bool SoundAnalyzersPanel::IsShown(SoundAnalyzerKind kind) const noexcept {
    const SharedPtr<ui::Element>& section = sections_[static_cast<usize>(kind)];
    return section && section->GetVisibility() == ui::Visibility::Visible;
}

void SoundAnalyzersPanel::Update(const SoundGraphEditorUserSettings& settings) noexcept {
    if (!root_) {
        return;
    }

    bool any = false;
    for (usize index = 0; index < SoundAnalyzerKindCount; ++index) {
        const bool shown = ShowsSection(settings, static_cast<SoundAnalyzerKind>(index));
        Show(*sections_[index], shown);
        any = any || shown;
    }

    Show(*none_, !any);
    const float windowMs = analyzers_->Oscilloscope().Settings().windowMs;
    analyzers_->SetScopeSettings({.windowMs = settings.scopeWindowMs,
                                  .trigger = settings.scopeTrigger,
                                  .threshold = settings.scopeThreshold});
    analyzers_->SetAnalyzesSpectrum(settings.showSpectrum || settings.showSpectrogram);
    if (windowMs != analyzers_->Oscilloscope().Settings().windowMs) {
        if (auto shown = oscilloscope_->ShowWindowLength(); !shown) {
            Log::Warning(LogEditorAudio,
                         "The time shown by the oscilloscope could not be written ({Error})",
                         ErrorCodeName(shown.Error()));
        }
    }

    meter_->Refresh();
    loudness_.Update(settings.loudnessTarget, settings.truePeakLimit);
    oscilloscope_->Refresh();
    vectorscope_->Refresh();
    spectrum_->Refresh();
    // 보이지 않는 그림은 올리지 않는다. 다시 보이면 그때 이력을 올린다.
    if (settings.showSpectrogram) {
        spectrogram_->Upload();
        spectrogram_->Refresh();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
