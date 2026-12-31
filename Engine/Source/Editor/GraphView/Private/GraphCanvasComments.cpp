#include "GraphCommentLayer.h"
#include "GraphCommentRules.h"
#include "GraphGestureRules.h"
#include "GraphLayoutLookup.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphClone.h>

// 캔버스의 주석 상자다(Docs/Design/NodeGraph 11.4.12절 NG6b1): 주석 층 맞추기, 선택 모으기, 만들기,
// 내용과 함께 옮기기.

namespace rocks::editor {

namespace {

// 지금 그래프의 주석이다(배치가 없으면 빈 목록).
Span<const nodegraph::CommentBox> CommentsOf(const nodegraph::GraphDocumentLayout& layout,
                                             Guid graph) noexcept {
    const nodegraph::GraphLayout* found = FindGraphLayout(layout, graph);
    return found != nullptr ? found->comments.View() : Span<const nodegraph::CommentBox>();
}

} // namespace

void GraphCanvas::RequestCommentSync() noexcept {
    commentsPending_ = true;
    InvalidateArrangement();
}

void GraphCanvas::SyncComments() noexcept {
    if (commentLayer_.Get() == nullptr || (!commentsPending_ && commentsGraph_ == graph_)) {
        return;
    }

    if (model_.Get() == nullptr || graph_ == Guid{}) {
        commentsPending_ = false;
        commentsGraph_ = graph_;
        commentLayer_->ClearComments();
        return;
    }

    auto read = model_->Read();
    if (!read) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not read its model to show comments ({Error})",
                     ErrorCodeName(read.Error()));
        // 모은 변경은 남긴다(다시 읽을 수 있으면 다음 배치가 반영한다). 다른 그래프의 상자는
        // 보이지 않는다.
        if (!(commentsGraph_ == graph_)) {
            commentLayer_->ClearComments();
        }

        return;
    }

    commentsPending_ = false;
    commentsGraph_ = graph_;
    if (auto synced = commentLayer_->Sync(CommentsOf(read.Value().Layout(), graph_), nodeStyle_);
        !synced) {
        // 다음 변경이 다시 맞춘다(실패할 때마다 다시 배치하면 프레임마다 되풀이한다).
        Log::Warning(LogGraphView, "A graph canvas could not show its comments ({Error})",
                     ErrorCodeName(synced.Error()));
    }

    // 새 상자는 고른 모양이 없다(만들거나 붙인 뒤 선택이 먼저 바뀌었다).
    ApplyCommentSelectionLook();
    ApplyCommentFade();
}

void GraphCanvas::ApplyCommentSelectionLook() noexcept {
    const OrderedSet<Guid>& shown = previewActive_ ? commentPreview_ : commentSelection_;
    for (usize index = 0; index < CommentElementCount(); ++index) {
        GraphCommentElement& comment = *commentLayer_->CommentAt(index);
        comment.SetSelected(shown.Contains(comment.CommentId()));
    }
}

bool GraphCanvas::CommentShownSelected(Guid comment) const noexcept {
    const GraphCommentElement* element =
        commentLayer_.Get() != nullptr ? commentLayer_->Find(comment) : nullptr;
    return element != nullptr && element->Selected();
}

usize GraphCanvas::CommentElementCount() const noexcept {
    return commentLayer_.Get() != nullptr ? commentLayer_->CommentCount() : 0;
}

Optional<Box2<float>> GraphCanvas::CommentBounds(Guid comment) const noexcept {
    const GraphCommentElement* element =
        commentLayer_.Get() != nullptr ? commentLayer_->Find(comment) : nullptr;
    return element != nullptr ? Optional<Box2<float>>(element->Bounds()) : Optional<Box2<float>>();
}

Optional<Box2<float>> GraphCanvas::CommentTitleBounds(Guid comment) const noexcept {
    const GraphCommentElement* element =
        commentLayer_.Get() != nullptr ? commentLayer_->Find(comment) : nullptr;
    if (element == nullptr) {
        return {};
    }

    const Box2<float> box = element->Bounds();
    return Box2<float>(box.min, {box.max.x, box.min.y + element->TitleHeight()});
}

Vec2 GraphCanvas::CommentBubbleSize(Guid comment) const noexcept {
    const GraphCommentElement* element =
        commentLayer_.Get() != nullptr ? commentLayer_->Find(comment) : nullptr;
    return element != nullptr ? element->BubbleSize() : Vec2{};
}

bool GraphCanvas::HitTestComments(Vec2 graphPoint, GraphHit& hit) const noexcept {
    if (commentLayer_.Get() == nullptr) {
        return false;
    }

    // 위에 그린 것(작은 상자)부터 본다.
    for (usize step = commentLayer_->CommentCount(); step > 0; --step) {
        const GraphCommentElement* comment = commentLayer_->CommentInPaintOrder(step - 1);
        if (comment == nullptr) {
            continue;
        }

        const Box2<float> box = comment->Bounds();
        const GraphCommentZone zone = FindGraphCommentZone(box.Size(), comment->TitleHeight(),
                                                           view_.Zoom(), graphPoint - box.min);
        if (zone != GraphCommentZone::None) {
            hit.kind = GraphHitKind::Comment;
            hit.comment = comment->CommentId();
            hit.zone = zone;
            return true;
        }
    }

    return false;
}

Result<void> GraphCanvas::CollectSelectedComments(Array<Guid>& out) const noexcept {
    if (commentSelection_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    // 문서 순서로 모은다(고른 순서와 무관하게 같은 명령 목록).
    for (const nodegraph::CommentBox& comment : CommentsOf(read.Value().Layout(), graph_)) {
        if (!commentSelection_.Contains(comment.id)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(Guid(comment.id)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::CollectGraphBoxes(const GraphViewRead& read,
                                            Array<GraphBoxItem>& outNodes,
                                            Array<GraphBoxItem>& outComments) const noexcept {
    outNodes.Clear();
    outComments.Clear();
    const Span<const nodegraph::CommentBox> boxes = CommentsOf(read.Layout(), graph_);
    if (auto reserved = outComments.TryReserve(boxes.Size()); !reserved) {
        return reserved;
    }

    for (const nodegraph::CommentBox& comment : boxes) {
        const Vec2 size{math::Max(comment.size.x, 0.0f), math::Max(comment.size.y, 0.0f)};
        // 예약했으므로 실패하지 않는다.
        (void)outComments.TryPushBack(
            GraphBoxItem{.id = comment.id,
                         .box = Box2<float>(comment.position, comment.position + size),
                         .moveContents = comment.moveContents});
    }

    // 노드 자리는 문서 배치, 크기는 측정이다(앞 명령 결과가 아직 요소에 닿지 않았어도 맞다). 배치가
    // 없는 노드는 요소 자리다(CollectNodePlaces와 같다).
    HashMap<Guid, const nodegraph::NodeLayout*> layouts(allocator_);
    if (auto built = BuildNodeLayoutLookup(read.Layout(), graph_, layouts); !built) {
        return built;
    }

    for (usize index = 0; index < NodeElementCount(); ++index) {
        const GraphNodeElement* element = NodeElementAt(index);
        if (element != nullptr && element->Content().form == GraphNodeForm::Link) {
            // 화살표를 따라다니므로 주석이 데리고 가지 않고, 주석의 크기도 정하지 않는다.
            continue;
        }

        const Optional<Box2<float>> measured =
            element != nullptr ? NodeBounds(element->Content().node) : Optional<Box2<float>>();
        if (!measured) {
            continue;
        }

        const Guid node = element->Content().node;
        const nodegraph::NodeLayout* const* layout = layouts.Find(node);
        const Vec2 at = layout != nullptr ? (*layout)->position : measured->min;
        const Box2<float> box(at, at + measured->Size());
        if (auto pushed = outNodes.TryPushBack(GraphBoxItem{.id = node, .box = box}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::AppendCommentContents(const GraphViewRead& read, OrderedSet<Guid>& nodes,
                                                OrderedSet<Guid>& comments) noexcept {
    Array<GraphBoxItem> nodeItems(allocator_);
    Array<GraphBoxItem> commentItems(allocator_);
    if (auto collected = CollectGraphBoxes(read, nodeItems, commentItems); !collected) {
        return collected;
    }

    // comments에 이미 든 것이 뿌리다. 담는 집합과 따로 두어야 뿌리 차례가 흔들리지 않는다.
    OrderedSet<Guid> roots(allocator_);
    if (auto copied = CopySelectionSet(comments, roots); !copied) {
        return copied;
    }

    return CollectGraphCommentContents(nodeItems.View(), commentItems.View(), roots, nodes,
                                       comments);
}

Result<void> GraphCanvas::CollectMovedPlaces(bool withContents, Array<DragNode>& outNodes,
                                             Array<DragNode>& outComments) noexcept {
    outNodes.Clear();
    outComments.Clear();
    if (model_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    OrderedSet<Guid> nodes(allocator_);
    OrderedSet<Guid> comments(allocator_);
    if (auto copied = CopySelectionSet(selection_, nodes); !copied) {
        return copied;
    }

    if (auto copied = CopySelectionSet(commentSelection_, comments); !copied) {
        return copied;
    }

    if (withContents && !comments.IsEmpty()) {
        if (auto contained = AppendCommentContents(read.Value(), nodes, comments); !contained) {
            return contained;
        }
    }

    if (auto placed = CollectNodePlaces(read.Value(), nodes, outNodes); !placed) {
        return placed;
    }

    for (const nodegraph::CommentBox& comment : CommentsOf(read.Value().Layout(), graph_)) {
        if (!comments.Contains(comment.id)) {
            continue;
        }

        if (auto pushed = outComments.TryPushBack(DragNode{comment.id, comment.position});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::AppendCommentMoves(const GraphViewRead& read,
                                             Span<const DragNode> comments, Vec2 delta,
                                             nodegraph::GraphCommandList& list) noexcept {
    if (comments.IsEmpty()) {
        return Result<void>::Success();
    }

    const Span<const nodegraph::CommentBox> boxes = CommentsOf(read.Layout(), graph_);
    // comments와 문서 주석은 같은 차례다(CollectMovedPlaces). 끄는 동안 사라진 주석은 건너뛴다.
    usize next = 0;
    for (const nodegraph::CommentBox& comment : boxes) {
        usize at = next;
        while (at < comments.Size() && !(comments[at].node == comment.id)) {
            ++at;
        }

        if (at == comments.Size()) {
            continue;
        }

        next = at + 1;

        nodegraph::CommentBox moved(allocator_);
        if (auto copied = nodegraph::CloneCommentBox(comment, moved); !copied) {
            return copied;
        }

        moved.position = comments[at].start + delta;
        if (auto added = list.SetComment(graph_, moved); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::AppendCommentBoxes(const GraphViewRead& read,
                                             Span<const GraphBoxItem> comments,
                                             nodegraph::GraphCommandList& list) noexcept {
    if (comments.IsEmpty()) {
        return Result<void>::Success();
    }

    HashMap<Guid, const nodegraph::CommentBox*> known(allocator_);
    for (const nodegraph::CommentBox& comment : CommentsOf(read.Layout(), graph_)) {
        if (auto inserted = known.Insert(Guid(comment.id), &comment); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    for (const GraphBoxItem& item : comments) {
        const nodegraph::CommentBox* const* found = known.Find(item.id);
        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        nodegraph::CommentBox next(allocator_);
        if (auto copied = nodegraph::CloneCommentBox(**found, next); !copied) {
            return copied;
        }

        next.position = item.box.min;
        next.size = item.box.Size();
        if (auto added = list.SetComment(graph_, next); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::AppendCommentRemovals(Span<const Guid> comments,
                                                nodegraph::GraphCommandList& list) noexcept {
    for (const Guid& comment : comments) {
        if (auto added = list.RemoveComment(graph_, comment); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::CollectSelectionBoxes(Array<Box2<float>>& out) const noexcept {
    for (const Guid& node : selection_) {
        // 아직 재지 않은 노드는 상자가 없다.
        const Optional<Box2<float>> bounds = NodeBounds(node);
        if (!bounds) {
            continue;
        }

        if (auto pushed = out.TryPushBack(*bounds); !pushed) {
            return pushed;
        }
    }

    for (const Guid& comment : commentSelection_) {
        const Optional<Box2<float>> bounds = CommentBounds(comment);
        if (!bounds) {
            continue;
        }

        if (auto pushed = out.TryPushBack(*bounds); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool GraphCanvas::CanCreateComment() const noexcept {
    return EditIdle() && !(graph_ == Guid{});
}

bool GraphCanvas::CreateComment() noexcept {
    return CreateCommentAt(PastePoint());
}

bool GraphCanvas::CreateCommentAt(Vec2 graphPoint, uint32 user) noexcept {
    if (!EditReady("create a comment", true, false) || graph_ == Guid{}) {
        return false;
    }

    nodegraph::GraphIdSource* ids = model_->Ids();
    if (ids == nullptr) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not create a comment; its model has no id source");
        return false;
    }

    // 고른 것을 모두 감싼다(UE GetBoundsForSelectedNodes). 선택이 없으면 graphPoint다.
    Array<Box2<float>> boxes(allocator_);
    Result<void> built = CollectSelectionBoxes(boxes);
    nodegraph::CommentBox comment(allocator_);
    const Box2<float> box = MakeGraphCommentBox(boxes.View(), graphPoint);
    comment.position = box.min;
    comment.size = box.Size();
    comment.color = nodegraph::NewCommentColor;
    nodegraph::GraphCommandList list(allocator_);
    if (built) {
        auto id = ids->Next();
        built = id ? Result<void>::Success() : Result<void>::Failure(id.Error());
        comment.id = id ? id.Value() : Guid{};
    }

    if (built) {
        built = comment.text.TryAssign(nodegraph::NewCommentText);
    }

    if (built) {
        built = list.AddComment(graph_, comment);
    }

    if (!built) {
        Log::Warning(LogGraphView, "A graph canvas could not build a new comment ({Error})",
                     ErrorCodeName(built.Error()));
        return false;
    }

    // 통지 처리기가 모델·그래프를 바꿀 수 있어 쥐고 실행한다.
    const SharedPtr<GraphViewModel> model = model_;
    const Guid target = graph_;
    const GraphEditResult executed =
        model->Execute(list, Text(Loc("GraphView.CreateComment", "Create Comment")));
    if (!executed.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not create a comment ({Error}, issue {Issue})",
                     ErrorCodeName(executed.error), static_cast<uint32>(executed.issue));
        return false;
    }

    if (model_.Get() == model.Get() && graph_ == target) {
        const Guid created[] = {comment.id};
        SetSelection({}, created);
        // 바로 이름을 고친다(GD-V92 — Esc면 "Comment"로 남는다).
        if (model_.Get() == model.Get() && graph_ == target) {
            (void)RenameComment(comment.id, user);
        }
    }

    return true;
}

} // namespace rocks::editor
