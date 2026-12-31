#include "AnimationGraphPreviewValues.h"

#include <AnimationGraph/AnimationPathTarget.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.h>

// 도는 판의 이름과 자리, 컴포넌트에 줄 목록이다(Docs/Design/AnimationGraph 23.6, 27.4절).
namespace rocks::editor {

namespace animation_graph_preview_values_played {

// 컴포넌트에 줄 목록을 만든다.
class ListWriter {
public:
    ListWriter(const AnimationGraphPreviewValues::Target& target, Allocator& allocator) noexcept
        : target_(target), allocator_(allocator), written_(allocator) {
    }

    // path와 name은 문서의 pool 것이다.
    Result<void> Add(Name path, Name name, AnimationValueType type,
                     const AnimationGraphValue& value) noexcept {
        auto full = AnimationGraphPreviewValues::NameIn(target_, path, name, allocator_);
        auto text = AnimationGraphPreviewValues::MoveName(target_.from, target_.to, value.name);
        if (!full || !text) {
            return Result<void>::Failure(!full ? full.Error() : text.Error());
        }

        for (const AnimationGraphParameterValue& item : written_) {
            if (item.name == full.Value() && item.type == type) {
                return Result<void>::Success();
            }
        }

        AnimationGraphParameterValue given;
        given.name = full.Value();
        given.type = type;
        given.value = value;
        given.value.name = text.Value();
        return written_.TryPushBack(Move(given));
    }

    void Take(Array<AnimationGraphParameterValue>& out) noexcept {
        out = Move(written_);
    }

private:
    const AnimationGraphPreviewValues::Target& target_;
    Allocator& allocator_;
    Array<AnimationGraphParameterValue> written_;
};

bool IsHeld(Span<const AnimationGraphHeldLayer> held, const AnimationGraphLayerPlace& place,
            AssetId graph) noexcept {
    for (const AnimationGraphHeldLayer& layer : held) {
        if (layer.place == place && layer.graph == graph) {
            return true;
        }
    }

    return false;
}

} // namespace animation_graph_preview_values_played

// ---- 판의 이름 ----

bool AnimationGraphPreviewValues::IsDeclared(const Scope& scope,
                                             const Parameter& parameter) noexcept {
    for (const AnimationCallValue& item : scope.declared) {
        if (item.name == parameter.name && item.type == parameter.type) {
            return true;
        }
    }

    return false;
}

uint32 AnimationGraphPreviewValues::ProgramScope(uint32 scope) const noexcept {
    while (scope != MainScope && !scopes_[scope].isSeparate) {
        scope = slots_[scopes_[scope].slot].place.outer;
    }

    return scope;
}

void AnimationGraphPreviewValues::NoteProgram(const ContentHash& program, uint32 scope) noexcept {
    if (scope >= scopes_.Size()) {
        return;
    }

    for (Slot& slot : slots_) {
        if (ProgramScope(slot.place.outer) != scope) {
            continue;
        }

        // 다른 그래프를 고른 동안 트리는 기본 그래프를 읽지 않는다. 그 안의 노드는 문서에서 사라진
        // 것이 아니므로 앞서 본 것을 둔다.
        bool isUnread = false;
        for (uint32 outer = slot.place.outer; outer != scope && !isUnread;) {
            const Slot& caller = slots_[scopes_[outer].slot];
            isUnread = caller.now.scope == outer && caller.chosen != MainScope;
            outer = caller.place.outer;
        }

        if (!isUnread) {
            slot.next = slot.now;
        }
    }

    for (uint32 index = 0; index < scopes_.Size(); ++index) {
        if (ProgramScope(index) != scope) {
            continue;
        }

        for (Parameter& parameter : scopes_[index].parameters) {
            parameter.nextName = IsDeclared(scopes_[index], parameter) ? parameter.name : Name{};
        }
    }

    scopes_[scope].program = program;
    scopes_[scope].hasNext = true;
}

void AnimationGraphPreviewValues::NotePlayed(const ContentHash& program, uint32 scope) noexcept {
    if (scope >= scopes_.Size() || !scopes_[scope].hasNext ||
        !(*scopes_[scope].program == program)) {
        return;
    }

    scopes_[scope].hasNext = false;
    bool isMoved = false;
    for (Slot& slot : slots_) {
        if (ProgramScope(slot.place.outer) != scope) {
            continue;
        }

        isMoved = isMoved || !(slot.played == slot.next);
        slot.played = slot.next;
        if (slot.played.scope == MainScope) {
            // 노드가 사라진 판에서는 컴포넌트도 고른 것을 쓰지 않는다.
            slot.shown = MainScope;
        }
    }

    bool isRenamed = false;
    for (uint32 index = 0; index < scopes_.Size(); ++index) {
        if (ProgramScope(index) != scope) {
            continue;
        }

        for (Parameter& parameter : scopes_[index].parameters) {
            isRenamed = isRenamed || !(parameter.playedName == parameter.nextName);
            parameter.playedName = parameter.nextName;
        }
    }

    revision_ += isMoved || isRenamed ? 1 : 0;
    placeRevision_ += isMoved ? 1 : 0;
}

Optional<ContentHash> AnimationGraphPreviewValues::ProgramOf(uint32 scope) const noexcept {
    return scope < scopes_.Size() ? scopes_[scope].program : Optional<ContentHash>();
}

// ---- 고른 레이어 ----

Result<void>
AnimationGraphPreviewValues::CollectPlayed(NamePool& names,
                                           Span<const AnimationGraphHeldLayer> held,
                                           Array<AnimationGraphPlayedCall>& out) const noexcept {
    using namespace animation_graph_preview_values_played;
    // 묶음마다 도는 자리와, 새로 넣는 그래프의 것인지다.
    struct Visit {
        Name path;
        bool isLive = false;
        bool isNew = false;
    };

    Array<Visit> visits(allocator_);
    if (auto sized = visits.TryResize(scopes_.Size()); !sized) {
        return sized;
    }

    if (!visits.IsEmpty()) {
        visits[MainScope].isLive = true;
    }

    Array<AnimationGraphPlayedCall> calls(allocator_);
    for (const Slot& slot : slots_) {
        const Visit outer = visits[slot.place.outer];
        const CallState& state = outer.isNew ? slot.now : slot.played;
        if (!outer.isLive || state.scope == MainScope) {
            continue;
        }

        const auto path = JoinAnimationPath(names, allocator_, outer.path, state.name);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        if (IsReplaced(slot)) {
            if (auto added = calls.TryPushBack({.place = slot.place,
                                                .path = path.Value(),
                                                .isLayer = slot.isLayer,
                                                .shown = slot.shown,
                                                .isNew = outer.isNew});
                !added) {
                return added;
            }

            continue;
        }

        // 문서에서 지운 노드는 새 판이 돌 때까지 지금의 것을 둔다.
        const uint32 chosen = slot.now.scope != MainScope ? slot.chosen : slot.shown;
        const AssetId graph = chosen != MainScope ? scopes_[chosen].graph : AssetId{};
        const uint32 shown = IsHeld(held, slot.place, graph) ? slot.shown : chosen;
        const bool putsGraph = shown != MainScope && (outer.isNew || shown != slot.shown);
        const uint32 scope = shown != MainScope ? shown : state.scope;
        visits[scope] = {.path = path.Value(), .isLive = true, .isNew = outer.isNew || putsGraph};
        if (auto added = calls.TryPushBack({.place = slot.place,
                                            .path = path.Value(),
                                            .isLayer = slot.isLayer,
                                            .graph = graph,
                                            .chosen = chosen,
                                            .shown = shown,
                                            .isNew = outer.isNew,
                                            .putsGraph = putsGraph});
            !added) {
            return added;
        }
    }

    out = Move(calls);
    return Result<void>::Success();
}

void AnimationGraphPreviewValues::ShowPlayed(Span<const AnimationGraphPlayedCall> calls) noexcept {
    bool isChanged = false;
    for (const AnimationGraphPlayedCall& call : calls) {
        const uint32 index = FindSlot(call.place);
        if (index == slots_.Size()) {
            continue;
        }

        Slot& slot = slots_[index];
        isChanged = isChanged || slot.shown != call.shown || call.isNew || call.putsGraph;
        slot.shown = call.shown;
        if (call.isNew) {
            slot.played = slot.now;
        }

        if (!call.isNew && !call.putsGraph) {
            continue;
        }

        Scope& scope = scopes_[call.shown != MainScope ? call.shown : slot.played.scope];
        for (Parameter& parameter : scope.parameters) {
            parameter.playedName = IsDeclared(scope, parameter) ? parameter.name : Name{};
        }
    }

    revision_ += isChanged ? 1 : 0;
    placeRevision_ += isChanged ? 1 : 0;
}

void AnimationGraphPreviewValues::ShowLayer(const AnimationGraphLayerPlace& place,
                                            AssetId playing) noexcept {
    const uint32 index = FindSlot(place);
    if (index == slots_.Size() || playing.IsNull()) {
        return;
    }

    Slot& slot = slots_[index];
    const bool isDefault =
        slot.played.scope != MainScope && scopes_[slot.played.scope].graph == playing;
    uint32 shown = isDefault ? MainScope : slot.shown;
    for (uint32 scope = MainScope + 1; !isDefault && scope < scopes_.Size(); ++scope) {
        const Scope& item = scopes_[scope];
        if (item.slot == index && item.isSeparate && item.graph == playing) {
            shown = scope;
        }
    }

    if (shown != slot.shown) {
        slot.shown = shown;
        ++revision_;
        ++placeRevision_;
    }
}

void AnimationGraphPreviewValues::ForgetLayers() noexcept {
    for (Slot& slot : slots_) {
        slot.shown = MainScope;
    }

    ++revision_;
    ++placeRevision_;
}

void AnimationGraphPreviewValues::SetReplaced(
    const Optional<AnimationGraphLayerPlace>& place) noexcept {
    if (place == replaced_) {
        return;
    }

    replaced_ = place;
    for (Slot& slot : slots_) {
        if (IsReplaced(slot)) {
            // 거두면 고른 그래프를 처음부터 다시 넣는다.
            slot.shown = MainScope;
        }
    }

    ++revision_;
    ++placeRevision_;
}

// ---- 컴포넌트에 줄 목록 ----

Result<void> AnimationGraphPreviewValues::FindPaths(NamePool& names, bool isPlayed,
                                                    Array<Reach>& out) const noexcept {
    if (auto sized = out.TryResize(scopes_.Size()); !sized) {
        return sized;
    }

    if (!out.IsEmpty()) {
        out[MainScope].isLive = true;
    }

    // 바깥 묶음의 노드가 늘 앞에 있다.
    for (const Slot& slot : slots_) {
        const Reach outer = out[slot.place.outer];
        const CallState& state = isPlayed ? slot.played : slot.now;
        if (!outer.isLive || state.scope == MainScope || IsReplaced(slot)) {
            continue;
        }

        const auto path = JoinAnimationPath(names, allocator_, outer.path, state.name);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        const uint32 chosen = isPlayed ? slot.shown : slot.chosen;
        out[chosen != MainScope ? chosen : state.scope] = {.path = path.Value(), .isLive = true};
    }

    return Result<void>::Success();
}

bool AnimationGraphPreviewValues::IsPlayed(Span<const Reach> played, Name path, Name name,
                                           AnimationValueType type) const noexcept {
    for (usize index = 0; index < scopes_.Size(); ++index) {
        if (!played[index].isLive || !(played[index].path == path)) {
            continue;
        }

        for (const Parameter& parameter : scopes_[index].parameters) {
            if (parameter.playedName == name && parameter.type == type) {
                return true;
            }
        }
    }

    return false;
}

Result<void>
AnimationGraphPreviewValues::Write(const Target& target,
                                   Array<AnimationGraphParameterValue>& out) const noexcept {
    Array<Reach> played(allocator_);
    Array<Reach> now(allocator_);
    Result<void> found = FindPaths(target.from, true, played);
    found = found ? FindPaths(target.from, false, now) : Move(found);
    if (!found) {
        return found;
    }

    const Array<Reach>& reached = played;
    animation_graph_preview_values_played::ListWriter writer(target, allocator_);
    for (usize index = 0; index < scopes_.Size(); ++index) {
        for (const Parameter& parameter : scopes_[index].parameters) {
            if (!parameter.isGiven) {
                continue;
            }

            if (played[index].isLive && !parameter.playedName.IsNone()) {
                if (auto added = writer.Add(played[index].path, parameter.playedName,
                                            parameter.type, parameter.value);
                    !added) {
                    return added;
                }
            }

            // 도는 판에서 다른 파라미터의 이름이면 그 판이 끝날 때까지 주지 않는다.
            if (now[index].isLive && !parameter.name.IsNone() &&
                !IsPlayed(reached.View(), now[index].path, parameter.name, parameter.type)) {
                if (auto added = writer.Add(now[index].path, parameter.name, parameter.type,
                                            parameter.value);
                    !added) {
                    return added;
                }
            }
        }
    }

    writer.Take(out);
    return Result<void>::Success();
}

Result<Name> AnimationGraphPreviewValues::MoveName(NamePool& from, NamePool& to,
                                                   Name name) noexcept {
    if (&from == &to || name.IsNone()) {
        return Result<Name>::Success(name);
    }

    auto text = from.Acquire(name);
    return text ? to.TryIntern(text.Value().View()) : Result<Name>::Failure(text.Error());
}

Result<Name> AnimationGraphPreviewValues::NameIn(const Target& target, Name path, Name name,
                                                 Allocator& allocator) noexcept {
    Name full = target.outer;
    const Name parts[] = {path, name};
    for (const Name part : parts) {
        if (part.IsNone()) {
            continue;
        }

        auto moved = MoveName(target.from, target.to, part);
        if (!moved) {
            return moved;
        }

        auto joined = JoinAnimationPath(target.to, allocator, full, moved.Value());
        if (!joined) {
            return joined;
        }

        full = joined.Value();
    }

    return Result<Name>::Success(full);
}

} // namespace rocks::editor
