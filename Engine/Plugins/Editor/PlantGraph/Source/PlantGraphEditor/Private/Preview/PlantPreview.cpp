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

// 작은 풀도 보므로 가까운 평면을 줄인다(cm).
constexpr double PlantNearPlane = 1.0;
constexpr float SeedPointSize = 8.0f;
// 식물이 작거나 씨앗 하나뿐이어도 이만큼(cm)은 화면에 담는다.
constexpr double SmallestExtent = 20.0;

Text CountsOf(const PlantComputeOutcome& outcome) noexcept {
    const PlantPreviewCounts& counts = outcome.draft.counts;
    // 소수 둘째 자리까지 적는다.
    const double seconds =
        static_cast<double>(static_cast<uint64>(outcome.seconds * 100.0f + 0.5f)) / 100.0;
    return Text::Format(CountsText, {{"Points", static_cast<uint64>(counts.points)},
                                     {"Branches", static_cast<uint64>(counts.branches)},
                                     {"Bones", static_cast<uint64>(counts.bones)},
                                     {"Leaves", static_cast<uint64>(counts.leaves)},
                                     {"Triangles", static_cast<uint64>(counts.trunkTriangles)},
                                     {"Seconds", seconds}});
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

} // namespace

PlantPreview::PlantPreview(Allocator& allocator) noexcept
    : allocator_(allocator), actor_(allocator), seeds_(allocator) {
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
    viewport_->SetNotice(NoticeOf(session));
    viewport_->SetCornerText(outcome != nullptr ? CountsOf(*outcome) : Text());
}

Result<void> PlantPreview::DrawElements(const render::ViewDesc&,
                                        editor::SceneViewElements& out) noexcept {
    constexpr uint32 SeedColor = render::RenderSimpleColor(120, 220, 90);
    for (const Vec3& seed : seeds_) {
        if (auto added =
                out.AddPoint(render::RenderDepthGroup::World,
                             {.position = Vec3d(seed), .color = SeedColor, .size = SeedPointSize});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
