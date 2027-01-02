#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantPreview.h"

#include "PlantPreviewDrawing.h"

#include "../PlantGraphEditorLog.h"
#include "../Session/PlantGraphSession.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Localization/Loc.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <RenderData/RenderSimpleElements.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral NothingText =
    Loc("PlantGraphEditor.Preview.Nothing", "Select a node that makes a plant.");
constexpr TextLiteral FailedText = Loc("PlantGraphEditor.Preview.Failed",
                                       "The graph could not be computed. See the marked nodes.");
constexpr TextLiteral SceneFailedText =
    Loc("PlantGraphEditor.Preview.SceneFailed",
        "The preview could not be made. See the Output Log for details.");
constexpr TextLiteral ComputingText = Loc("PlantGraphEditor.Preview.Computing", "Computing...");
constexpr TextLiteral LoadingText = Loc("PlantGraphEditor.Preview.Loading", "Loading meshes...");
constexpr TextLiteral LastResultText =
    Loc("PlantGraphEditor.Preview.LastResult", "Showing the last result");
constexpr TextLiteral StoppedText =
    Loc("PlantGraphEditor.Preview.Stopped", "Stopped. Regenerate to continue.");
constexpr TextLiteral TooLargeText =
    Loc("PlantGraphEditor.Preview.TooLarge", "The trunk has too many vertices to preview.");
constexpr TextLiteral CountsText =
    Loc("PlantGraphEditor.Preview.Counts",
        "{Points} points, {Branches} branches, {Bones} bones, {Leaves} leaves, {Triangles} trunk "
        "triangles, {Seconds} s");
constexpr TextLiteral SizedCountsText =
    Loc("PlantGraphEditor.Preview.SizedCounts", "{Height} m tall, {Width} m wide. {Counts}");
constexpr TextLiteral RulerText =
    Loc("PlantGraphEditor.Preview.RulerStep", "Ruler marks every {Step} cm. {Rest}");
constexpr TextLiteral ValueText =
    Loc("PlantGraphEditor.Preview.Value", "{Value}: blue {Least} to red {Most}. {Rest}");
constexpr TextLiteral NoValueText =
    Loc("PlantGraphEditor.Preview.NoValue",
        "{Value}: this plant was not grown, so it has none. {Rest}");
constexpr TextLiteral ValueCountText =
    Loc("PlantGraphEditor.Preview.ValueCount", "{Shown} of {Total} points in view. {Rest}");
constexpr TextLiteral LockedText = Loc("PlantGraphEditor.Preview.Locked", "Previewing {Node}");
constexpr TextLiteral LockedNoticeText =
    Loc("PlantGraphEditor.Preview.LockedNotice", "Previewing {Node}. {Notice}");
constexpr TextLiteral TooManyLinesText =
    Loc("PlantGraphEditor.Preview.TooManyLines", "The skeleton has too many points to draw.");

// 작은 풀도 보므로 가까운 평면을 줄인다(cm).
constexpr double PlantNearPlane = 1.0;
// 식물이 작거나 씨앗 하나뿐이어도 이만큼(cm)은 화면에 담는다.
constexpr double SmallestExtent = 20.0;

// 소수 둘째 자리까지 남긴다.
double Rounded(double value) noexcept {
    return static_cast<double>(static_cast<uint64>(value * 100.0 + 0.5)) / 100.0;
}

Text CountsOf(const PlantComputeOutcome& outcome) noexcept {
    const PlantPreviewCounts& counts = outcome.draft.counts;
    Text numbers =
        Text::Format(CountsText, {{"Points", static_cast<uint64>(counts.points)},
                                  {"Branches", static_cast<uint64>(counts.branches)},
                                  {"Bones", static_cast<uint64>(counts.bones)},
                                  {"Leaves", static_cast<uint64>(counts.leaves)},
                                  {"Triangles", static_cast<uint64>(counts.trunkTriangles)},
                                  {"Seconds", Rounded(outcome.seconds)}});
    const Box<float>& bounds = outcome.draft.bounds;
    if (!(bounds.min.x <= bounds.max.x)) {
        return numbers;
    }

    constexpr double CentimetersPerMeter = 100.0;
    const Vec3d size = Vec3d(bounds.max) - Vec3d(bounds.min);
    return Text::Format(SizedCountsText,
                        {{"Height", Rounded(size.z / CentimetersPerMeter)},
                         {"Width", Rounded(math::Max(size.x, size.y) / CentimetersPerMeter)},
                         {"Counts", numbers}});
}

Text NoticeOf(const PlantGraphSession& session) noexcept {
    switch (session.State()) {
    case PlantSessionState::Loading:
        return Text(LoadingText);
    case PlantSessionState::Computing:
        return Text(ComputingText);
    case PlantSessionState::Failed:
        return Text(LastResultText);
    case PlantSessionState::Stopped:
        return Text(StoppedText);
    case PlantSessionState::Current:
        return session.Shown() != nullptr && session.Shown()->draft.isTooLarge ? Text(TooLargeText)
                                                                               : Text();
    case PlantSessionState::Empty:
        break;
    }

    return Text();
}

constexpr TextLiteral ValueNames[PlantPreviewValueCount] = {
    Loc("PlantGraphEditor.Preview.SingleColor", "Single color"),
    Loc("PlantGraphEditor.Preview.Radius", "Radius (cm)"),
    Loc("PlantGraphEditor.Preview.LengthFromRoot", "Distance from the root (cm)"),
    Loc("PlantGraphEditor.Preview.Generation", "Branch generation"),
    Loc("PlantGraphEditor.Preview.Age", "Age (years)"),
    Loc("PlantGraphEditor.Preview.Light", "Light"),
    Loc("PlantGraphEditor.Preview.Ethylene", "Ethylene")};

} // namespace

PlantPreview::PlantPreview(Allocator& allocator) noexcept
    : allocator_(allocator), actor_(allocator), seeds_(allocator), branches_(allocator),
      amounts_(allocator), directions_(allocator), bones_(allocator), marks_(allocator),
      values_(allocator) {
}

PlantPreview::~PlantPreview() noexcept {
    Release();
}

Result<void> PlantPreview::Build(const editor::AssetEditorArgs& editor,
                                 editor::EditorViewportModuleApi* viewports) noexcept {
    auto viewport = SharedPtr<editor::EditorPreviewViewport>::TryMake(
        allocator_, allocator_, editor.details.shaper,
        editor::EditorPreviewViewportArgs{.scenes = editor.preview.scenes,
                                          .commands = editor.preview.commands,
                                          .menus = editor.preview.menus,
                                          .nearPlane = PlantNearPlane,
                                          .profiles = viewports});
    if (!viewport) {
        return Result<void>::Failure(viewport.Error());
    }

    if (auto ready = viewport.Value()->Initialize(); !ready) {
        return ready;
    }

    if (auto built = values_.Build(editor.details.shaper); !built) {
        return built;
    }

    if (auto placed = viewport.Value()->SetOverlay(values_.Overlay()); !placed) {
        return placed;
    }

    viewport_ = Move(viewport.Value());
    if (editor.preview.worlds == nullptr || !editor.preview.worlds->IsReady()) {
        // 셸이 이미 까닭을 남겼다.
        return Result<void>::Success();
    }

    if (auto built = BuildScene(editor); !built) {
        Log::Error(LogPlantGraphEditor, "The plant preview scene could not be built ({Error})",
                   ErrorCodeName(built.Error()));
        ReleaseScene();
        hasFailed_ = true;
    }

    return Result<void>::Success();
}

Result<void> PlantPreview::BuildScene(const editor::AssetEditorArgs& editor) noexcept {
    auto scene =
        editor::EditorPreviewScene::Create(allocator_, *editor.preview.worlds, "PlantPreview",
                                           editor::AssetPreviewProfile(allocator_));
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    scene_ = Move(scene.Value());
    if (editor.preview.settings != nullptr) {
        if (auto followed = scene_->FollowSettings(*editor.preview.settings); !followed) {
            return followed;
        }
    }

    viewport_->SetTargetBounds(editor::EditorPreviewViewport::TargetBounds::CreateLambda(
        [this]() noexcept { return bounds_; }));
    viewport_->SetTool(this);
    viewport_->SetScene(scene_.Get());
    return Result<void>::Success();
}

void PlantPreview::Release() noexcept {
    ReleaseScene();
}

void PlantPreview::ReleaseScene() noexcept {
    if (viewport_) {
        // 화면이 World보다 먼저 손을 뗀다.
        viewport_->SetScene(nullptr);
        viewport_->SetTool(nullptr);
        viewport_->SetTargetBounds({});
    }

    values_.Clear();

    actor_.Forget();
    scene_.Reset();
}

void PlantPreview::Show(PlantGraphSession& session) noexcept {
    PlantPreviewDraft* const draft = session.Draft();
    if (!scene_ || draft == nullptr) {
        return;
    }

    const Box<float> bounds = draft->bounds;
    seeds_ = Move(draft->seeds);
    branches_ = Move(draft->branches);
    amounts_ = Move(draft->values);
    directions_ = Move(draft->directions);
    least_ = draft->least;
    most_ = draft->most;
    hasGrowth_ = draft->hasGrowth;
    bones_ = Move(draft->bones);
    hasTooManyLines_ = draft->hasTooManyLines;
    const Result<void> shown = actor_.Show(scene_->GetWorld(), *draft);
    hasFailed_ = !shown;
    if (!shown) {
        Log::Error(LogPlantGraphEditor, "The plant could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
        return;
    }

    plant_ = {};
    if (bounds.min.x <= bounds.max.x) {
        plant_ = Box<double>(Vec3d(bounds.min), Vec3d(bounds.max));
        const Vec3d middle = (Vec3d(bounds.min) + Vec3d(bounds.max)) * 0.5;
        const Vec3d size = (Vec3d(bounds.max) - Vec3d(bounds.min)) * 0.5;
        const Vec3d half(math::Max(size.x, SmallestExtent), math::Max(size.y, SmallestExtent),
                         math::Max(size.z, SmallestExtent));
        bounds_ = Box<double>(middle - half, middle + half);
    } else {
        bounds_ = {};
    }

    if (!hasFramed_ && bounds_.HasValue()) {
        hasFramed_ = true;
        viewport_->RequestFrame();
    }

    viewport_->View().RequestRedraw();
}

void PlantPreview::SetView(PlantPreviewView view) noexcept {
    if (view == view_) {
        return;
    }

    view_ = view;
    // 안내 글이 보기에 따라 다르다.
    shownState_ = NumericLimits<uint32>::Max();
    if (!scene_) {
        return;
    }

    if (auto set = actor_.SetView(view); !set) {
        Log::Error(LogPlantGraphEditor,
                   "The plant preview could not change what it shows ({Error})",
                   ErrorCodeName(set.Error()));
    }

    viewport_->View().RequestRedraw();
}

void PlantPreview::SetMarks(Span<const PlantTableMark> marks) noexcept {
    if (marks.IsEmpty() && marks_.IsEmpty()) {
        return;
    }

    marks_.Clear();
    if (auto kept = marks_.TryAppend(marks); !kept) {
        marks_.Clear();
        Log::Warning(LogPlantGraphEditor,
                     "The selected rows could not be shown in the preview ({Error})",
                     ErrorCodeName(kept.Error()));
    }

    if (viewport_) {
        viewport_->View().RequestRedraw();
    }
}

void PlantPreview::SetLocked(Text name) noexcept {
    locked_ = Move(name);
    shownState_ = NumericLimits<uint32>::Max();
}

void PlantPreview::ShowState(const PlantGraphSession& session) noexcept {
    const PlantComputeOutcome* const outcome = session.Shown();
    const uint32 state = static_cast<uint32>(session.State()) * 2 + (hasFailed_ ? 1 : 0);
    const uint64 job = outcome != nullptr ? outcome->job : 0;
    if (!viewport_ || (state == shownState_ && job == shownJob_)) {
        return;
    }

    shownState_ = state;
    shownJob_ = job;
    Text problem;
    if (hasFailed_) {
        problem = Text(SceneFailedText);
    } else if (session.State() == PlantSessionState::Empty) {
        problem = Text(NothingText);
    } else if (session.State() == PlantSessionState::Failed && outcome == nullptr) {
        problem = Text(FailedText);
    }

    viewport_->SetProblem(Move(problem));
    Text notice = NoticeOf(session);
    if (notice.IsEmpty() && hasTooManyLines_ && view_.Shows(PlantPreviewPart::Skeleton)) {
        notice = Text(TooManyLinesText);
    }

    if (!locked_.IsEmpty()) {
        notice = notice.IsEmpty()
                     ? Text::Format(LockedText, {{"Node", locked_}})
                     : Text::Format(LockedNoticeText, {{"Node", locked_}, {"Notice", notice}});
    }

    viewport_->SetNotice(Move(notice));
    viewport_->SetCornerText(outcome != nullptr ? CornerText(*outcome) : Text());
}

void PlantPreview::SetValue(PlantPreviewValue value) noexcept {
    if (value == value_) {
        return;
    }

    value_ = value;
    // 범위는 앞 값의 단위다.
    values_.display.range = {};
    shownState_ = NumericLimits<uint32>::Max();
    if (value != PlantPreviewValue::None) {
        // 값은 뼈대의 선에 칠한다.
        ShowSkeleton();
    }

    if (viewport_) {
        viewport_->View().RequestRedraw();
    }
}

void PlantPreview::ShowSkeleton() noexcept {
    PlantPreviewView view = view_;
    view.Set(PlantPreviewPart::Skeleton, true);
    SetView(view);
}

bool PlantPreview::HasValue() const noexcept {
    return value_ != PlantPreviewValue::None && !branches_.IsEmpty() &&
           (!NeedsPlantGrowth(value_) || hasGrowth_);
}

PlantValueRange PlantPreview::ValueRange() const noexcept {
    const auto value = static_cast<usize>(value_);
    return values_.display.range.HasValue()
               ? *values_.display.range
               : PlantValueRange{.least = least_.amounts[value], .most = most_.amounts[value]};
}

void PlantPreview::SetDisplay(const PlantValueDisplay& display) noexcept {
    const PlantValueDisplay& last = values_.display;
    const bool isMore =
        (display.hasText && !last.hasText) || (display.hasSpheres && !last.hasSpheres) ||
        (display.direction != last.direction && display.direction != PlantPreviewDirection::None);
    values_.display = display;
    shownState_ = NumericLimits<uint32>::Max();
    if (isMore) {
        ShowSkeleton();
    }

    if (viewport_) {
        viewport_->View().RequestRedraw();
    }
}

Result<void> PlantPreview::DrawValues(editor::SceneViewElements& out) noexcept {
    const usize lastInView = values_.InViewCount();
    if (!view_.Shows(PlantPreviewPart::Skeleton)) {
        values_.Clear();
    } else {
        const editor::EditorViewportView& shown = viewport_->View();
        const auto projection =
            editor::EditorViewportProjection::Make(shown.Navigation().Camera(), shown.PixelSize());
        const PlantValueFrame frame{
            .lines = branches_.View(),
            .values = amounts_.View(),
            .directions = directions_.View(),
            .value = HasValue() ? value_ : PlantPreviewValue::None,
            .range = ValueRange(),
            .height = plant_.HasValue() ? static_cast<float>(plant_->max.z - plant_->min.z) : 0.0f,
            .projection = projection.HasValue() ? &*projection : nullptr,
            .dpiScale = shown.DpiScale()};
        if (auto drawn = values_.Draw(frame, out); !drawn) {
            return drawn;
        }
    }

    const bool wasOver = lastInView > PlantValueDisplay::MaxPoints;
    const bool isOver = values_.InViewCount() > PlantValueDisplay::MaxPoints;
    if (lastInView != values_.InViewCount() && (wasOver || isOver)) {
        // 구석의 수를 고친다.
        shownState_ = NumericLimits<uint32>::Max();
    }

    return Result<void>::Success();
}

Text PlantPreview::CornerText(const PlantComputeOutcome& outcome) const noexcept {
    Text text = CountsOf(outcome);
    const PlantPreviewDraft& draft = outcome.draft;
    if (view_.Shows(PlantPreviewPart::Ruler) && plant_.HasValue()) {
        text = Text::Format(RulerText, {{"Step", PlantRulerStep(*plant_)}, {"Rest", text}});
    }

    if (values_.InViewCount() > values_.DrawnCount()) {
        text = Text::Format(ValueCountText, {{"Shown", static_cast<uint64>(values_.DrawnCount())},
                                             {"Total", static_cast<uint64>(values_.InViewCount())},
                                             {"Rest", text}});
    }

    if (value_ == PlantPreviewValue::None || !view_.Shows(PlantPreviewPart::Skeleton) ||
        branches_.IsEmpty()) {
        return text;
    }

    const auto value = static_cast<usize>(value_);
    if (NeedsPlantGrowth(value_) && !draft.hasGrowth) {
        return Text::Format(NoValueText, {{"Value", ValueNames[value]}, {"Rest", text}});
    }

    const PlantValueRange range = ValueRange();
    return Text::Format(ValueText, {{"Value", ValueNames[value]},
                                    {"Least", Rounded(range.least)},
                                    {"Most", Rounded(range.most)},
                                    {"Rest", text}});
}

Result<void> PlantPreview::DrawElements(const render::ViewDesc&,
                                        editor::SceneViewElements& out) noexcept {
    if (auto drawn = DrawPlantSeeds(seeds_.View(), out); !drawn) {
        return drawn;
    }

    if (view_.Shows(PlantPreviewPart::Skeleton)) {
        if (auto drawn = DrawPlantBranches({.lines = branches_.View(),
                                            .values = amounts_.View(),
                                            .value = HasValue() ? value_ : PlantPreviewValue::None,
                                            .range = ValueRange()},
                                           out);
            !drawn) {
            return drawn;
        }
    }

    if (auto drawn = DrawValues(out); !drawn) {
        return drawn;
    }

    if (view_.Shows(PlantPreviewPart::Bones)) {
        if (auto drawn = DrawPlantBones(bones_.View(), out); !drawn) {
            return drawn;
        }
    }

    if (auto drawn = DrawPlantMarks(marks_.View(), out); !drawn) {
        return drawn;
    }

    if (!plant_.HasValue()) {
        return Result<void>::Success();
    }

    if (view_.Shows(PlantPreviewPart::Bounds)) {
        if (auto drawn = DrawPlantBounds(*plant_, out); !drawn) {
            return drawn;
        }
    }

    return view_.Shows(PlantPreviewPart::Ruler) ? DrawPlantRuler(*plant_, out)
                                                : Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
