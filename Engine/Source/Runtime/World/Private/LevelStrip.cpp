#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LevelSaveChecks.h>
#include <World/LevelStrip.h>
#include <World/WorldLog.h>

#include <Core/Diagnostics/Log.h>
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

// actor의 components에서 EditorOnly Component를 뺀다(뒤에서부터 — 순서 유지).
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

        auto editorOnly = IsEditorOnlyObject(registry, access, component);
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

} // namespace

Result<LevelStripResult> StripEditorOnlyLevelObjects(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle level) noexcept {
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

    // 쿠킹 검증을 다시 돌린다(6.2절 3항 — 소유 배열 밖 강한 참조·EditorOnly root·부모가 있으면 빼면
    // 깨진다). 쿠커가 먼저 돌려 진단을 냈어야 하므로 여기서는 위반을 Error 로그로 남기고 거부한다.
    {
        Array<LevelDiagnostic> found(registry.ObjectAllocator());
        auto checked = ValidateLevelForSave(registry, registry.Types(), access, level,
                                            LevelCheckPoint::Cook, found);
        if (!checked) {
            for (const LevelDiagnostic& diagnostic : found) {
                Log::Error(
                    LogWorld,
                    "Level #{Slot} cannot be stripped for cooking: {Code} at object #{Object} "
                    "field '{Field}'",
                    level.slot, LevelDiagnosticCodeName(diagnostic.code), diagnostic.object.slot,
                    diagnostic.fieldPath.View());
            }

            return Result<LevelStripResult>::Failure(checked.Error());
        }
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

    return Result<LevelStripResult>::Success(result);
}

} // namespace rocks
