#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreview.h"

#include "../../EditorAnimationLog.h"
#include "../AnimationGraphApplying.h"
#include "../AnimationGraphAssetMatch.h"
#include "AnimationGraphLayerIssue.h"

#include <AnimationGraph/AnimationLayerResult.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>
#include <WorldIntegration/Components/AnimationLayerState.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// 미리 보기에서 Layer 노드의 그래프를 갈아 보는 일이다(Docs/Design/AnimationGraph 27.4, 27.5절).
namespace rocks::editor {

namespace animation_graph_preview_layer_play {

constexpr TextLiteral ChangeFailedText = Loc("AnimationGraphEditor.Preview.LayerFailed",
                                             "The graphs of the layers could not be changed");
constexpr TextLiteral NotPlayedText = Loc("AnimationGraphEditor.Preview.LayerNotPlayed",
                                          "The graph chosen for a layer does not play");

} // namespace animation_graph_preview_layer_play

// --- 두 그래프 ---

const AnimationGraphPreviewTree*
AnimationGraphPreview::FindTree(AnimationGraphPreviewPart part) const noexcept {
    if (part == AnimationGraphPreviewPart::Own) {
        return &tree_;
    }

    return outer_.Current() != nullptr ? &outer_.Current()->tree : nullptr;
}

const AnimationGraphPreviewValues*
AnimationGraphPreview::FindValues(AnimationGraphPreviewPart part) const noexcept {
    if (part == AnimationGraphPreviewPart::Own) {
        return &values_;
    }

    return outer_.Current() != nullptr ? &outer_.Current()->values : nullptr;
}

AnimationGraphPreviewValues*
AnimationGraphPreview::PartValues(AnimationGraphPreviewPart part) noexcept {
    if (part == AnimationGraphPreviewPart::Own) {
        return &values_;
    }

    return outer_.Current() != nullptr ? &outer_.Current()->values : nullptr;
}

AnimationGraphPreviewLayers*
AnimationGraphPreview::PartLayers(AnimationGraphPreviewPart part) noexcept {
    if (part == AnimationGraphPreviewPart::Own) {
        return &layers_;
    }

    return outer_.Current() != nullptr ? &outer_.Current()->layers : nullptr;
}

const AnimationGraphPreviewLayers*
AnimationGraphPreview::PartLayers(AnimationGraphPreviewPart part) const noexcept {
    if (part == AnimationGraphPreviewPart::Own) {
        return &layers_;
    }

    return outer_.Current() != nullptr ? &outer_.Current()->layers : nullptr;
}

// --- 줄이 읽고 쓰는 것 ---

AssetId AnimationGraphPreview::ChosenLayer(const AnimationGraphLayerPlace& place,
                                           AnimationGraphPreviewPart part) const noexcept {
    const AnimationGraphPreviewLayers* const layers = PartLayers(part);
    return layers != nullptr ? layers->Chosen(place) : AssetId{};
}

void AnimationGraphPreview::ChooseLayer(const AnimationGraphLayerPlace& place, AssetId graph,
                                        AnimationGraphPreviewPart part) noexcept {
    const AnimationGraphPreviewTree* const tree = FindTree(part);
    const uint32 group = tree != nullptr ? tree->FindLayer(place) : 0;
    if (group == 0 || (part == AnimationGraphPreviewPart::Outer &&
                       (group == outer_.LayerGroup() || outer_.IsAroundLayer(group)))) {
        return;
    }

    // 기본 그래프를 고른 것은 비운 것과 같다. 노드의 기본 그래프를 바꾸면 따라간다.
    const bool isDefault = graph == tree->Groups()[group].defaultGraph;
    if (auto chosen = PartLayers(part)->Choose(place, isDefault ? AssetId{} : graph); !chosen) {
        Log::Warning(LogEditorAnimation,
                     "The graph {Layer} could not be chosen for a preview layer of the animation "
                     "graph {Asset} ({Error})",
                     graph, args_.asset, ErrorCodeName(chosen.Error()));
        Notify(Text(animation_graph_preview_layer_play::ChangeFailedText), chosen.Error());
        return;
    }

    isStale_ = true;
    RequestRedraw();
}

bool AnimationGraphPreview::CanUseLayer(const AnimationGraphLayerPlace& place, AssetId graph,
                                        AnimationGraphPreviewPart part) const noexcept {
    const AnimationGraphPreviewTree* const tree = FindTree(part);
    const uint32 group = tree != nullptr ? tree->FindLayer(place) : 0;
    if (group == 0 || assets_ == nullptr) {
        return false;
    }

    EditorPackageSet& packages = assets_->Packages();
    const AssetId skeleton = ReadAnimationGraphSkeleton(packages, args_.object);
    // from을 둘러싼 그래프를 부르면 게임이 거부한다.
    const auto fits = [&](const AnimationGraphPreviewTree& around, uint32 from) noexcept {
        while (from != 0) {
            from = around.Groups()[from].parent;
            const AnimationGraphAssetFit fit = FitAnimationGraphAsset(
                packages, graph, true, {.graph = around.Groups()[from].graph, .skeleton = skeleton},
                allocator_);
            if (fit != AnimationGraphAssetFit::Fits) {
                return false;
            }
        }

        return true;
    };

    if (!fits(*tree, group)) {
        return false;
    }

    // 바깥 그래프 안에서 재생하면 이 그래프도 그것에 둘러싸여 있다.
    return part == AnimationGraphPreviewPart::Outer || outer_.LayerGroup() == 0 ||
           fits(outer_.Current()->tree, outer_.LayerGroup());
}

AssetId AnimationGraphPreview::PlayedLayer(Name path,
                                           AnimationGraphPreviewPart part) const noexcept {
    AssetId playing;
    VisitPlayed(path, {}, part,
                PlayedVisitor::CreateLambda(
                    [&playing](const SkeletalMeshComponent& mesh, NamePool&, Name full) noexcept {
                        playing = mesh.DebugAnimationLayer(full).playing;
                    }));
    return playing;
}

Text AnimationGraphPreview::LayerIssue(const AnimationGraphLayerPlace& place,
                                       AnimationGraphPreviewPart part) const noexcept {
    const AnimationGraphPreviewTree* const tree = FindTree(part);
    const uint32 group = tree != nullptr ? tree->FindLayer(place) : 0;
    if (group == 0 || assets_ == nullptr) {
        return {};
    }

    const AnimationGraphPreviewLayers& layers = *PartLayers(part);
    if (tree->Groups()[group].isRecursive) {
        // 컴포넌트에 주지 않았으므로 창이 까닭을 안다.
        return AnimationGraphLayerIssueText(assets_->Packages(),
                                            {.place = place,
                                             .graph = layers.Chosen(place),
                                             .status = AnimationLayerStatus::Recursive},
                                            allocator_);
    }

    const AnimationGraphLayerIssue* const issue = layers.FindIssue(place);
    return issue != nullptr ? AnimationGraphLayerIssueText(assets_->Packages(), *issue, allocator_)
                            : Text();
}

// --- 캐릭터의 진행 ---

Result<Name> AnimationGraphPreview::PlaceIn(NamePool& names) const noexcept {
    if (UsesOuter()) {
        return names.TryIntern(outerPath_.View());
    }

    return isPostProcess_ ? names.TryIntern(AnimationPostProcessPathName)
                          : Result<Name>::Success(Name{});
}

Optional<ContentHash>
AnimationGraphPreview::PlayedProgram(const SkeletalMeshComponent& mesh) const noexcept {
    if (!UsesOuter()) {
        const AnimationGraphShared* const graph =
            isPostProcess_ ? mesh.LoadedPostProcessGraph() : mesh.LoadedAnimationGraph();
        return graph != nullptr ? Optional<ContentHash>(graph->programHash)
                                : Optional<ContentHash>();
    }

    NamePool* const names = panel_->NamesOf(mesh);
    const auto place =
        names != nullptr ? PlaceIn(*names) : Result<Name>::Failure(ErrorCode::NotReady);
    if (!place || !applying_) {
        return {};
    }

    const AnimationLayerState state = mesh.DebugAnimationLayer(place.Value());
    return !state.playing.IsNull() && state.playing == applying_->ShownAsset()
               ? Optional<ContentHash>(state.program)
               : Optional<ContentHash>();
}

void AnimationGraphPreview::NoteLayerError(ErrorCode error) noexcept {
    Log::Error(LogEditorAnimation,
               "The preview layers of the animation graph {Asset} could not be changed ({Error})",
               args_.asset, ErrorCodeName(error));
    layerError_ = error;
    isStale_ = true;
}

void AnimationGraphPreview::InsertOwn(AnimationGraphPreviewOuter::Content& outer) noexcept {
    const AssetId own = ChooseAsset();
    if (own.IsNull() || outer_.LayerGroup() == 0) {
        outer.layers.ClearInserted();
        return;
    }

    // 사본에 아직 가지 않은 판으로 다시 주면 앞의 판이 또 거절된다.
    if (!applying_->IsPreviewUpdating()) {
        insertedProgram_ = values_.ProgramOf(AnimationGraphPreviewValues::MainScope);
    }

    outer.layers.Insert(outer.tree.Groups()[outer_.LayerGroup()].place, outerLayer_, own,
                        insertedProgram_);
}

void AnimationGraphPreview::GiveLayers(SkeletalMeshComponent& mesh) noexcept {
    NamePool* const documentNames = assets_->Packages().Registry().Names();
    NamePool* const meshNames = panel_->NamesOf(mesh);
    if (documentNames == nullptr || meshNames == nullptr) {
        return;
    }

    // 새 판은 로드한 때 이미 바뀌어 있다. 그 판의 첫 갱신 전에 이름을 맞춘다.
    const auto give = [&](AnimationGraphPreviewValues& values, AnimationGraphPreviewLayers& layers,
                          const ContentHash& program, Name place) noexcept {
        values.NotePlayed(program);
        const AnimationGraphPreviewValues::Target target{
            .from = *documentNames, .to = *meshNames, .outer = place};
        layers.Look(mesh, target);
        if (auto given = layers.Give(mesh, target, program); !given) {
            NoteLayerError(given.Error());
        }
    };

    // 이 그래프를 먼저 끼워야 그 안의 레이어가 있다.
    AnimationGraphPreviewOuter::Content* const outer = PlayedOuter();
    const AnimationGraphShared* const main = mesh.LoadedAnimationGraph();
    if (outer != nullptr && main != nullptr) {
        InsertOwn(*outer);
        give(outer->values, outer->layers, main->programHash, {});
    }

    const Optional<ContentHash> program = PlayedProgram(mesh);
    const auto place = PlaceIn(*meshNames);
    if (program && place) {
        give(values_, layers_, *program, place.Value());
    }
}

void AnimationGraphPreview::SeeLayers(const SkeletalMeshComponent& mesh) noexcept {
    NamePool* const documentNames =
        assets_ != nullptr ? assets_->Packages().Registry().Names() : nullptr;
    NamePool* const meshNames = panel_->NamesOf(mesh);
    if (documentNames == nullptr || meshNames == nullptr) {
        return;
    }

    bool needsFrame = false;
    const auto look = [&](const AnimationGraphPreviewValues& values,
                          AnimationGraphPreviewLayers& layers, Name place) noexcept {
        const uint64 revision = values.Revision();
        layers.Look(mesh, {.from = *documentNames, .to = *meshNames, .outer = place});
        isStale_ = isStale_ || layers.HasNews();
        needsFrame = needsFrame || values.Revision() != revision ||
                     (played_.isRunning && layers.IsWaiting());
    };

    AnimationGraphPreviewOuter::Content* const outer = PlayedOuter();
    if (outer != nullptr && mesh.LoadedAnimationGraph() != nullptr) {
        look(outer->values, outer->layers, {});
        if (outer->layers.IssueRevision() != seenOuterIssues_) {
            // 안내 글이 달라질 수 있다.
            seenOuterIssues_ = outer->layers.IssueRevision();
            isStale_ = true;
        }
    }

    const auto place = PlaceIn(*meshNames);
    if (place && PlayedProgram(mesh)) {
        look(values_, layers_, place.Value());
    }

    // 멈춘 캐릭터에도 로드한 그래프와 그 값이 들어가게 한다.
    if (needsFrame) {
        RequestRedraw();
    }
}

void AnimationGraphPreview::ReportLayers() noexcept {
    using namespace animation_graph_preview_layer_play;
    if (layerError_ != ErrorCode::None) {
        const ErrorCode error = layerError_;
        layerError_ = ErrorCode::None;
        Notify(Text(ChangeFailedText), error);
    }

    // 컴포넌트가 로그를 남긴다.
    const auto report = Delegate<void(const AnimationGraphLayerIssue&)>::CreateLambda(
        [this](const AnimationGraphLayerIssue& issue) noexcept {
            args_.notify.ExecuteIfBound(
                Text(NotPlayedText),
                AnimationGraphLayerIssueText(assets_->Packages(), issue, allocator_));
        });
    layers_.VisitNews(report);
    if (outer_.Current() != nullptr) {
        outer_.Current()->layers.VisitNews(report);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
