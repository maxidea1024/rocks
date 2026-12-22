#include "LevelViewportPicking.h"

#include "../LevelEditorLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::editor {

namespace {

// 기록 제목이다(UE ViewportSelectionUtilities — 맞은 요소·빈 곳, FrustumSelect/BoxSelect).
constexpr StringView LevelClickElementsTitle = "Clicking on Elements";
constexpr StringView LevelClickBackgroundTitle = "Clicking Background";
constexpr StringView LevelMarqueeTitle = "Marquee Select";

// 사각형 결과의 actor와 그 Spawn 순서다(정렬 키).
struct LevelPickedActor {
    uint64 order = 0;
    ObjectHandle actor;
};

// viewport 물리 픽셀을 출력 픽셀로 바꾼다(42.9절 2 — floor 뒤 [0, 크기 − 1]로 자름).
int32 LevelOutputPixel(double pixel, int32 size) noexcept {
    const double floored = math::Floor(pixel);
    if (floored < 0.0) {
        return 0;
    }

    const double last = static_cast<double>(size - 1);
    return static_cast<int32>(floored > last ? last : floored);
}

} // namespace

LevelViewportPicking::LevelViewportPicking(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

void LevelViewportPicking::Bind(World* world, EditDocument* document,
                                EditCommands* commands) noexcept {
    world_ = world;
    document_ = document;
    commands_ = commands;
    // 옛 World의 요청은 결과가 와도 적용하지 않는다(번호는 이어 쓴다 — 모르는 번호로 버려진다).
    entries_.Clear();
}

void LevelViewportPicking::SetResolver(LevelViewportComponentResolver&& resolver) noexcept {
    resolver_ = Move(resolver);
}

void LevelViewportPicking::SetElementResolver(LevelViewportElementResolver&& resolver) noexcept {
    elementResolver_ = Move(resolver);
}

Result<void> LevelViewportPicking::RequestClick(const EditorViewportClick& click,
                                                IntVec2 viewSize) noexcept {
    if (!IsBound() || viewSize.x <= 0 || viewSize.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LevelViewportPickEntry entry;
    entry.kind = render::EditorPickKind::Point;
    entry.point = IntVec2(LevelOutputPixel(click.pointer.pixel.x, viewSize.x),
                          LevelOutputPixel(click.pointer.pixel.y, viewSize.y));
    entry.button = click.button;
    entry.doubleClick = click.doubleClick;
    entry.modifiers = click.pointer.modifiers;
    return Push(entry);
}

Result<void> LevelViewportPicking::RequestMarquee(const EditorViewportMarquee& marquee) noexcept {
    if (!IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LevelViewportPickEntry entry;
    entry.kind = render::EditorPickKind::Rect;
    entry.rectMin = marquee.start;
    entry.rectMax = marquee.end;
    entry.modifiers = marquee.modifiers;
    entry.orthographic = marquee.orthographic;
    return Push(entry);
}

Result<void> LevelViewportPicking::Push(const LevelViewportPickEntry& entry) noexcept {
    LevelViewportPickEntry numbered = entry;
    numbered.request = nextRequest_;
    numbered.state = LevelViewportPickState::Waiting;
    if (auto pushed = entries_.TryPushBack(numbered); !pushed) {
        return pushed;
    }

    ++nextRequest_;
    return Result<void>::Success();
}

Result<void> LevelViewportPicking::Collect(Array<render::EditorPickRequest>& out) noexcept {
    // 앞 프레임에 실렸지만 받아들여지지 않은 원소는 다시 싣는다(42.9절 3). 이번에 싣지 못하면
    // 대기로 남아야 한다 — 요청 없이 나간 프레임이 보냄으로 적지 않게.
    for (LevelViewportPickEntry& entry : entries_) {
        if (entry.state == LevelViewportPickState::Loaded) {
            entry.state = LevelViewportPickState::Waiting;
        }
    }

    const usize before = out.Size();
    for (const LevelViewportPickEntry& entry : entries_) {
        // 보낸 원소는 결과를 기다린다.
        if (entry.state == LevelViewportPickState::Sent) {
            continue;
        }

        render::EditorPickRequest request;
        request.request = entry.request;
        request.kind = entry.kind;
        request.point = entry.point;
        request.rectMin = entry.rectMin;
        request.rectMax = entry.rectMax;
        if (auto pushed = out.TryPushBack(request); !pushed) {
            // 줄이기는 실패하지 않는다. 원소는 대기로 남는다(다음 프레임에 다시 싣는다).
            (void)out.TryResize(before);
            return pushed;
        }
    }

    for (LevelViewportPickEntry& entry : entries_) {
        if (entry.state == LevelViewportPickState::Waiting) {
            entry.state = LevelViewportPickState::Loaded;
        }
    }

    return Result<void>::Success();
}

void LevelViewportPicking::NoteDrawn() noexcept {
    for (LevelViewportPickEntry& entry : entries_) {
        if (entry.state == LevelViewportPickState::Loaded) {
            entry.state = LevelViewportPickState::Sent;
        }
    }
}

void LevelViewportPicking::DropSent() noexcept {
    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].state != LevelViewportPickState::Sent) {
            entries_[kept++] = entries_[index];
        }
    }

    (void)entries_.TryResize(kept);
}

void LevelViewportPicking::ApplyResult(const render::EditorPickResult& result) noexcept {
    if (result.request <= lastApplied_) {
        // 렌더는 요청 순으로 readback을 내므로 드물다(42.9절 3).
        Log::Debug(LogLevelEditor,
                   "A picking result for request {Request} arrived after a later one and was "
                   "dropped",
                   result.request);
        return;
    }

    usize found = entries_.Size();
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].request == result.request) {
            found = index;
            break;
        }
    }

    if (found == entries_.Size()) {
        // 레벨이 바뀌기 전 요청이거나 이 패널이 모르는 번호다.
        Log::Debug(LogLevelEditor, "A picking result for unknown request {Request} was dropped",
                   result.request);
        return;
    }

    const LevelViewportPickEntry entry = entries_[found];
    // 이 원소와 그보다 앞 번호의 보낸 원소를 뺀다(잃은 결과가 뒤 클릭을 막지 않는다).
    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        const LevelViewportPickEntry& candidate = entries_[index];
        const bool drop =
            candidate.request == entry.request ||
            (candidate.request < entry.request && candidate.state == LevelViewportPickState::Sent);
        if (!drop) {
            entries_[kept++] = candidate;
        }
    }

    (void)entries_.TryResize(kept);
    lastApplied_ = entry.request;
    ++appliedResults_;
    if (result.status == render::EditorPickStatus::Rejected) {
        Log::Debug(LogLevelEditor, "The renderer rejected picking request {Request}",
                   result.request);
        return;
    }

    if (!IsBound()) {
        return;
    }

    if (entry.kind == render::EditorPickKind::Point) {
        ApplyClick(entry, PickPoint(result));
        return;
    }

    Array<ObjectHandle> actors(allocator_);
    if (auto picked = PickRect(result, actors); !picked) {
        Log::Warning(LogLevelEditor, "The marquee selection could not be gathered ({Error})",
                     ErrorCodeName(picked.Error()));
        return;
    }

    ApplyMarquee(entry, actors.View());
}

ObjectHandle LevelViewportPicking::ActorOf(render::RenderInstanceId instance) const noexcept {
    if (instance.IsNull()) {
        return {};
    }

    Optional<ObjectHandle> component;
    if (resolver_.IsBound()) {
        component = resolver_.Execute(instance);
    } else if (const auto* scene = world_->GetSubsystem<RenderSceneSubsystem>(); scene != nullptr) {
        component = scene->FindComponent(instance);
    }

    return OwnerOf(component);
}

ObjectHandle LevelViewportPicking::ActorOfElement(uint64 frame, uint32 element) const noexcept {
    if (element == 0) {
        return {};
    }

    if (elementResolver_.IsBound()) {
        return OwnerOf(elementResolver_.Execute(frame, element));
    }

    const auto* scene = world_->GetSubsystem<RenderSceneSubsystem>();
    return scene != nullptr ? OwnerOf(scene->FindVisualizerComponent(frame, element))
                            : ObjectHandle{};
}

ObjectHandle LevelViewportPicking::OwnerOf(const Optional<ObjectHandle>& component) const noexcept {
    if (!component.HasValue() || component.Value().IsNull()) {
        return {};
    }

    const ObjectHandle actor = world_->GetOwningActor(component.Value());
    // 지워지는 중인 actor는 화면에서 곧 사라진다(Outliner 행과 같다 — 고르지 않는다).
    if (actor.IsNull() || world_->IsPendingDestroy(actor)) {
        return {};
    }

    return actor;
}

ObjectHandle LevelViewportPicking::ActorAt(const render::EditorPickResult& result,
                                           usize cell) const noexcept {
    // 편집 요소 칸은 인스턴스가 null이고 elements에 id가 있다(Renderer 49.8절 5).
    if (!result.instances[cell].IsNull()) {
        return ActorOf(result.instances[cell]);
    }

    return cell < result.elements.Size() ? ActorOfElement(result.frame, result.elements[cell])
                                         : ObjectHandle{};
}

ObjectHandle
LevelViewportPicking::PickPoint(const render::EditorPickResult& result) const noexcept {
    const int64 width = result.size.x;
    const int64 height = result.size.y;
    if (width <= 0 || height <= 0 ||
        result.instances.Size() != static_cast<usize>(width * height)) {
        return {};
    }

    // 자른 영역의 가운데 칸으로 시작한다(UE FViewport::GetHitProxy — actor는 우선순위가 같다).
    const usize center = static_cast<usize>((height / 2) * width + width / 2);
    if (const ObjectHandle actor = ActorAt(result, center); !actor.IsNull()) {
        return actor;
    }

    for (usize cell = 0; cell < result.instances.Size(); ++cell) {
        if (const ObjectHandle actor = ActorAt(result, cell); !actor.IsNull()) {
            return actor;
        }
    }

    return {};
}

Result<void> LevelViewportPicking::PickRect(const render::EditorPickResult& result,
                                            Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    Array<LevelPickedActor> picked(allocator_);
    const auto add = [this, &picked](ObjectHandle actor) noexcept {
        if (actor.IsNull()) {
            return Result<void>::Success();
        }

        const auto order = world_->GetSpawnOrder(actor);
        return picked.TryPushBack(LevelPickedActor{order ? order.Value() : 0, actor});
    };
    for (const render::RenderInstanceId instance : result.instances) {
        if (auto added = add(ActorOf(instance)); !added) {
            return added;
        }
    }

    for (const uint32 element : result.elements) {
        if (auto added = add(ActorOfElement(result.frame, element)); !added) {
            return added;
        }
    }

    // 결과 집합은 순서가 없다 — Spawn 순서로 정한다(마지막 actor가 gizmo 자리라 결정적이어야
    // 한다). 컴포넌트가 여럿 걸린 actor는 정렬 뒤 이웃하므로 하나만 남긴다.
    algo::Sort(picked.View(),
               [](const LevelPickedActor& left, const LevelPickedActor& right) noexcept {
                   return left.order != right.order ? left.order < right.order
                                                    : ObjectHandleLess(left.actor, right.actor);
               });
    for (const LevelPickedActor& entry : picked) {
        if (!out.IsEmpty() && out[out.Size() - 1] == entry.actor) {
            continue;
        }

        if (auto pushed = out.TryPushBack(entry.actor); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void LevelViewportPicking::ApplyClick(const LevelViewportPickEntry& entry,
                                      ObjectHandle actor) noexcept {
    const ObjectHandle one[] = {actor};
    const Span<const ObjectHandle> hit(one, 1);
    const bool control = entry.modifiers.control;
    const bool shift = entry.modifiers.shift;
    // UE ClickElement·ClickBackdrop(42.9절 4 표 — Ctrl이 Shift보다 먼저).
    if (entry.button == EditorViewportButton::Right) {
        if (control || actor.IsNull() || document_->Selection().Contains(actor)) {
            return;
        }

        Select(SelectionMode::Replace, hit, LevelClickElementsTitle);
        return;
    }

    if (entry.doubleClick) {
        if (actor.IsNull()) {
            Select(SelectionMode::Clear, {}, LevelClickBackgroundTitle);
        } else {
            Select(SelectionMode::Replace, hit, LevelClickElementsTitle);
        }

        return;
    }

    if (control) {
        if (!actor.IsNull()) {
            Select(SelectionMode::Toggle, hit, LevelClickElementsTitle);
        }

        return;
    }

    if (actor.IsNull()) {
        Select(SelectionMode::Clear, {}, LevelClickBackgroundTitle);
        return;
    }

    Select(shift ? SelectionMode::Add : SelectionMode::Replace, hit, LevelClickElementsTitle);
}

void LevelViewportPicking::ApplyMarquee(const LevelViewportPickEntry& entry,
                                        Span<const ObjectHandle> actors) noexcept {
    // 직교 Ctrl은 빼기(Shift보다 먼저), Shift는 더하기, 아니면 바꾸기다(원근 Ctrl은 시작 조건 —
    // 42.9절 4).
    if (entry.orthographic && entry.modifiers.control) {
        if (!actors.IsEmpty()) {
            Select(SelectionMode::Remove, actors, LevelMarqueeTitle);
        }

        return;
    }

    if (entry.modifiers.shift) {
        if (!actors.IsEmpty()) {
            Select(SelectionMode::Add, actors, LevelMarqueeTitle);
        }

        return;
    }

    Select(actors.IsEmpty() ? SelectionMode::Clear : SelectionMode::Replace, actors,
           LevelMarqueeTitle);
}

void LevelViewportPicking::Select(SelectionMode mode, Span<const ObjectHandle> handles,
                                  StringView title) noexcept {
    CommandHeader header;
    header.document = document_->Id();
    header.expectedRevision = AnyRevision;
    const CommandResult result =
        commands_->Select(header, SelectionEdit{.mode = mode, .handles = handles}, title);
    if (!result.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The viewport selection could not be changed ({Status}, {Issue})",
                     CommandStatusName(result.status), CommandIssueName(result.issue));
    }
}

} // namespace rocks::editor
