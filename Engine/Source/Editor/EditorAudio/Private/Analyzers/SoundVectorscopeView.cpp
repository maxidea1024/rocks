#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundVectorscopeView.h"

#include "SoundAnalyzers.h"

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <UiCore/PaintList.h>

namespace rocks::editor {

namespace {

constexpr float CurveThickness = 1.0f;
// 한 번에 잇는 점 수다. 더 많으면 끊어 그린다.
constexpr uint32 PointsPerLine = 512;

} // namespace

SoundVectorscopeView::SoundVectorscopeView(
    Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
    const SharedPtr<const SoundAnalyzers>& analyzers) noexcept
    : SoundAnalyzerView(
          allocator, shaper, analyzers,
          Loc("SoundAnalyzers.VectorscopeName", "Left channel against the right channel")) {
}

Result<void> SoundVectorscopeView::Initialize() noexcept {
    auto added = AddMark(MarkSide::Left, 0.5f, Text(Loc("SoundAnalyzers.RightChannel", "R")));
    return added ? AddMark(MarkSide::Bottom, 0.5f, Text(Loc("SoundAnalyzers.LeftChannel", "L")))
                 : Result<void>::Failure(added.Error());
}

Result<void> SoundVectorscopeView::PaintPlot(ui::PaintList& list, const ui::Geometry& plot,
                                             int32 layer) const noexcept {
    const SoundOscilloscope& scope = Analyzers().Vectorscope();
    const uint32 frames = scope.WindowFrames();
    if (scope.Channels() == 0 || frames < 2) {
        return Result<void>::Success();
    }

    // 가로와 세로가 같은 배율이어야 기울기가 위상을 말한다.
    const Vec2 center = plot.size * 0.5f;
    const float radius = math::Min(center.x, center.y);
    const uint32 right = scope.Channels() > 1 ? 1 : 0;
    Vec2 points[PointsPerLine];
    for (uint32 begin = 0; begin + 1 < frames; begin += PointsPerLine - 1) {
        const uint32 count = math::Min(frames - begin, PointsPerLine);
        for (uint32 at = 0; at < count; ++at) {
            const float x = math::Clamp(scope.Sample(0, begin + at), -1.0f, 1.0f);
            const float y = math::Clamp(scope.Sample(right, begin + at), -1.0f, 1.0f);
            points[at] = {center.x + x * radius, center.y - y * radius};
        }

        if (auto added = list.TryAddLines(plot, Span<const Vec2>(points, count),
                                          {.color = list.Theme().Get(ui::ThemeSlot::AccentGreen),
                                           .thickness = CurveThickness},
                                          layer);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
