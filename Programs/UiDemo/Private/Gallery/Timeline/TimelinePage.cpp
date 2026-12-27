#include "TimelinePage.h"

#include "../../DemoLog.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Time/PlayheadOverlay.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::ui::gallery {

namespace {

constexpr float NameColumnWidth = 150;
constexpr float TimeColumnWidth = 750;
constexpr float RulerHeight = 30;
constexpr float CurveHeight = 180;
constexpr float LanesHeight =
    TimelineSampleTracks::LaneHeight * static_cast<float>(TimelineSampleTracks::LaneTotal - 1) +
    TimelineSampleTracks::AnimationLaneHeight;
constexpr Vec4 NamePadding{8, 5, 4, 0};
constexpr Vec4 FormatPadding{0, 8, 0, 0};
constexpr uint32 SampleFrameRate = 30;
constexpr Interval<double> SampleRange{-0.5, 11};
constexpr Interval<double> SamplePlayRange{0, 10};
constexpr Interval<double> SampleSelection{3, 6};
constexpr double SampleTime = 2.4;
constexpr LinearColor HeightColor{0.10f, 0.55f, 0.90f, 1};

struct HeightKey {
    float time;
    float value;
};

constexpr HeightKey HeightKeys[] = {{0.5f, 0}, {2, 40}, {3, 35}, {4.2f, 80}, {6, 20}, {8.5f, 0}};

struct FormatChoice {
    StringView label;
    TimeDisplay display;
};

constexpr FormatChoice FormatChoices[] = {{"Seconds", TimeDisplay::Seconds},
                                          {"Frames", TimeDisplay::Frames},
                                          {"Timecode", TimeDisplay::Timecode}};

Result<void> FillData(TimelineSampleData& data) noexcept {
    for (const HeightKey& key : HeightKeys) {
        auto added = data.heightCurve.TryAddKey(key.time, key.value);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto set = data.heightCurve.TrySetKeyInterp(added.Value(), CurveInterp::Cubic); !set) {
            return set;
        }
    }

    data.heightCurve.AutoSetTangents();
    return data.tracks.Fill();
}

// 왼쪽 이름 칸과 오른쪽 시간 화면으로 된 한 줄이다. 재생 위치 선을 화면 위에 얹는다.
Result<void> AddLine(GalleryContext& context, VerticalStack& lines, const SharedPtr<Element>& names,
                     const SharedPtr<Element>& view, const SharedPtr<TimeScale>& playhead,
                     float height) noexcept {
    Allocator& allocator = context.allocator;
    auto line = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto layers = SharedPtr<Overlay>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(line, layers); error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    auto done = layers.Value()->TryAddChild(view);
    if (done && playhead) {
        auto overlay = SharedPtr<PlayheadOverlay>::TryMake(allocator, allocator);
        done = overlay ? overlay.Value()->Initialize({.scale = playhead})
                       : Result<void>::Failure(overlay.Error());
        if (done) {
            done = layers.Value()->TryAddChild(overlay.Value());
        }
    }

    auto left = Sized(context, names, {NameColumnWidth, height});
    auto right = Sized(context, layers.Value(), {TimeColumnWidth, height});
    if (const ErrorCode error = FirstError(done, left, right); error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    done = line.Value()->TryAddChild(left.Value());
    if (done) {
        done = line.Value()->TryAddChild(right.Value());
    }

    return done ? lines.TryAddChild(line.Value()) : Move(done);
}

// 트랙 이름들이다. 줄 높이가 트랙과 같다.
Result<SharedPtr<Element>> MakeLaneNames(GalleryContext& context) noexcept {
    auto names = SharedPtr<VerticalStack>::TryMake(context.allocator, context.allocator);
    if (!names) {
        return Result<SharedPtr<Element>>::Failure(names.Error());
    }

    for (usize lane = 0; lane < TimelineSampleTracks::LaneTotal; ++lane) {
        auto label = MakeText(context, TimelineSampleTracks::LaneNames[lane], SmallFont);
        auto padded = label ? PadContent(context, label.Value(), NamePadding)
                            : Result<SharedPtr<Element>>::Failure(label.Error());
        auto sized = padded ? Sized(context, padded.Value(),
                                    {NameColumnWidth, TimelineSampleTracks::LaneHeightOf(lane)})
                            : Move(padded);
        auto added = sized ? names.Value()->TryAddChild(sized.Value())
                           : Result<void>::Failure(sized.Error());
        if (!added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return Result<SharedPtr<Element>>::Success(names.Value());
}

Result<SharedPtr<Element>> MakeName(GalleryContext& context, StringView name) noexcept {
    auto label = MakeText(context, name, SmallFont);
    return label ? PadContent(context, label.Value(), NamePadding)
                 : Result<SharedPtr<Element>>::Failure(label.Error());
}

Result<SharedPtr<Element>> MakeFormatButtons(GalleryContext& context,
                                             const SharedPtr<TimeScale>& scale) noexcept {
    auto row = SharedPtr<HorizontalStack>::TryMake(context.allocator, context.allocator);
    if (!row) {
        return Result<SharedPtr<Element>>::Failure(row.Error());
    }

    auto done = row.Value()->SetSpacing(GalleryGrid::WidgetSpacing);
    for (const FormatChoice& choice : FormatChoices) {
        auto button = MakeTextButton(context, choice.label);
        if (!button) {
            return Result<SharedPtr<Element>>::Failure(button.Error());
        }

        button.Value()->SetOnClicked(
            Delegate<void()>::CreateLambda([scale, display = choice.display]() noexcept {
                TimeFormat format = scale->Format();
                format.display = display;
                if (auto set = scale->SetFormat(format); !set) {
                    Log::Warning(LogUiDemo, "The time format could not be changed: {Error}",
                                 ErrorCodeName(set.Error()));
                }
            }));
        if (done) {
            done = row.Value()->TryAddChild(button.Value());
        }
    }

    return done ? PadContent(context, row.Value(), FormatPadding)
                : Result<SharedPtr<Element>>::Failure(done.Error());
}

Result<void> SetUpScale(TimeScale& scale) noexcept {
    auto rate = FrameRate::TryCreate(SampleFrameRate, 1);
    if (!rate) {
        return Result<void>::Failure(rate.Error());
    }

    auto set = scale.SetFormat({TimeDisplay::Seconds, rate.Value()});
    if (set) {
        set = scale.SetRange(SampleRange);
    }

    if (set) {
        set = scale.SetPlayRange(SamplePlayRange);
    }

    if (set) {
        set = scale.SetSelectionRange(SampleSelection);
    }

    scale.SetCurrentTime(SampleTime);
    return set;
}

} // namespace

TimelineSampleData::TimelineSampleData(Allocator& allocator) noexcept
    : tracks(allocator), heightCurve(allocator),
      height(allocator, heightCurve, Loc("Gallery.Timeline.Height", "Height"), HeightColor) {
}

Result<TimelinePage> BuildTimelinePage(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    TimelinePage page;
    auto grid = UniquePtr<GalleryGrid>::TryMake(allocator, context, 1u);
    auto data = UniquePtr<TimelineSampleData>::TryMake(allocator, allocator);
    auto scale = SharedPtr<TimeScale>::TryMake(allocator, allocator);
    auto shaped = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    auto lines = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(grid, data, scale, shaped, lines);
        error != ErrorCode::None) {
        return Result<TimelinePage>::Failure(error);
    }

    page.grid = Move(grid.Value());
    page.data = Move(data.Value());
    page.scale = scale.Value();
    const SharedPtr<TextShaper> shaper = shaped.Value();
    auto ruler = SharedPtr<TimeRuler>::TryMake(allocator, allocator, shaper);
    auto lanes = SharedPtr<TrackLaneView>::TryMake(allocator, allocator, shaper);
    auto curves = SharedPtr<CurveView>::TryMake(allocator, allocator, shaper);
    if (const ErrorCode error = FirstError(ruler, lanes, curves); error != ErrorCode::None) {
        return Result<TimelinePage>::Failure(error);
    }

    page.ruler = ruler.Value();
    page.lanes = lanes.Value();
    page.curves = curves.Value();
    BuildStatus build;
    auto filled = FillData(*page.data);
    auto scaled = SetUpScale(*page.scale);
    auto rulerReady = page.ruler->Initialize({.scale = page.scale});
    auto lanesReady = page.lanes->Initialize({.scale = page.scale, .source = &page.data->tracks});
    auto curvesReady = page.curves->Initialize({});
    build.Take(filled, "timeline samples");
    build.Take(scaled, "time scale");
    build.Take(rulerReady, "time ruler");
    build.Take(lanesReady, "track lanes");
    build.Take(curvesReady, "timeline curves");
    if (build.Ok()) {
        curvesReady = page.curves->SetTimeScale(page.scale);
        build.Take(curvesReady, "timeline curves");
    }

    if (build.Ok()) {
        auto added = page.curves->AddCurve(page.data->height);
        build.Take(added, "timeline curve");
    }

    auto rulerName = MakeName(context, "Time");
    auto laneNames = MakeLaneNames(context);
    auto curveName = MakeName(context, "Height");
    auto formats = MakeFormatButtons(context, page.scale);
    build.Take(rulerName, "timeline names");
    build.Take(laneNames, "timeline names");
    build.Take(curveName, "timeline names");
    build.Take(formats, "time format buttons");
    if (build.Ok()) {
        VerticalStack& stack = *lines.Value();
        auto added = AddLine(context, stack, rulerName.Value(), page.ruler, {}, RulerHeight);
        if (added) {
            added = AddLine(context, stack, laneNames.Value(), page.lanes, page.scale, LanesHeight);
        }

        if (added) {
            added =
                AddLine(context, stack, curveName.Value(), page.curves, page.scale, CurveHeight);
        }

        if (added) {
            added = stack.TryAddChild(formats.Value());
        }

        if (build.Take(added, "timeline")) {
            page.grid->AddRow("Timeline", "TimeRuler + TrackLaneView + CurveView, one TimeScale",
                              lines.Value());
        }
    }

    if (!build.Ok()) {
        return Result<TimelinePage>::Failure(build.Error());
    }

    auto root = page.grid->Finish();
    if (!root) {
        return Result<TimelinePage>::Failure(root.Error());
    }

    page.root = root.Value();
    return Result<TimelinePage>::Success(Move(page));
}

} // namespace rocks::ui::gallery
