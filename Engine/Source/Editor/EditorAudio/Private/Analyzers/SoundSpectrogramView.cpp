#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundSpectrogramView.h"

#include "../EditorAudioLog.h"
#include "SoundAnalyzers.h"
#include "SoundFrequencyScale.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral HistoryText = Loc("SoundAnalyzers.HistoryLength", "{Seconds} s");
constexpr usize BytesPerPixel = 4;
constexpr uint8 Opaque = 255;

} // namespace

SoundSpectrogramView::SoundSpectrogramView(
    Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
    const SharedPtr<const SoundAnalyzers>& analyzers) noexcept
    : SoundAnalyzerView(
          allocator, shaper, analyzers,
          Loc("SoundAnalyzers.SpectrogramName", "Sound level of each frequency over time")),
      pixels_(allocator) {
}

SoundSpectrogramView::~SoundSpectrogramView() noexcept = default;

Result<void> SoundSpectrogramView::Initialize(ui::UiRenderer* renderer) noexcept {
    struct Row {
        float hertz;
        TextLiteral text;
    };

    const Row rows[] = {{100.0f, Loc("SoundAnalyzers.Hertz100", "100 Hz")},
                        {1000.0f, Loc("SoundAnalyzers.Hertz1000", "1 kHz")},
                        {10000.0f, Loc("SoundAnalyzers.Hertz10000", "10 kHz")}};
    for (const Row& row : rows) {
        if (auto added = AddMark(MarkSide::Left, 1.0f - FrequencyPlace(row.hertz), Text(row.text));
            !added) {
            return added;
        }
    }

    renderer_ = renderer;
    return Result<void>::Success();
}

void SoundSpectrogramView::Release() noexcept {
    if (renderer_ != nullptr && texture_ != ui::NoUiTexture) {
        renderer_->ReleaseTexture(texture_);
    }

    texture_ = ui::NoUiTexture;
    renderer_ = nullptr;
    InvalidatePaint();
}

void SoundSpectrogramView::Upload() noexcept {
    const SoundSpectrogram& history = Analyzers().Spectrogram();
    if (renderer_ == nullptr || history.IsEmpty() || uploaded_ == history.Revision()) {
        return;
    }

    uploaded_ = history.Revision();
    Result<void> done = WritePixels();
    if (done && texture_ == ui::NoUiTexture) {
        auto made = renderer_->CreateTexture({.width = SpectrogramColumnCount,
                                              .height = SpectrumBandCount,
                                              .format = ui::UiTextureFormat::Rgba8Srgb,
                                              .usage = ui::UiTextureUsage::Dynamic},
                                             pixels_.View());
        done = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
        texture_ = made ? made.Value() : ui::NoUiTexture;
        InvalidatePaint();
    } else if (done) {
        done = renderer_->UpdateTexture(texture_, pixels_.View());
    }

    if (done && shownSeconds_ != history.Seconds()) {
        shownSeconds_ = history.Seconds();
        constexpr float Tenths = 10.0f;
        done = SetCornerText(
            Text::Format(HistoryText, {{"Seconds", math::Round(shownSeconds_ * Tenths) / Tenths}}));
    }

    if (!done && !failureNoted_) {
        failureNoted_ = true;
        Log::Warning(LogEditorAudio, "The spectrogram could not be drawn ({Error})",
                     ErrorCodeName(done.Error()));
    }
}

Result<void> SoundSpectrogramView::WritePixels() noexcept {
    constexpr usize Bytes =
        static_cast<usize>(SpectrogramColumnCount) * SpectrumBandCount * BytesPerPixel;
    if (pixels_.Size() != Bytes) {
        if (auto sized = pixels_.TryResize(Bytes); !sized) {
            return sized;
        }
    }

    // 크기는 알파에만 쓴다. 색은 그릴 때 테마가 정한다.
    const SoundSpectrogram& history = Analyzers().Spectrogram();
    uint8* pixel = pixels_.Data();
    for (uint32 row = 0; row < SpectrumBandCount; ++row) {
        const uint32 band = SpectrumBandCount - 1 - row;
        for (uint32 column = 0; column < SpectrogramColumnCount; ++column) {
            pixel[0] = Opaque;
            pixel[1] = Opaque;
            pixel[2] = Opaque;
            pixel[3] = history.Level(column, band);
            pixel += BytesPerPixel;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundSpectrogramView::PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                                             int32 layer) const noexcept {
    if (texture_ == ui::NoUiTexture || Analyzers().Spectrogram().IsEmpty()) {
        return Result<void>::Success();
    }

    // 표본율이 낮으면 가장 높은 띠가 눈금 아래에서 끝난다.
    const float height = plot.size.y * FrequencyPlace(Analyzers().Spectrum().TopHz());
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    brush.resource = texture_;
    return list.TryAddBrush(
        plot.MakeChild({plot.size.x, height}, {1, 0, 0, 1, 0, plot.size.y - height}, {}, {}), brush,
        list.Theme().Get(ui::ThemeSlot::White), layer);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
