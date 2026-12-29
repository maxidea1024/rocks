#include "AnimationGraphPreviewValues.h"

#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.h>

namespace rocks::editor {

namespace animation_graph_preview_values {

// from pool의 이름을 to pool의 같은 이름으로 바꾼다.
Result<Name> MoveName(NamePool& from, NamePool& to, Name name) noexcept {
    if (&from == &to || name.IsNone()) {
        return Result<Name>::Success(name);
    }

    auto text = from.Acquire(name);
    return text ? to.TryIntern(text.Value().View()) : Result<Name>::Failure(text.Error());
}

bool HasName(Span<const AnimationCallValue> items, Name name) noexcept {
    for (const AnimationCallValue& item : items) {
        if (item.name == name) {
            return true;
        }
    }

    return false;
}

bool HasParameter(Span<const AnimationCallValue> items, Name name,
                  AnimationValueType type) noexcept {
    for (const AnimationCallValue& item : items) {
        if (item.name == name && item.type == type) {
            return true;
        }
    }

    return false;
}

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
        auto text = MoveName(target_.from, target_.to, value.name);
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

} // namespace animation_graph_preview_values

AnimationGraphPreviewValues::AnimationGraphPreviewValues(Allocator& allocator) noexcept
    : allocator_(allocator), scopes_(allocator) {
}

Result<void> AnimationGraphPreviewValues::Prepare() noexcept {
    if (!scopes_.IsEmpty()) {
        return Result<void>::Success();
    }

    Scope main(allocator_);
    main.now.isLive = true;
    return scopes_.TryPushBack(Move(main));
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
    for (usize index = MainScope + 1; index < scopes_.Size(); ++index) {
        scopes_[index].wasLive = scopes_[index].now.isLive;
        scopes_[index].now.isLive = false;
    }
}

Result<uint32> AnimationGraphPreviewValues::UseScope(const Call& call) noexcept {
    if (auto prepared = Prepare(); !prepared) {
        return Result<uint32>::Failure(prepared.Error());
    }

    if (call.outer >= scopes_.Size()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 count = static_cast<uint32>(scopes_.Size());
    for (uint32 index = MainScope + 1; index < count; ++index) {
        Scope& scope = scopes_[index];
        if (scope.outer != call.outer || !(scope.node == call.node) ||
            !(scope.graph == call.graph)) {
            continue;
        }

        revision_ += scope.now.path == call.path ? 0 : 1;
        scope.now = {.path = call.path, .isLive = true};
        return Result<uint32>::Success(index);
    }

    Scope scope(allocator_);
    scope.outer = call.outer;
    scope.node = call.node;
    scope.graph = call.graph;
    scope.now = {.path = call.path, .isLive = true};
    auto added = scopes_.TryPushBack(Move(scope));
    return added ? Result<uint32>::Success(count) : Result<uint32>::Failure(added.Error());
}

void AnimationGraphPreviewValues::EndScopes() noexcept {
    for (const Scope& scope : scopes_) {
        if (&scope != &scopes_[MainScope] && scope.now.isLive != scope.wasLive) {
            ++revision_;
            return;
        }
    }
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

// ---- 도는 판 ----

void AnimationGraphPreviewValues::NoteProgram(const ContentHash& program) noexcept {
    using namespace animation_graph_preview_values;
    for (Scope& scope : scopes_) {
        scope.next = scope.now;
        for (Parameter& parameter : scope.parameters) {
            const bool isDeclared =
                HasParameter(scope.declared.View(), parameter.name, parameter.type);
            parameter.nextName = isDeclared ? parameter.name : Name{};
        }
    }

    nextProgram_ = program;
    hasNext_ = true;
}

void AnimationGraphPreviewValues::NotePlayed(const ContentHash& program) noexcept {
    if (!hasNext_ || !(nextProgram_ == program)) {
        return;
    }

    hasNext_ = false;
    bool isChanged = false;
    for (Scope& scope : scopes_) {
        isChanged = isChanged || scope.played.isLive != scope.next.isLive ||
                    !(scope.played.path == scope.next.path);
        scope.played = scope.next;
        for (Parameter& parameter : scope.parameters) {
            isChanged = isChanged || !(parameter.playedName == parameter.nextName);
            parameter.playedName = parameter.nextName;
        }
    }

    revision_ += isChanged ? 1 : 0;
}

bool AnimationGraphPreviewValues::IsPlayed(Name path, Name name,
                                           AnimationValueType type) const noexcept {
    for (const Scope& scope : scopes_) {
        if (!scope.played.isLive || !(scope.played.path == path)) {
            continue;
        }

        for (const Parameter& parameter : scope.parameters) {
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
    animation_graph_preview_values::ListWriter writer(target, allocator_);
    for (const Scope& scope : scopes_) {
        for (const Parameter& parameter : scope.parameters) {
            if (!parameter.isGiven) {
                continue;
            }

            if (scope.played.isLive && !parameter.playedName.IsNone()) {
                if (auto added = writer.Add(scope.played.path, parameter.playedName, parameter.type,
                                            parameter.value);
                    !added) {
                    return added;
                }
            }

            // 도는 판에서 다른 파라미터의 이름이면 그 판이 끝날 때까지 주지 않는다.
            if (scope.now.isLive && !parameter.name.IsNone() &&
                !IsPlayed(scope.now.path, parameter.name, parameter.type)) {
                if (auto added =
                        writer.Add(scope.now.path, parameter.name, parameter.type, parameter.value);
                    !added) {
                    return added;
                }
            }
        }
    }

    writer.Take(out);
    return Result<void>::Success();
}

Result<Name> AnimationGraphPreviewValues::NameIn(const Target& target, Name path, Name name,
                                                 Allocator& allocator) noexcept {
    Name full;
    if (target.isPostProcess) {
        auto root = target.to.TryIntern(AnimationPostProcessPathName);
        if (!root) {
            return root;
        }

        full = root.Value();
    }

    const Name parts[] = {path, name};
    for (const Name part : parts) {
        if (part.IsNone()) {
            continue;
        }

        auto moved = animation_graph_preview_values::MoveName(target.from, target.to, part);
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
