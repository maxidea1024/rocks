#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LevelSaveChecks.h>
#include <World/LevelStrip.h>

#include <Core/Move.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

namespace detail {

// Level·Actor 소유 배열을 쿠킹 전처리가 고치는 모듈 내부 접근점이다(LevelStrip.h).
struct LevelStripAccess {
    static ObjectRefArray<Actor>& Actors(Level& level) noexcept {
        return level.actors_;
    }

    static ObjectRefArray<Component>& Components(Actor& actor) noexcept {
        return actor.components_;
    }

    static ObjectHandle Root(const Actor& actor) noexcept {
        return actor.rootComponent_.Handle();
    }

    static Array<LevelExpandedReference>& References(Level& level) noexcept {
        return level.expandedReferences_;
    }

    static Array<InstancedStruct<>>& Placements(Level& level) noexcept {
        return level.placements_;
    }
};

} // namespace detail

namespace {

// handle의 클래스가 EditorOnly인지다(클래스 플래그 하나 — LP-W5). 객체 접근 오류는 그 오류다.
Result<bool> IsEditorOnlyObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle handle) noexcept {
    auto borrowed = registry.Resolve<Object>(access, handle);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto object = borrowed.Value().Get();
    if (!object) {
        return Result<bool>::Failure(object.Error());
    }

    const TypeLease type = object.Value()->GetType();
    return Result<bool>::Success(HasFlag(type.Schema().flags, TypeFlags::EditorOnly));
}

// handle 자신이나 그 Outer 사슬에 EditorOnly 클래스 객체가 있는지다(쿠킹 검증의 EditorOnly 노드
// 집합과 같은 규칙 — Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5 3).
Result<bool> IsUnderEditorOnly(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle handle) noexcept {
    for (ObjectHandle current = handle; !current.IsNull();) {
        auto editorOnly = IsEditorOnlyObject(registry, access, current);
        if (!editorOnly) {
            return editorOnly;
        }

        if (editorOnly.Value()) {
            return Result<bool>::Success(true);
        }

        auto outer = registry.GetOuter(access, current);
        if (!outer) {
            return Result<bool>::Failure(outer.Error());
        }

        current = outer.Value();
    }

    return Result<bool>::Success(false);
}

// actor의 components에서 EditorOnly Component(자신이나 Outer 사슬이 EditorOnly 클래스)를
// 뺀다(뒤에서부터 — 순서 유지).
Result<uint32> StripComponents(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle actorHandle, Actor& actor) noexcept {
    ObjectRefArray<Component>& components = detail::LevelStripAccess::Components(actor);
    const ObjectHandle root = detail::LevelStripAccess::Root(actor);
    // root를 빼면 Actor의 위치 기준이 사라진다(저장 검증 EditorOnlyRoot가 먼저 막는다). 배열을
    // 바꾸기 전에 판정한다(실패하면 이 Actor는 그대로다).
    if (!root.IsNull()) {
        auto rootEditorOnly = IsEditorOnlyObject(registry, access, root);
        if (!rootEditorOnly) {
            return Result<uint32>::Failure(rootEditorOnly.Error());
        }

        if (rootEditorOnly.Value()) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    uint32 removed = 0;
    for (usize index = components.Size(); index > 0; --index) {
        const ObjectHandle component = components[index - 1];
        if (component.IsNull()) {
            continue;
        }

        auto editorOnly = IsUnderEditorOnly(registry, access, component);
        if (!editorOnly) {
            return Result<uint32>::Failure(editorOnly.Error());
        }

        if (!editorOnly.Value()) {
            continue;
        }

        if (auto erased = registry.RemoveReferenceAt(access, actorHandle, components, index - 1);
            !erased) {
            return Result<uint32>::Failure(erased.Error());
        }

        ++removed;
    }

    return Result<uint32>::Success(removed);
}

// 펼친 노드 참조 행의 referrer가 쿠킹에 남는지다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절):
// null·죽음이거나 그 자신·Outer 사슬에 EditorOnly 클래스 객체가 있으면(뺀 Actor·Component 아래
// 포함) 남지 않는다. 그 밖의 객체 접근 오류는 그 오류다.
Result<bool> KeepsReferrer(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle referrer) noexcept {
    if (referrer.IsNull()) {
        return Result<bool>::Success(false);
    }

    auto lifecycle = registry.InspectLifecycle(access, referrer);
    if (!lifecycle) {
        if (lifecycle.Error() == ErrorCode::StaleHandle) {
            return Result<bool>::Success(false);
        }

        return Result<bool>::Failure(lifecycle.Error());
    }

    if (lifecycle.Value() != ObjectLifecycle::Alive) {
        return Result<bool>::Success(false);
    }

    ObjectHandle current = referrer;
    while (!current.IsNull()) {
        auto editorOnly = IsEditorOnlyObject(registry, access, current);
        if (!editorOnly) {
            return Result<bool>::Failure(editorOnly.Error());
        }

        if (editorOnly.Value()) {
            return Result<bool>::Success(false);
        }

        auto outer = registry.GetOuter(access, current);
        if (!outer) {
            return Result<bool>::Failure(outer.Error());
        }

        current = outer.Value();
    }

    return Result<bool>::Success(true);
}

// level의 펼친 노드 참조 행마다 뺄지를 drop에 적는다(1 = 뺀다 — editorOnly 행과 KeepsReferrer가
// 거짓인 행). Level borrow 밖에서 referrer를 본다(referrer가 Level 자신일 수 있다).
Result<void> MarkDroppedReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle level, Array<uint8>& drop) noexcept {
    Array<ObjectHandle> referrers(drop.GetAllocator());
    {
        auto borrowed = registry.Resolve<Level>(access, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        const Span<const LevelExpandedReference> rows = owner.Value()->ExpandedReferences();
        if (!referrers.TryReserve(rows.Size()) || !drop.TryResize(rows.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < rows.Size(); ++index) {
            drop[index] = rows[index].editorOnly ? 1 : 0;
            (void)referrers.TryPushBack(rows[index].referrer.Handle());
        }
    }

    for (usize index = 0; index < referrers.Size(); ++index) {
        if (drop[index] != 0) {
            continue;
        }

        auto kept = KeepsReferrer(registry, access, referrers[index]);
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }

        drop[index] = kept.Value() ? 0 : 1;
    }

    return Result<void>::Success();
}

} // namespace

Result<LevelStripResult> StripEditorOnlyLevelObjects(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle level,
                                                     Array<LevelDiagnostic>& found) noexcept {
    ObjectAccessScope scope(access);
    // 편입한 Level은 World 장부가 소유 배열을 따라간다 — 쿠킹 사본(임시 Registry)만 고친다.
    {
        auto borrowed = registry.Resolve<Level>(access, level);
        if (!borrowed) {
            return Result<LevelStripResult>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<LevelStripResult>::Failure(owner.Error());
        }

        if (owner.Value()->IsAdopted()) {
            return Result<LevelStripResult>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 쿠킹 검증(6.2절 3항 — 소유 배열 밖 강한 참조·EditorOnly root·부모가 있으면 빼면 깨진다).
    // 위반은 found로 호출자(쿠커)가 진단으로 낸다.
    if (auto checked = ValidateLevelForSave(registry, registry.Types(), access, level,
                                            LevelCheckPoint::Cook, found);
        !checked) {
        return Result<LevelStripResult>::Failure(checked.Error());
    }

    // 뺄 펼친 노드 참조 행을 정한다(EditorOnly 클래스 판정은 배열을 고치기 전과 뒤가 같다).
    Array<uint8> dropReferences(found.GetAllocator());
    if (auto marked = MarkDroppedReferences(registry, access, level, dropReferences); !marked) {
        return Result<LevelStripResult>::Failure(marked.Error());
    }

    // 검증(인코딩)이 끝난 뒤 배열을 고칠 borrow를 쥔다.
    auto borrowed = registry.Resolve<Level>(access, level);
    if (!borrowed) {
        return Result<LevelStripResult>::Failure(borrowed.Error());
    }

    auto owner = borrowed.Value().Get();
    if (!owner) {
        return Result<LevelStripResult>::Failure(owner.Error());
    }

    LevelStripResult result;
    ObjectRefArray<Actor>& actors = detail::LevelStripAccess::Actors(*owner.Value());
    for (usize index = actors.Size(); index > 0; --index) {
        const ObjectHandle actor = actors[index - 1];
        if (actor.IsNull()) {
            continue;
        }

        auto editorOnly = IsEditorOnlyObject(registry, access, actor);
        if (!editorOnly) {
            return Result<LevelStripResult>::Failure(editorOnly.Error());
        }

        if (editorOnly.Value()) {
            if (auto erased = registry.RemoveReferenceAt(access, level, actors, index - 1);
                !erased) {
                return Result<LevelStripResult>::Failure(erased.Error());
            }

            ++result.removedActors;
            continue;
        }

        auto actorBorrow = registry.Resolve<Actor>(access, actor);
        if (!actorBorrow) {
            return Result<LevelStripResult>::Failure(actorBorrow.Error());
        }

        auto actorObject = actorBorrow.Value().Get();
        if (!actorObject) {
            return Result<LevelStripResult>::Failure(actorObject.Error());
        }

        auto removed = StripComponents(registry, access, actor, *actorObject.Value());
        if (!removed) {
            return Result<LevelStripResult>::Failure(removed.Error());
        }

        result.removedComponents += removed.Value();
    }

    // 펼친 노드 참조 행을 한 번에 당겨 채워 뺀다(순서 유지·선형 — 행 배열은 GC 간선이 아니다).
    Array<LevelExpandedReference>& references =
        detail::LevelStripAccess::References(*owner.Value());
    usize kept = 0;
    for (usize index = 0; index < references.Size(); ++index) {
        if (dropReferences[index] != 0) {
            ++result.removedReferences;
            continue;
        }

        if (kept != index) {
            references[kept] = Move(references[index]);
        }

        ++kept;
    }

    if (kept != references.Size()) {
        if (auto erased = references.TryRemoveAt(kept, references.Size() - kept); !erased) {
            return Result<LevelStripResult>::Failure(erased.Error());
        }
    }

    return Result<LevelStripResult>::Success(result);
}

Result<uint32> StripEditorOnlyComponents(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         ObjectHandle actor) noexcept {
    ObjectAccessScope scope(access);
    auto borrowed = registry.Resolve<Actor>(access, actor);
    if (!borrowed) {
        return Result<uint32>::Failure(borrowed.Error());
    }

    auto object = borrowed.Value().Get();
    if (!object) {
        return Result<uint32>::Failure(object.Error());
    }

    return StripComponents(registry, access, actor, *object.Value());
}

Result<void> ExchangeUnadoptedLevelPlacements(ObjectRegistry& registry,
                                              const ObjectAccessContext& access, ObjectHandle level,
                                              Array<InstancedStruct<>>& placements) noexcept {
    ObjectAccessScope scope(access);
    auto borrowed = registry.Resolve<Level>(access, level);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto owner = borrowed.Value().Get();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    // 편입한 Level의 배치 기록은 World 장부(배치 hook 표·기록 판)가 따라간다.
    if (owner.Value()->IsAdopted()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<InstancedStruct<>>& held = detail::LevelStripAccess::Placements(*owner.Value());
    Array<InstancedStruct<>> swap = Move(held);
    held = Move(placements);
    placements = Move(swap);
    return Result<void>::Success();
}

} // namespace rocks
