#include "LevelViewportPicking.h"

#include "../LevelEditorLog.h"

#include <World/Actor.generated.h>

#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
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

Optional<EditorPickedItem> FindLevelPickedItem(World& world, render::RenderInstanceId instance,
                                               render::EditorPickInstanceSlot slot) noexcept {
    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    const Optional<ObjectHandle> component =
        scene != nullptr ? scene->FindComponent(instance, slot) : NullOpt;
    if (!component) {
        return NullOpt;
    }

    EditorPickedItem item{*component};
    if (!slot.IsNull()) {
        (void)world.With<InstancedStaticMeshComponent>(
            *component, [&](const InstancedStaticMeshComponent& value) noexcept {
                auto index = value.FindInstance(PrimitiveInstanceId{slot.slot, slot.generation});
                item.instance = index ? index.Value() : -1;
            });
    }

    return item;
}

} // namespace

LevelViewportPicking::LevelViewportPicking(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), selected_(allocator) {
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

void LevelViewportPicking::SetTerrainResolver(LevelViewportTerrainResolver&& resolver) noexcept {
    terrainResolver_ = Move(resolver);
}

void LevelViewportPicking::SetOnPicked(LevelViewportPickedHandler&& handler) noexcept {
    onPicked_ = Move(handler);
}

void LevelViewportPicking::SetOnMenu(LevelViewportMenuHandler&& handler) noexcept {
    onMenu_ = Move(handler);
}

void LevelViewportPicking::ForgetMode() noexcept {
    for (LevelViewportPickEntry& entry : entries_) {
        entry.asksMode = false;
    }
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
    entry.click = click;
    entry.asksMode = true;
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
    ReleaseLoaded();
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

void LevelViewportPicking::ReleaseLoaded() noexcept {
    for (LevelViewportPickEntry& entry : entries_) {
        if (entry.state == LevelViewportPickState::Loaded) {
            entry.state = LevelViewportPickState::Waiting;
        }
    }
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
        if (entry.asksMode && onPicked_.IsBound() &&
            onPicked_.Execute(entry.click, PickItem(result))) {
            return;
        }

        // 묻는 동안 대상이 바뀌었을 수 있다.
        if (IsBound()) {
            ApplyClick(entry, PickPoint(result));
            if (entry.click.button == EditorViewportButton::Right && !entry.modifiers.control &&
                onMenu_.IsBound()) {
                onMenu_.Execute(entry.click, result);
            }
        }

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

LevelViewportPickHit LevelViewportPicking::HitOfInstance(const render::EditorPickResult& result,
                                                         usize cell) const noexcept {
    const render::RenderInstanceId instance = result.instances[cell];
    if (instance.IsNull()) {
        return {};
    }

    const render::EditorPickInstanceSlot slot = cell < result.instanceSlots.Size()
                                                    ? result.instanceSlots[cell]
                                                    : render::EditorPickInstanceSlot{};
    const Optional<EditorPickedItem> item = resolver_.IsBound()
                                                ? resolver_.Execute(instance, slot)
                                                : FindLevelPickedItem(*world_, instance, slot);
    if (!item) {
        return {};
    }

    LevelViewportPickHit hit = HitOfComponent(item->component);
    hit.instance = item->instance;
    return hit;
}

LevelViewportPickHit LevelViewportPicking::HitOfElement(uint64 frame,
                                                        uint32 element) const noexcept {
    if (element == 0) {
        return {};
    }

    if (elementResolver_.IsBound()) {
        return HitOfComponent(elementResolver_.Execute(frame, element));
    }

    const auto* scene = world_->GetSubsystem<RenderSceneSubsystem>();
    return scene != nullptr ? HitOfComponent(scene->FindVisualizerComponent(frame, element))
                            : LevelViewportPickHit{};
}

LevelViewportPickHit
LevelViewportPicking::HitOfTerrain(render::RenderTerrainId terrain) const noexcept {
    if (terrain.IsNull()) {
        return {};
    }

    if (terrainResolver_.IsBound()) {
        return HitOfComponent(terrainResolver_.Execute(terrain));
    }

    const auto* scene = world_->GetSubsystem<RenderSceneSubsystem>();
    return scene != nullptr ? HitOfComponent(scene->FindTerrainComponent(terrain))
                            : LevelViewportPickHit{};
}

LevelViewportPickHit
LevelViewportPicking::HitOfComponent(const Optional<ObjectHandle>& component) const noexcept {
    if (!component.HasValue() || component.Value().IsNull()) {
        return {};
    }

    const ObjectHandle actor = world_->GetOwningActor(component.Value());
    // 지워지는 중인 actor는 화면에서 곧 사라진다(Outliner 행과 같다 — 고르지 않는다).
    if (actor.IsNull() || world_->IsPendingDestroy(actor)) {
        return {};
    }

    LevelViewportPickHit hit;
    hit.picked = world_->IsPendingDestroy(component.Value()) ? ObjectHandle{} : component.Value();
    const auto target =
        world_->With<Actor>(actor, [](Actor& value) noexcept { return value.PickTarget(); });
    if (target && !(target.Value() == actor)) {
        const bool isGone = target.Value().IsNull() || world_->IsPendingDestroy(target.Value());
        hit.actor = isGone ? ObjectHandle{} : target.Value();
        return hit;
    }

    hit.actor = actor;
    hit.component = component.Value();
    return hit;
}

LevelViewportPickHit LevelViewportPicking::HitAt(const render::EditorPickResult& result,
                                                 usize cell) const noexcept {
    // 편집 요소 칸은 인스턴스가 null이고 elements에 id가 있다(Renderer 49.8절 5).
    if (!result.instances[cell].IsNull()) {
        return HitOfInstance(result, cell);
    }

    // 지형 칸도 인스턴스가 null이다(Renderer 45.2.13절).
    if (cell < result.terrains.Size() && !result.terrains[cell].IsNull()) {
        return HitOfTerrain(result.terrains[cell]);
    }

    return cell < result.elements.Size() ? HitOfElement(result.frame, result.elements[cell])
                                         : LevelViewportPickHit{};
}

template <class Visit>
void LevelViewportPicking::VisitPointCells(const render::EditorPickResult& result,
                                           Visit&& visit) noexcept {
    const int64 width = result.size.x;
    const int64 height = result.size.y;
    if (width <= 0 || height <= 0 ||
        result.instances.Size() != static_cast<usize>(width * height)) {
        return;
    }

    // 자른 영역의 가운데 칸으로 시작한다(UE FViewport::GetHitProxy — actor는 우선순위가 같다).
    if (visit(static_cast<usize>((height / 2) * width + width / 2))) {
        return;
    }

    for (usize cell = 0; cell < result.instances.Size(); ++cell) {
        if (visit(cell)) {
            return;
        }
    }
}

LevelViewportPickHit
LevelViewportPicking::PickPoint(const render::EditorPickResult& result) const noexcept {
    LevelViewportPickHit found;
    VisitPointCells(result, [&](usize cell) noexcept {
        const LevelViewportPickHit hit = HitAt(result, cell);
        if (hit.IsEmpty()) {
            return false;
        }

        found = hit;
        return true;
    });
    return found;
}

EditorPickedItem
LevelViewportPicking::PickItem(const render::EditorPickResult& result) const noexcept {
    EditorPickedItem found;
    VisitPointCells(result, [&](usize cell) noexcept {
        const LevelViewportPickHit hit = HitAt(result, cell);
        if (!hit.picked.IsNull()) {
            found = {hit.picked, hit.instance};
            return true;
        }

        return cell < result.instanceSlots.Size() && !result.instanceSlots[cell].IsNull();
    });
    return found;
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
    // 묶음은 보인 자리마다 같은 id가 이어서 온다. 하나가 맞으면 나머지는 보지 않는다.
    render::RenderInstanceId lastHit;
    for (usize cell = 0; cell < result.instances.Size(); ++cell) {
        if (!lastHit.IsNull() && result.instances[cell] == lastHit) {
            continue;
        }

        const ObjectHandle actor = HitOfInstance(result, cell).actor;
        if (auto added = add(actor); !added) {
            return added;
        }

        lastHit = actor.IsNull() ? render::RenderInstanceId{} : result.instances[cell];
    }

    for (const uint32 element : result.elements) {
        if (auto added = add(HitOfElement(result.frame, element).actor); !added) {
            return added;
        }
    }

    for (const render::RenderTerrainId terrain : result.terrains) {
        if (auto added = add(HitOfTerrain(terrain).actor); !added) {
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
                                      const LevelViewportPickHit& hit) noexcept {
    if (auto read = selected_.Read(*world_, document_->Selection().Elements()); !read) {
        Log::Warning(LogLevelEditor, "The viewport click could not read the selection ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    // 맞은 것 가운데 고를 것이다(47.1절 — UE GetSelectionElementStatic): 그 Actor만 골라져 있고,
    // 고른 컴포넌트가 없으면 두 번 누르기, 있으면 한 번 누르기일 때 컴포넌트다.
    const bool componentsSelected = !selected_.Components().IsEmpty();
    const bool pickComponent =
        selected_.IsOnlyActor(hit.actor) && componentsSelected != entry.click.doubleClick;
    const ObjectHandle target = pickComponent ? hit.component : hit.actor;
    // 컴포넌트를 고르면 소유 Actor가 늘 함께다(47.1절 — UE SelectComponentElement).
    const ObjectHandle withOwner[] = {hit.actor, hit.component};
    const Span<const ObjectHandle> whole(withOwner, pickComponent ? 2u : 1u);
    const Span<const ObjectHandle> one(&target, 1);
    const bool control = entry.modifiers.control;
    const bool shift = entry.modifiers.shift;
    // UE ClickElement·ClickBackdrop(42.9절 4 표 — Ctrl이 Shift보다 먼저).
    if (entry.click.button == EditorViewportButton::Right) {
        if (control || hit.IsEmpty() || selected_.Contains(target)) {
            return;
        }

        Select(SelectionMode::Replace, whole, LevelClickElementsTitle);
        return;
    }

    if (hit.IsEmpty()) {
        // Ctrl로 빈 곳을 누르면 그대로다(두 번 누르기는 수정키를 보지 않는다).
        if (entry.click.doubleClick || !control) {
            Select(SelectionMode::Clear, {}, LevelClickBackgroundTitle);
        }

        return;
    }

    // 컴포넌트가 골라진 채 Actor를 누르면 Ctrl·Shift도 그냥 누르기다(47.1절 — UE
    // AllowSelectionModifiers).
    const bool modifiers = !entry.click.doubleClick && (pickComponent || !componentsSelected);
    if (modifiers && control) {
        Select(SelectionMode::Toggle, one, LevelClickElementsTitle);
        return;
    }

    if (modifiers && shift) {
        Select(SelectionMode::Add, one, LevelClickElementsTitle);
        return;
    }

    Select(SelectionMode::Replace, whole, LevelClickElementsTitle);
}

void LevelViewportPicking::RemoveMarquee(Span<const ObjectHandle> actors) noexcept {
    // 빼는 Actor의 고른 컴포넌트도 함께 뺀다(컴포넌트만 남으면 소유 Actor가 없는 선택이 된다).
    HashSet<ObjectHandle> removed(allocator_);
    Array<ObjectHandle> handles(allocator_);
    Result<void> gathered = selected_.Read(*world_, document_->Selection().Elements());
    for (usize index = 0; gathered && index < actors.Size(); ++index) {
        gathered = handles.TryPushBack(actors[index]);
        if (gathered) {
            if (auto added = removed.Add(actors[index]); !added) {
                gathered = Result<void>::Failure(added.Error());
            }
        }
    }

    const Span<const ObjectHandle> components = selected_.Components();
    for (usize index = 0; gathered && index < components.Size(); ++index) {
        if (removed.Contains(world_->GetOwningActor(components[index]))) {
            gathered = handles.TryPushBack(components[index]);
        }
    }

    if (!gathered) {
        Log::Warning(LogLevelEditor, "The marquee selection could not be gathered ({Error})",
                     ErrorCodeName(gathered.Error()));
        return;
    }

    Select(SelectionMode::Remove, handles.View(), LevelMarqueeTitle);
}

void LevelViewportPicking::ApplyMarquee(const LevelViewportPickEntry& entry,
                                        Span<const ObjectHandle> actors) noexcept {
    // 직교 Ctrl은 빼기(Shift보다 먼저), Shift는 더하기, 아니면 바꾸기다(원근 Ctrl은 시작 조건 —
    // 42.9절 4).
    if (entry.orthographic && entry.modifiers.control) {
        if (!actors.IsEmpty()) {
            RemoveMarquee(actors);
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
