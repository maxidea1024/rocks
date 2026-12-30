#include "ChartsPage.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Charts/Histogram.h>

namespace rocks::ui::gallery {

namespace {

// 견본 크기다(Docs/Design/UiToolkit 30.5절).
constexpr usize WaveSamples = 100000;
constexpr usize HistogramSamples = 10000;
constexpr usize HistogramBinCount = 40;
constexpr usize ScatterSamples = 2000;
constexpr usize StepSamples = 24;
constexpr usize SparkSamples = 60;
constexpr double WaveDuration = 10.0;
// 넓은 차트 크기다(한 묶음 갤러리 — 줄이기·병합이 보이게 기본 크기보다 넓다).
constexpr Vec2 WideChartSize{900, 260};
constexpr Vec2 FlameSampleSize{900, 300};
constexpr double TwoPi = 6.283185307179586;
// flame: 트랙마다 프레임 98개 × (2^8 - 1) = 24,990 구간 — 두 트랙 합 약 5만이다. 아래 깊이는 위
// 구간을 둘로 나눈다(자식이 부모 안에 든다).
constexpr usize FlameFramesPerTrack = 98;
constexpr double FlameFrameSeconds = 0.016;
constexpr double FlameFrameGap = 0.0005;
constexpr double FlameChildInset = 0.04;
constexpr double FlameSplitMin = 0.3;
constexpr double FlameSplitRange = 0.3;
// 결정적 의사 난수(LCG)다 — 견본·self-test가 실행마다 같다.
constexpr uint32 RandomSeed = 20261202u;
constexpr uint32 RandomMultiplier = 1664525u;
constexpr uint32 RandomIncrement = 1013904223u;
constexpr double RandomScale = 1.0 / 16777216.0;
// 중심 극한 정규 분포 근사(균등 열두 개 합 - 6)다.
constexpr int NormalTerms = 12;
// 구간 색(ARGB — UE 타이밍 뷰처럼 이름마다 다른 색)이다.
constexpr uint32 FlameColors[ChartsFlameDepth] = {0xFF3A7BD5u, 0xFF5CB85Cu, 0xFFE8A33Du,
                                                  0xFF9B59B6u, 0xFFD9534Fu, 0xFF2BB3A3u,
                                                  0xFFB0B0B0u, 0xFF7F6A4Fu};
constexpr StringView FlameNames[ChartsFlameDepth] = {
    "Frame", "GameThread", "Tick", "Physics", "Animate", "Render", "Visibility", "Draw"};
// 트랙 이름은 보이는 문구다(구간 이름 FlameNames는 잡은 자료라 문자열 그대로).
constexpr TextLiteral TrackNames[ChartsFlameTracks] = {Loc("Gallery.Charts.TrackGame", "Game"),
                                                       Loc("Gallery.Charts.TrackRender", "Render")};

struct Random {
    uint32 state = RandomSeed;

    double Next() noexcept {
        state = state * RandomMultiplier + RandomIncrement;
        return static_cast<double>(state >> 8) * RandomScale;
    }

    double Normal() noexcept {
        double sum = 0;
        for (int i = 0; i < NormalTerms; ++i) {
            sum += Next();
        }

        return sum - NormalTerms * 0.5;
    }
};

Result<void> FillSeries(ChartsData& data, Random& random) noexcept {
    auto filled = data.wave.TryResize(WaveSamples);
    if (filled) {
        filled = data.trend.TryResize(WaveSamples);
    }

    for (usize i = 0; filled && i < WaveSamples; ++i) {
        const double t = WaveDuration * static_cast<double>(i) / static_cast<double>(WaveSamples);
        data.wave[i] = {t, math::Sin(TwoPi * t * 0.5) + (random.Next() - 0.5) * 0.4};
        data.trend[i] = {t, 0.5 + 0.3 * math::Sin(TwoPi * t * 0.1)};
    }

    if (filled) {
        filled = data.scatter.TryResize(ScatterSamples);
    }

    for (usize i = 0; filled && i < ScatterSamples; ++i) {
        const double x = static_cast<double>(i) / static_cast<double>(ScatterSamples) * 100.0;
        data.scatter[i] = {x, x * 0.5 + random.Normal() * 8.0};
    }

    if (filled) {
        filled = data.steps.TryResize(StepSamples);
    }

    for (usize i = 0; filled && i < StepSamples; ++i) {
        data.steps[i] = {static_cast<double>(i), math::Floor(random.Next() * 5.0)};
    }

    for (Array<ChartPoint>& spark : data.sparks) {
        if (filled) {
            filled = spark.TryResize(SparkSamples);
        }

        double value = 50;
        for (usize i = 0; filled && i < SparkSamples; ++i) {
            value += (random.Next() - 0.5) * 10.0;
            spark[i] = {static_cast<double>(i), value};
        }
    }

    return filled;
}

Result<void> FillHistogram(ChartsData& data, Random& random) noexcept {
    Array<double> samples(data.histogram.GetAllocator());
    auto filled = samples.TryResize(HistogramSamples);
    for (usize i = 0; filled && i < HistogramSamples; ++i) {
        samples[i] = random.Normal();
    }

    if (!filled) {
        return filled;
    }

    auto made = BuildHistogram(samples.View(), {.count = HistogramBinCount}, data.histogram);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    data.binWidth = made.Value().binWidth;
    return Result<void>::Success();
}

// 깊이 0은 프레임, 깊이 d는 깊이 d - 1 구간마다 둘(나눔 점은 난수)이다.
Result<void> FillFlame(ChartsData& data, Random& random) noexcept {
    for (usize track = 0; track < ChartsFlameTracks; ++track) {
        for (usize depth = 0; depth < ChartsFlameDepth; ++depth) {
            Array<FlameEvent>& events = data.events[track * ChartsFlameDepth + depth];
            const auto name = static_cast<uint32>(depth);
            if (depth == 0) {
                auto reserved = events.TryReserve(FlameFramesPerTrack);
                if (!reserved) {
                    return reserved;
                }

                double t = static_cast<double>(track) * FlameFrameGap;
                for (usize i = 0; i < FlameFramesPerTrack; ++i) {
                    const double length = FlameFrameSeconds * (0.7 + random.Next() * 0.3);
                    (void)events.TryPushBack({t, t + length, FlameColors[depth], name});
                    t += FlameFrameSeconds + FlameFrameGap;
                }

                continue;
            }

            const Array<FlameEvent>& parents = data.events[track * ChartsFlameDepth + depth - 1];
            auto reserved = events.TryReserve(parents.Size() * 2);
            if (!reserved) {
                return reserved;
            }

            for (const FlameEvent& parent : parents) {
                const double length = parent.end - parent.start;
                const double inset = length * FlameChildInset;
                const double split =
                    parent.start + length * (FlameSplitMin + random.Next() * FlameSplitRange);
                (void)events.TryPushBack({parent.start + inset, split, FlameColors[depth], name});
                (void)events.TryPushBack(
                    {split + inset, parent.end - inset, FlameColors[depth], name});
            }
        }
    }

    for (const Array<FlameEvent>& events : data.events) {
        auto added = data.spans.TryPushBack(events.View());
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> FillData(ChartsData& data) noexcept {
    Random random;
    auto filled = FillSeries(data, random);
    if (filled) {
        filled = FillHistogram(data, random);
    }

    for (usize i = 0; filled && i < ChartsFlameTracks * ChartsFlameDepth; ++i) {
        filled = data.events.TryPushBack(Array<FlameEvent>(data.histogram.GetAllocator()));
    }

    if (!filled) {
        return filled;
    }

    return FillFlame(data, random);
}

Result<SharedPtr<XYChart>> MakeChart(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                                     const Text& title, ChartAxisKind kind) noexcept {
    auto chart = SharedPtr<XYChart>::TryMake(allocator, allocator, shaper);
    if (!chart) {
        return chart;
    }

    auto ready = chart.Value()->Initialize({.xKind = kind, .title = title.Clone()});
    if (!ready) {
        return Result<SharedPtr<XYChart>>::Failure(ready.Error());
    }

    return chart;
}

Result<usize> AddSeries(XYChart& chart, const Text& name, ChartSeriesKind kind,
                        Span<const ChartPoint> points) noexcept {
    auto index = chart.AddSeries(name, kind);
    if (!index) {
        return index;
    }

    auto set = chart.SetSeriesPoints(index.Value(), points, 1);
    if (!set) {
        return Result<usize>::Failure(set.Error());
    }

    return index;
}

} // namespace

Result<ChartsPage> BuildChartsPage(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    ChartsPage page;
    auto grid = UniquePtr<GalleryGrid>::TryMake(allocator, context, 1u);
    auto data = UniquePtr<ChartsData>::TryMake(allocator, allocator);
    auto status = SharedPtr<ChartsStatus>::TryMake(allocator, context);
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    if (const ErrorCode error = FirstError(grid, data, status, shaper); error != ErrorCode::None) {
        return Result<ChartsPage>::Failure(error);
    }

    page.grid = Move(grid.Value());
    page.data = Move(data.Value());
    page.status = status.Value();
    const SharedPtr<TextShaper> textShaper = shaper.Value();
    ChartsData& samples = *page.data;
    GalleryGrid& rows = *page.grid;
    BuildStatus build;
    auto filled = FillData(samples);
    build.Take(filled, "chart samples");
    auto statusReady = page.status->Initialize();
    build.Take(statusReady, "charts status");

    // 선·영역(10만 점 — 화소 열 줄이기)이다.
    if (build.Ok()) {
        auto chart = MakeChart(allocator, textShaper, Loc("Gallery.Charts.LineArea", "Line & Area"),
                               ChartAxisKind::Time);
        if (build.Take(chart, "line chart")) {
            auto wave = AddSeries(*chart.Value(), Loc("Gallery.Charts.Signal", "Signal"),
                                  ChartSeriesKind::Line, samples.wave.View());
            if (build.Take(wave, "line series")) {
                auto trend = AddSeries(*chart.Value(), Loc("Gallery.Charts.Trend", "Trend"),
                                       ChartSeriesKind::Area, samples.trend.View());
                auto sized = trend ? Sized(context, chart.Value(), WideChartSize)
                                   : Result<SharedPtr<Element>>::Failure(trend.Error());
                if (build.Take(sized, "line chart size")) {
                    page.line = chart.Value();
                    rows.AddRow("Line & Area", "XYChart Line + Area (100,000 samples)",
                                sized.Value());
                }
            }
        }
    }

    // 막대·히스토그램이다.
    if (build.Ok()) {
        auto chart = MakeChart(allocator, textShaper, Loc("Gallery.Charts.Histogram", "Histogram"),
                               ChartAxisKind::Value);
        if (build.Take(chart, "histogram")) {
            auto bars = AddSeries(*chart.Value(), Loc("Gallery.Charts.Count", "Count"),
                                  ChartSeriesKind::Bars, samples.histogram.View());
            if (build.Take(bars, "histogram series")) {
                chart.Value()->Series(bars.Value())->barWidth = samples.binWidth;
                chart.Value()->Refresh();
                page.bars = chart.Value();
                rows.AddRow("Bars & Histogram", "BuildHistogram (10,000 normal samples, 40 bins)",
                            chart.Value());
            }
        }
    }

    // 산점·계단이다.
    if (build.Ok()) {
        auto scatter = MakeChart(allocator, textShaper, Loc("Gallery.Charts.Scatter", "Scatter"),
                                 ChartAxisKind::Value);
        auto steps = MakeChart(allocator, textShaper, Loc("Gallery.Charts.Steps", "Steps"),
                               ChartAxisKind::Value);
        if (build.Take(scatter, "scatter") && build.Take(steps, "steps")) {
            auto points = AddSeries(*scatter.Value(), Loc("Gallery.Charts.Samples", "Samples"),
                                    ChartSeriesKind::Points, samples.scatter.View());
            auto stair = AddSeries(*steps.Value(), Loc("Gallery.Charts.State", "State"),
                                   ChartSeriesKind::Steps, samples.steps.View());
            if (build.Take(points, "scatter series") && build.Take(stair, "steps series")) {
                const SharedPtr<Element> widgets[] = {scatter.Value(), steps.Value()};
                rows.AddRow("Scatter & Steps", "XYChart Points (2,000) / Steps", widgets);
            }
        }
    }

    // sparkline 셋이다(가운데는 최소·최대 띠).
    if (build.Ok()) {
        SharedPtr<Element> widgets[ChartsSparkCount];
        for (usize i = 0; i < ChartsSparkCount && build.Ok(); ++i) {
            auto spark = SharedPtr<Sparkline>::TryMake(allocator, allocator);
            if (build.Take(spark, "sparkline")) {
                auto set = spark.Value()->SetPoints(samples.sparks[i].View(), 1);
                if (build.Take(set, "sparkline points")) {
                    spark.Value()->SetShowRange(i == 1);
                    widgets[i] = spark.Value();
                }
            }
        }

        if (build.Ok()) {
            rows.AddRow("Sparklines", "Sparkline (last value dot, range band)", widgets);
        }
    }

    // flame chart다(트랙 둘 — 깊이 8, 구간 약 5만 개).
    if (build.Ok()) {
        auto flame = SharedPtr<FlameChart>::TryMake(allocator, allocator, textShaper, Platform{});
        if (build.Take(flame, "flame chart")) {
            auto ready =
                flame.Value()->Initialize({.title = Loc("Gallery.Charts.Frames", "Frames")});
            if (ready) {
                ready = flame.Value()->SetNames(FlameNames);
            }

            for (usize track = 0; ready && track < ChartsFlameTracks; ++track) {
                auto added = flame.Value()->AddTrack(TrackNames[track]);
                if (!added) {
                    ready = Result<void>::Failure(added.Error());
                    break;
                }

                ready = flame.Value()->SetTrack(
                    added.Value(),
                    samples.spans.View().Slice(track * ChartsFlameDepth, ChartsFlameDepth), 1);
            }

            if (build.Take(ready, "flame tracks")) {
                // 고름·범위 결과를 상태 글자로 보인다. 차트가 콜백을 가지므로 차트 자신은 맨
                // 포인터다.
                FlameChart* chart = flame.Value().Get();
                flame.Value()->SetOnSelected(FlameChart::SelectedHandler::CreateLambda(
                    [status = page.status, chart](const FlameSelection& selection) noexcept {
                        if (const FlameEvent* event = chart->Event(selection)) {
                            status->Report("Selected ", chart->EventName(*event));
                        }
                    }));
                flame.Value()->SetOnRangeSelected(FlameChart::RangeHandler::CreateLambda(
                    [status = page.status](double start, double end) noexcept {
                        status->ReportRange(start, end);
                    }));
                auto sized = Sized(context, flame.Value(), FlameSampleSize);
                if (build.Take(sized, "flame chart size")) {
                    page.flame = flame.Value();
                    rows.AddRow("Flame Chart", "FlameChart (2 tracks, depth 8, ~50,000 events)",
                                sized.Value());
                }
            }
        }
    }

    if (build.Ok()) {
        rows.AddRow("Status", "last selection or range", page.status->Label());
    }

    if (!build.Ok()) {
        return Result<ChartsPage>::Failure(build.Error());
    }

    auto root = rows.Finish();
    if (!root) {
        return Result<ChartsPage>::Failure(root.Error());
    }

    page.root = root.Value();
    return Result<ChartsPage>::Success(Move(page));
}

} // namespace rocks::ui::gallery
