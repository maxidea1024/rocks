#include "AnimationGraphPreviewValues.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 준 값과 문서를 따라가는 일이다. 도는 판은 AnimationGraphPreviewValuesPlayed.cpp에 있다.
namespace rocks::editor {

namespace animation_graph_preview_values {

bool HasName(Span<const AnimationCallValue> items, Name name) noexcept {
    for (const AnimationCallValue& item : items) {
        if (item.name == name) {
            return true;
        }
    }

    return false;
}

} // namespace animation_graph_preview_values

AnimationGraphPreviewValues::AnimationGraphPreviewValues(Allocator& allocator) noexcept
    : allocator_(allocator), scopes_(allocator), slots_(allocator) {
}

Result<void> AnimationGraphPreviewValues::Prepare() noexcept {
    if (!scopes_.IsEmpty()) {
        return Result<void>::Success();
    }

    return scopes_.TryPushBack(Scope(allocator_));
}

const AnimationGraphPreviewValues::Parameter*
AnimationGraphPreviewValues::FindParameter(uint32 scope, Name name,
                                           AnimationValueType type) const noexcept {
    if (scope >= scopes_.Size() || name.IsNone()) {
        return nullptr;
    }

    for (const Parameter& parameter : scopes_[scope].parameters) {
        if (parameter.name == name && parameter.type == type) {
            return &parameter;
        }
    }

    return nullptr;
}

AnimationGraphPreviewValues::Parameter*
AnimationGraphPreviewValues::FindParameter(uint32 scope, Name name,
                                           AnimationValueType type) noexcept {
    const AnimationGraphPreviewValues& self = *this;
    return const_cast<Parameter*>(self.FindParameter(scope, name, type));
}

Result<AnimationGraphPreviewValues::Parameter*>
AnimationGraphPreviewValues::Require(Scope& scope, Name name, AnimationValueType type) noexcept {
    using Found = Result<Parameter*>;
    for (Parameter& parameter : scope.parameters) {
        if (parameter.name == name && parameter.type == type) {
            return Found::Success(&parameter);
        }
    }

    Parameter made;
    made.name = name;
    made.type = type;
    auto added = scope.parameters.TryPushBack(made);
    return added ? Found::Success(&scope.parameters.Last()) : Found::Failure(added.Error());
}

Result<void> AnimationGraphPreviewValues::Set(Name name, AnimationValueType type,
                                              const AnimationGraphValue& value,
                                              uint32 scope) noexcept {
    if (name.IsNone() || !math::IsFinite(value.x) || !math::IsFinite(value.y) ||
        !math::IsFinite(value.z)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto prepared = Prepare(); !prepared) {
        return prepared;
    }

    if (scope >= scopes_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto parameter = Require(scopes_[scope], name, type);
    if (!parameter) {
        return Result<void>::Failure(parameter.Error());
    }

    parameter.Value()->value = value;
    parameter.Value()->isGiven = true;
    ++revision_;
    return Result<void>::Success();
}

void AnimationGraphPreviewValues::Reset(Name name, AnimationValueType type, uint32 scope) noexcept {
    Parameter* const parameter = FindParameter(scope, name, type);
    if (parameter != nullptr && parameter->isGiven) {
        parameter->isGiven = false;
        ++revision_;
    }
}

const AnimationGraphValue* AnimationGraphPreviewValues::Find(Name name, AnimationValueType type,
                                                             uint32 scope) const noexcept {
    const Parameter* const parameter = FindParameter(scope, name, type);
    return parameter != nullptr && parameter->isGiven ? &parameter->value : nullptr;
}

// ---- 문서를 따라가기 ----

void AnimationGraphPreviewValues::BeginScopes() noexcept {
    for (Slot& slot : slots_) {
        slot.before = slot.now;
        slot.chosenBefore = slot.chosen;
        slot.now.scope = MainScope;
        slot.chosen = MainScope;
    }
}

uint32 AnimationGraphPreviewValues::FindSlot(const AnimationGraphLayerPlace& place) const noexcept {
    uint32 index = 0;
    while (index < slots_.Size() && !(slots_[index].place == place)) {
        ++index;
    }

    return index;
}

Result<uint32> AnimationGraphPreviewValues::RequireScope(uint32 slot, AssetId graph,
                                                         bool isSeparate) noexcept {
    const uint32 count = static_cast<uint32>(scopes_.Size());
    for (uint32 index = MainScope + 1; index < count; ++index) {
        const Scope& scope = scopes_[index];
        if (scope.slot == slot && scope.graph == graph && scope.isSeparate == isSeparate) {
            return Result<uint32>::Success(index);
        }
    }

    Scope scope(allocator_);
    scope.slot = slot;
    scope.graph = graph;
    scope.isSeparate = isSeparate;
    auto added = scopes_.TryPushBack(Move(scope));
    return added ? Result<uint32>::Success(count) : Result<uint32>::Failure(added.Error());
}

Result<uint32> AnimationGraphPreviewValues::UseScope(const Call& call) noexcept {
    if (auto prepared = Prepare(); !prepared) {
        return Result<uint32>::Failure(prepared.Error());
    }

    if (call.outer >= scopes_.Size()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const AnimationGraphLayerPlace place{.outer = call.outer, .node = call.node};
    const uint32 index = FindSlot(place);
    if (index == slots_.Size()) {
        Slot slot;
        slot.place = place;
        if (auto added = slots_.TryPushBack(slot); !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    const auto called = RequireScope(index, call.graph, false);
    if (!called) {
        return Result<uint32>::Failure(called.Error());
    }

    uint32 chosen = MainScope;
    if (call.isLayer && !call.chosen.IsNull() && !(call.chosen == call.graph)) {
        const auto separate = RequireScope(index, call.chosen, true);
        if (!separate) {
            return Result<uint32>::Failure(separate.Error());
        }

        chosen = separate.Value();
    }

    Slot& slot = slots_[index];
    slot.isLayer = call.isLayer;
    slot.now = {.name = call.name, .scope = called.Value()};
    slot.chosen = chosen;
    return Result<uint32>::Success(chosen != MainScope ? chosen : called.Value());
}

void AnimationGraphPreviewValues::EndScopes() noexcept {
    for (const Slot& slot : slots_) {
        // 없어진 노드의 이름은 견줄 것이 아니다.
        const bool isGone = slot.now.scope == MainScope && slot.before.scope == MainScope;
        if (!isGone && (!(slot.now == slot.before) || slot.chosen != slot.chosenBefore)) {
            ++revision_;
            ++placeRevision_;
            return;
        }
    }
}

uint32 AnimationGraphPreviewValues::FirstScope(uint32 scope) const noexcept {
    for (uint32 index = MainScope + 1; index < scope && scope < scopes_.Size(); ++index) {
        if (scopes_[index].slot == scopes_[scope].slot) {
            return index;
        }
    }

    return scope;
}

void AnimationGraphPreviewValues::Rename(Scope& scope, Name from, Name to,
                                         AnimationValueType type) noexcept {
    for (Parameter& parameter : scope.parameters) {
        // 다른 타입으로 준 값은 둔다. 타입을 바꾸고 이름도 바꾼 것을 차례로 실행 취소하면 돌아온다.
        if (parameter.type != type) {
            continue;
        }

        if (parameter.name == from) {
            parameter.name = to;
        } else if (parameter.name == to) {
            // 앞서 지운 파라미터다. 앞의 판이 돌고 있으면 그 이름으로는 아직 값을 받는다.
            parameter.name = {};
        }
    }

    ++revision_;
}

Result<void> AnimationGraphPreviewValues::Follow(Span<const AnimationCallValue> parameters,
                                                 uint32 scope) noexcept {
    using namespace animation_graph_preview_values;
    if (auto prepared = Prepare(); !prepared) {
        return prepared;
    }

    if (scope >= scopes_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Scope& followed = scopes_[scope];
    const Array<AnimationCallValue>& before = followed.declared;
    usize changes = 0;
    usize renamed = 0;
    if (followed.hasDeclared && parameters.Size() == before.Size()) {
        for (usize index = 0; index < parameters.Size(); ++index) {
            const bool isGone = !HasName(parameters, before[index].name);
            const bool isNew = !HasName(before.View(), parameters[index].name);
            if (!isGone && !isNew) {
                continue;
            }

            // 같은 자리에서 사라지고 생겨야 이름을 바꾼 것이다.
            changes += isGone && isNew && before[index].type == parameters[index].type ? 1 : 2;
            renamed = index;
        }
    }

    if (changes == 1) {
        Rename(followed, before[renamed].name, parameters[renamed].name, parameters[renamed].type);
    }

    followed.hasDeclared = false;
    followed.declared.Clear();
    for (const AnimationCallValue& parameter : parameters) {
        if (parameter.name.IsNone()) {
            continue;
        }

        if (auto known = Require(followed, parameter.name, parameter.type); !known) {
            return Result<void>::Failure(known.Error());
        }
    }

    if (auto seen = followed.declared.TryAppend(parameters); !seen) {
        return seen;
    }

    followed.hasDeclared = true;
    return Result<void>::Success();
}

} // namespace rocks::editor
