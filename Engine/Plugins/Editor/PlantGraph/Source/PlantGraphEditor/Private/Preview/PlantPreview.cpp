#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantPreview.h"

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
constexpr TextLiteral LockedText = Loc("PlantGraphEditor.Preview.Locked", "Previewing {Node}");
constexpr TextLiteral LockedNoticeText =
    Loc("PlantGraphEditor.Preview.LockedNotice", "Previewing {Node}. {Notice}");
constexpr TextLiteral TooManyLinesText =
    Loc("PlantGraphEditor.Preview.TooManyLines", "The skeleton has too many points to draw.");

// 작은 풀도 보므로 가까운 평면을 줄인다(cm).
constexpr double PlantNearPlane = 1.0;
constexpr float SeedPointSize = 8.0f;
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

// 줄기 안에 있어 가려지므로 앞에 그린다.
Result<void> AddDot(const Vec3& position, uint32 color, float size,
                    editor::SceneViewElements& out) noexcept {
    return out.AddPoint(render::RenderDepthGroup::Foreground,
                        {.position = Vec3d(position), .color = color, .size = size});
}

// 선과, 선의 끝마다 점을 그린다.
Result<void> AddLines(Span<const PlantPreviewLine> lines, uint32 color,
                      editor::SceneViewElements& out) noexcept {
    constexpr float LinePointSize = 4.0f;
    for (const PlantPreviewLine& line : lines) {
        if (auto added =
                out.AddLine(render::RenderDepthGroup::Foreground,
                            {.start = Vec3d(line.start), .end = Vec3d(line.end), .color = color});
            !added) {
            return added;
        }

        if (auto added = AddDot(line.end, color, LinePointSize, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddBox(const Box<double>& box, uint32 color, editor::SceneViewElements& out) noexcept {
    const auto corner = [&box](uint32 index) noexcept {
        return Vec3d((index & 1) != 0 ? box.max.x : box.min.x,
                     (index & 2) != 0 ? box.max.y : box.min.y,
                     (index & 4) != 0 ? box.max.z : box.min.z);
    };
    for (uint32 from = 0; from < 8; ++from) {
        for (uint32 axis = 1; axis < 8; axis <<= 1) {
            if ((from & axis) != 0) {
                continue;
            }

            if (auto added = out.AddLine(
                    render::RenderDepthGroup::World,
                    {.start = corner(from), .end = corner(from | axis), .color = color});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

PlantPreview::PlantPreview(Allocator& allocator) noexcept
    : allocator_(allocator), actor_(allocator), seeds_(allocator), branches_(allocator),
      bones_(allocator) {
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
    bones_ = Move(draft->bones);
    hasTooManyLines_ = draft->hasTooManyLines;
    const Result<void> shown = actor_.Show(scene_->GetWorld(), *draft);
    hasFailed_ = !shown;
    if (!shown) {
        Log::Error(LogPlantGraphEditor, "The plant could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
        return;
    }

    if (bounds.min.x <= bounds.max.x) {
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
    viewport_->SetCornerText(outcome != nullptr ? CountsOf(*outcome) : Text());
}

Result<void> PlantPreview::DrawElements(const render::ViewDesc&,
                                        editor::SceneViewElements& out) noexcept {
    constexpr uint32 SeedColor = render::RenderSimpleColor(120, 220, 90);
    constexpr uint32 BranchColor = render::RenderSimpleColor(240, 180, 60);
    constexpr uint32 BoneColor = render::RenderSimpleColor(90, 190, 255);
    constexpr uint32 BoundsColor = render::RenderSimpleColor(230, 230, 230);
    for (const Vec3& seed : seeds_) {
        if (auto added = AddDot(seed, SeedColor, SeedPointSize, out); !added) {
            return added;
        }
    }

    if (view_.Shows(PlantPreviewPart::Skeleton)) {
        if (auto added = AddLines(branches_.View(), BranchColor, out); !added) {
            return added;
        }
    }

    if (view_.Shows(PlantPreviewPart::Bones)) {
        if (auto added = AddLines(bones_.View(), BoneColor, out); !added) {
            return added;
        }
    }

    return view_.Shows(PlantPreviewPart::Bounds) && bounds_.HasValue()
               ? AddBox(*bounds_, BoundsColor, out)
               : Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
