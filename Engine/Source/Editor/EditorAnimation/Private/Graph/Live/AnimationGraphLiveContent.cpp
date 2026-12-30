#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveContent.h"

#include "AnimationGraphBlendPicture.h"
#include "AnimationGraphLive.h"
#include "AnimationGraphLiveControl.h"
#include "AnimationGraphLiveFrame.h"
#include "AnimationGraphPlaybackSlider.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationReference.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <Core/Move.h>
#include <GraphView/GraphViewModel.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

namespace animation_graph_live_content {

// 실행 칸의 크기다(그래프 단위, 여백 포함). 폭은 최소이고 노드의 폭까지 늘어난다.
constexpr Vec2 SliderSize{108.0f, 16.0f};
constexpr Vec2 PictureSize{160.0f, 100.0f};

} // namespace animation_graph_live_content

void AnimationGraphLiveContent::Start(const AnimationGraphLive& live,
                                      AnimationGraphLiveControl& control,
                                      const SharedPtr<ui::TextShaper>& shaper) noexcept {
    live_ = &live;
    control_ = &control;
    shaper_ = shaper;
}

void AnimationGraphLiveContent::Stop() noexcept {
    live_ = nullptr;
    control_ = nullptr;
    shaper_.Reset();
    shown_.Clear();
}

AnimationGraphLiveContent::Kind
AnimationGraphLiveContent::KindOf(const nodegraph::GraphNode& node) const noexcept {
    const AnimationGraphCatalog* const catalog = live_ != nullptr ? live_->Catalog() : nullptr;
    const AnimationNodeType* const type = catalog != nullptr ? catalog->Find(node.type) : nullptr;
    if (type == nullptr) {
        return Kind::None;
    }

    if (type->key == AnimationClipNodeKey || type->key == AnimationPlayRandomNodeKey) {
        return Kind::Playback;
    }

    return type->key == AnimationBlendNodeKey || type->key == AnimationBlendSampleNodeKey
               ? Kind::Blend
               : Kind::None;
}

Result<AnimationGraphLiveContent::Kind>
AnimationGraphLiveContent::ReadKind(Guid node) const noexcept {
    if (live_ == nullptr || !live_->Model()) {
        return Result<Kind>::Failure(ErrorCode::NotReady);
    }

    const auto read = live_->Model()->Read();
    if (!read) {
        return Result<Kind>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        if (const nodegraph::GraphNode* const found = view.FindNode(graph, node)) {
            return Result<Kind>::Success(KindOf(*found));
        }
    }

    return Result<Kind>::Failure(ErrorCode::NotFound);
}

Optional<Vec2>
AnimationGraphLiveContent::LiveContentSize(const nodegraph::GraphNode& node) const noexcept {
    using namespace animation_graph_live_content;
    // 로드 중이거나 돌지 않아도 자리는 있다. 노드의 크기가 오가지 않는다.
    if (live_ == nullptr || !live_->HasTarget()) {
        return {};
    }

    switch (KindOf(node)) {
    case Kind::Playback:
        return Optional<Vec2>(SliderSize);
    case Kind::Blend:
        return Optional<Vec2>(PictureSize);
    default:
        return {};
    }
}

Result<SharedPtr<ui::Element>> AnimationGraphLiveContent::MakeLiveContent(Guid node) noexcept {
    const Result<Kind> kind = ReadKind(node);
    if (!kind) {
        return Result<SharedPtr<ui::Element>>::Failure(kind.Error());
    }

    switch (kind.Value()) {
    case Kind::Playback:
        return MakeSlider(node);
    case Kind::Blend:
        return MakePicture(node);
    default:
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }
}

Result<SharedPtr<ui::Element>> AnimationGraphLiveContent::MakeSlider(Guid node) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto slider = SharedPtr<AnimationGraphPlaybackSlider>::TryMake(allocator_, allocator_, shaper_);
    if (!slider) {
        return Made::Failure(slider.Error());
    }

    auto made = slider.Value()->Initialize(AnimationGraphPlaybackSlider::MoveHandler::CreateLambda(
        [content = WeakPtr<AnimationGraphLiveContent>(SharedFromThis()),
         node](float ratio) noexcept {
            const SharedPtr<AnimationGraphLiveContent> self = content.Lock();
            return self ? self->MovePlayback(node, ratio) : Optional<uint64>();
        }));
    if (made) {
        made = shown_.TryPushBack(
            Shown{.node = node,
                  .slider = WeakPtr<AnimationGraphPlaybackSlider>(slider.Value()),
                  .picture = {}});
    }

    if (!made) {
        return Made::Failure(made.Error());
    }

    ShowPlayback(node, *slider.Value());
    return Made::Success(SharedPtr<ui::Element>(Move(slider.Value())));
}

Result<SharedPtr<ui::Element>> AnimationGraphLiveContent::MakePicture(Guid node) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto picture = SharedPtr<AnimationGraphBlendPicture>::TryMake(allocator_, allocator_);
    if (!picture) {
        return Made::Failure(picture.Error());
    }

    auto made = picture.Value()->Initialize(shaper_);
    if (made) {
        made = shown_.TryPushBack(
            Shown{.node = node,
                  .slider = {},
                  .picture = WeakPtr<AnimationGraphBlendPicture>(picture.Value())});
    }

    if (!made) {
        return Made::Failure(made.Error());
    }

    ShowBlend(node, *picture.Value());
    return Made::Success(SharedPtr<ui::Element>(Move(picture.Value())));
}

void AnimationGraphLiveContent::ShowPlayback(Guid node,
                                             AnimationGraphPlaybackSlider& slider) const noexcept {
    using Playback = AnimationGraphPlaybackSlider::Playback;
    const AnimationGraphLiveFrame::Playback* const found = live_->FindPlayback(node);
    Optional<Playback> playback;
    if (found != nullptr && found->kind == AnimationReferenceKind::Clip) {
        playback = Playback{.position = found->position,
                            .length = found->length,
                            .frameRate = found->frameRate,
                            .followsComposition = found->followsComposition,
                            .isPaused = control_ != nullptr && control_->IsTargetPaused()};
    }

    slider.Show(playback, live_->ShownTake());
}

void AnimationGraphLiveContent::ShowBlend(Guid node,
                                          AnimationGraphBlendPicture& picture) const noexcept {
    if (live_->IsShowing()) {
        picture.Show(live_->FindBlend(node));
    }

    // 표시를 지운 동안에는 앞의 그림을 둔다. 새 판을 로드할 때마다 비었다 차면 깜빡인다.
    const AnimationGraphLiveFrame::Playback* const found = live_->FindPlayback(node);
    if (found != nullptr && found->kind == AnimationReferenceKind::Blend) {
        picture.ShowInput(found->blendInput, found->blendSmoothed);
    } else {
        picture.ShowInput({}, {});
    }
}

void AnimationGraphLiveContent::Refresh() noexcept {
    if (live_ == nullptr) {
        return;
    }

    for (usize index = shown_.Size(); index-- > 0;) {
        const Shown& entry = shown_[index];
        if (const SharedPtr<AnimationGraphPlaybackSlider> slider = entry.slider.Lock()) {
            ShowPlayback(entry.node, *slider);
        } else if (const SharedPtr<AnimationGraphBlendPicture> picture = entry.picture.Lock()) {
            ShowBlend(entry.node, *picture);
        } else {
            // 노드가 사라졌다.
            (void)shown_.TryRemoveAt(index);
        }
    }
}

Optional<uint64> AnimationGraphLiveContent::MovePlayback(Guid node, float ratio) noexcept {
    return control_ != nullptr && control_->MovePlayback(node, ratio)
               ? Optional<uint64>(control_->TakesBeforeChange())
               : Optional<uint64>();
}

SharedPtr<AnimationGraphPlaybackSlider>
AnimationGraphLiveContent::FindSlider(Guid node) const noexcept {
    for (const Shown& entry : shown_) {
        if (entry.node == node) {
            if (SharedPtr<AnimationGraphPlaybackSlider> slider = entry.slider.Lock()) {
                return slider;
            }
        }
    }

    return {};
}

SharedPtr<AnimationGraphBlendPicture>
AnimationGraphLiveContent::FindPicture(Guid node) const noexcept {
    for (const Shown& entry : shown_) {
        if (entry.node == node) {
            if (SharedPtr<AnimationGraphBlendPicture> picture = entry.picture.Lock()) {
                return picture;
            }
        }
    }

    return {};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
