#include "LevelScriptUses.h"

#include "../LevelEditorLog.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EntityReferenceRead.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ReflectionText/TextVisit.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_script_uses_file {

namespace {

using ActorSet = HashSet<ObjectHandle>;

// 값이 있는 묶음이다. 배열과 Map의 원소는 필드의 경로 단계에 순번이나 키를 더한 자리다.
enum class UseContainer : uint8 {
    None,
    Array,
    Map
};

// 지나는 필드 하나다. 그 값이 끝나면 내려간다.
struct UseFrame {
    // 이 필드 값의 타입이다. 배열·Map·Optional이면 원소의 타입이다. InstancedStruct면 담긴
    // 타입이다.
    TypeId type{};
    UseContainer container = UseContainer::None;
    // 이 필드 안에서 열린 묶음(struct·배열·집합·Map)의 수다.
    uint32 open = 0;
    // 이 필드의 키를 두기 전의 키 수와 키 byte 수다.
    usize keys = 0;
    usize keyBytes = 0;
};

// 키의 종류와 byte의 자리다. byte 배열이 자라면 주소가 바뀌므로 다 모은 뒤에 PathKey로 바꾼다.
struct UseKey {
    ValueKind kind = ValueKind::Opaque;
    usize offset = 0;
    usize size = 0;
};

// 객체 하나의 값을 지나며 자리를 모은다. 객체 참조는 바로 가려내고, SoftEntityId는 경로만
// 모은다(순회가 끝난 뒤에 푼다).
class LevelScriptUseVisitor final : public reflection_text::ValueVisitor {
public:
    LevelScriptUseVisitor(World& world, const ActorSet& actors, ObjectHandle object,
                          Array<LevelScriptUse>& out) noexcept
        : world_(world), actors_(actors), object_(object), out_(out), field_(out.GetAllocator()),
          frames_(out.GetAllocator()), steps_(out.GetAllocator()), keys_(out.GetAllocator()),
          keyBytes_(out.GetAllocator()) {
    }

    Result<void> BeginStruct() noexcept override {
        if (frames_.IsEmpty()) {
            // 객체 자신이다.
            return Result<void>::Success();
        }

        ++Top().open;
        return Top().type == GeneratedType<SoftEntityId>::Id() ? AddSaved()
                                                               : Result<void>::Success();
    }

    Result<void> EndStruct() noexcept override {
        Close();
        return Result<void>::Success();
    }

    Result<void> Field(StringView name, const FieldSchema& field, uint32) noexcept override {
        if (frames_.IsEmpty()) {
            if (auto named = field_.TryAssign(name); !named) {
                return named;
            }
        }

        const bool holdsElements = field.element.kind != ValueKind::Opaque;
        auto entered = steps_.TryPushBack(PathStep{field.id});
        if (entered) {
            entered =
                frames_.TryPushBack({.type = holdsElements ? field.element.type : field.value.type,
                                     .keys = keys_.Size(),
                                     .keyBytes = keyBytes_.Size()});
        }

        return entered;
    }

    bool WantsValue() noexcept override {
        if (!frames_.IsEmpty() && Top().container == UseContainer::Array) {
            PathStep& step = steps_[steps_.Size() - 1];
            step.index = step.selector == PathSelector::Index ? step.index + 1 : 0;
            step.selector = PathSelector::Index;
        }

        return true;
    }

    Result<void> Value(const FieldValue& value) noexcept override {
        const bool isReference = value.kind == ValueKind::ObjectReference ||
                                 value.kind == ValueKind::WeakObjectReference;
        Result<void> added = isReference ? AddReference(value.reference) : Result<void>::Success();
        LeaveIfDone();
        return added;
    }

    Result<void> Absent() noexcept override {
        LeaveIfDone();
        return Result<void>::Success();
    }

    Result<void> Bytes(Span<const uint8>) noexcept override {
        LeaveIfDone();
        return Result<void>::Success();
    }

    Result<void> BeginArray(usize) noexcept override {
        Open(UseContainer::Array);
        return Result<void>::Success();
    }

    Result<void> EndArray() noexcept override {
        Close();
        return Result<void>::Success();
    }

    Result<void> BeginSet(usize) noexcept override {
        // Set의 원소는 키이고 참조가 될 수 없다.
        Open(UseContainer::None);
        return Result<void>::Success();
    }

    Result<void> EndSet() noexcept override {
        Close();
        return Result<void>::Success();
    }

    Result<void> BeginMap(usize) noexcept override {
        Open(UseContainer::Map);
        return Result<void>::Success();
    }

    Result<void> MapKey(const FieldValue& key) noexcept override {
        DropKeys(Top());
        const usize offset = keyBytes_.Size();
        auto kept =
            AppendValuePathKey(world_.Objects().Names(), out_.GetAllocator(), key, keyBytes_);
        if (!kept) {
            return kept;
        }

        PathStep& step = steps_[steps_.Size() - 1];
        step.index = static_cast<uint32>(keys_.Size());
        step.selector = PathSelector::Key;
        return keys_.TryPushBack({key.kind, offset, keyBytes_.Size() - offset});
    }

    Result<void> EndMap() noexcept override {
        Close();
        return Result<void>::Success();
    }

    Result<void> Instanced(TypeId type, StringView) noexcept override {
        Top().type = type;
        return Result<void>::Success();
    }

    // 모은 SoftEntityId를 풀어, 찾는 Actor가 아닌 것과 읽지 못한 것을 뺀다. 읽지 못한 것이 있으면
    // 첫 오류를 돌려준다. 순회가 끝난 뒤에 부른다. first부터가 이 객체의 것이다.
    Result<void> ResolveSaved(usize first) noexcept {
        auto resolved = Result<void>::Success();
        for (usize index = out_.Size(); index-- > first;) {
            LevelScriptUse& use = out_[index];
            if (!use.isSaved) {
                continue;
            }

            auto actor = ReadReferencedActor(world_, object_, use.Path(), out_.GetAllocator());
            if (!actor && resolved) {
                resolved = Result<void>::Failure(actor.Error());
            }

            use.actor = actor ? FindActor(actor.Value()) : ObjectHandle{};
            if (use.actor.IsNull()) {
                (void)out_.TryRemoveAt(index);
            }
        }

        return resolved;
    }

private:
    UseFrame& Top() noexcept {
        return frames_[frames_.Size() - 1];
    }

    void Open(UseContainer container) noexcept {
        Top().container = container;
        ++Top().open;
    }

    void Close() noexcept {
        if (!frames_.IsEmpty()) {
            --Top().open;
            LeaveIfDone();
        }
    }

    // 필드의 값이 끝났으면 그 필드에서 나온다.
    void LeaveIfDone() noexcept {
        if (Top().open == 0) {
            DropKeys(Top());
            (void)steps_.TryPopBack();
            (void)frames_.TryPopBack();
        }
    }

    void DropKeys(const UseFrame& frame) noexcept {
        (void)keys_.TryResize(frame.keys);
        (void)keyBytes_.TryResize(frame.keyBytes);
    }

    Result<void> AddReference(ObjectHandle target) noexcept {
        const ObjectHandle actor = FindActor(target);
        if (actor.IsNull()) {
            return Result<void>::Success();
        }

        LevelScriptUse use(out_.GetAllocator());
        use.object = object_;
        use.actor = actor;
        auto named = use.field.TryAssign(field_.View());
        return named ? out_.TryPushBack(Move(use)) : Move(named);
    }

    Result<void> AddSaved() noexcept {
        LevelScriptUse use(out_.GetAllocator());
        use.object = object_;
        use.isSaved = true;
        auto copied = use.field.TryAssign(field_.View());
        if (copied) {
            copied = use.steps.TryAppend(steps_.View());
        }

        if (copied) {
            copied = use.keyBytes.TryAppend(keyBytes_.View());
        }

        for (const UseKey& key : keys_) {
            if (copied) {
                copied = use.keys.TryPushBack(PathKey{
                    key.kind, Span<const uint8>(use.keyBytes.Data() + key.offset, key.size)});
            }
        }

        return copied ? out_.TryPushBack(Move(use)) : Move(copied);
    }

    // target이나 그것을 담은 객체 가운데 찾는 Actor다(없으면 null).
    ObjectHandle FindActor(ObjectHandle target) const noexcept {
        while (!target.IsNull() && !actors_.Contains(target)) {
            auto outer = world_.Objects().GetOuter(world_.Access(), target);
            target = outer ? outer.Value() : ObjectHandle{};
        }

        return target;
    }

    World& world_;
    const ActorSet& actors_;
    ObjectHandle object_;
    Array<LevelScriptUse>& out_;
    // 맨 위 필드의 이름이다.
    String field_;
    Array<UseFrame> frames_;
    Array<PathStep> steps_;
    Array<UseKey> keys_;
    Array<uint8> keyBytes_;
};

Result<void> VisitObject(World& world, const ActorSet& actors, ObjectHandle object,
                         Array<LevelScriptUse>& out) noexcept {
    const usize first = out.Size();
    LevelScriptUseVisitor visitor(world, actors, object, out);
    reflection_text::TextCodecOptions options;
    // 저장되는 값만 본다(Report는 Transient만 뺀다). 텍스트 꼴이 없는 필드는 참조를 담지 않는다.
    options.use = reflection_text::TextUse::Report;
    options.skipFieldsWithoutText = true;
    options.names = world.Objects().Names();
    const auto target =
        reflection_text::AssignmentTarget::Live(world.Objects(), world.Access(), object);
    auto visited = reflection_text::VisitValues(target, visitor, options);
    auto resolved = visitor.ResolveSaved(first);
    return visited ? Move(resolved) : Move(visited);
}

// 레벨과 함께 저장되는 객체인지다. Outer의 결과는 호출자가 본다.
Result<bool> IsSaved(World& world, ObjectHandle object) noexcept {
    if (world.IsPendingDestroy(object)) {
        return Result<bool>::Success(false);
    }

    auto type = world.Objects().AcquireType(world.Access(), object);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    auto unsaveable = IsUnsaveableObject(world.Objects(), world.Access(), object, type.Value());
    return unsaveable ? Result<bool>::Success(!unsaveable.Value()) : Move(unsaveable);
}

// script와 그 아래 객체에서 저장되는 것을 모은다.
Result<void> CollectSaved(World& world, ObjectHandle script, Array<ObjectHandle>& out) noexcept {
    Array<ObjectHandle> inners(out.GetAllocator());
    if (auto collected =
            world.Objects().CollectInners(world.Access(), script, InnerOrder::DepthFirst, inners);
        !collected) {
        return collected;
    }

    ActorSet saved(out.GetAllocator());
    const auto keep = [&](ObjectHandle object) noexcept {
        auto added = saved.Add(object);
        return added ? out.TryPushBack(object) : Result<void>::Failure(added.Error());
    };
    auto kept = keep(script);
    for (const ObjectHandle object : inners) {
        if (!kept) {
            break;
        }

        // Outer가 저장되지 않으면 그 아래도 저장되지 않는다.
        auto outer = world.Objects().GetOuter(world.Access(), object);
        auto isSaved = outer && saved.Contains(outer.Value()) ? IsSaved(world, object)
                                                              : Result<bool>::Success(false);
        if (isSaved && isSaved.Value()) {
            kept = keep(object);
        }
    }

    return kept;
}

} // namespace

} // namespace level_script_uses_file

using namespace level_script_uses_file;

Result<void> FindLevelScriptUses(World& world, ObjectHandle level, Span<const ObjectHandle> actors,
                                 Array<LevelScriptUse>& out, bool& isComplete) noexcept {
    out.Clear();
    isComplete = true;
    const ObjectHandle script = world.GetLevelScript(level);
    if (script.IsNull() || actors.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = out.GetAllocator();
    ActorSet wanted(allocator);
    for (const ObjectHandle actor : actors) {
        if (auto added = wanted.Add(actor); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    Array<ObjectHandle> objects(allocator);
    if (auto collected = CollectSaved(world, script, objects); !collected) {
        return collected;
    }

    for (const ObjectHandle object : objects) {
        auto visited = VisitObject(world, wanted, object, out);
        if (visited) {
            continue;
        }

        if (visited.Error() == ErrorCode::OutOfMemory) {
            out.Clear();
            return visited;
        }

        // 값 하나가 망가졌다고 레벨의 모든 Actor를 지우지 못하게 하지는 않는다.
        isComplete = false;
        Log::Warning(LogLevelEditor,
                     "Some values of the level script could not be read while looking for "
                     "references to the selection ({Error})",
                     ErrorCodeName(visited.Error()));
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
