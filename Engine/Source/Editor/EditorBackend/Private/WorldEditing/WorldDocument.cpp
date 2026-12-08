#include <EditorBackend/WorldEditing/WorldDocument.h>

namespace rocks::editor {

// 기반은 아직 만들지 않은 editing_의 참조만 둔다(Start 전에는 쓰지 않는다).
WorldDocument::WorldDocument(Allocator& allocator, World& world, TransactionLimits limits) noexcept
    : EditDocument(allocator, editing_), world_(world),
      editing_(allocator, world.Objects(), world.Access(), limits) {
}

WorldDocument::~WorldDocument() {
    // editing_이 기반 소멸자보다 먼저 사라진다 — 구독을 여기서 뗀다.
    Stop();
}

Result<void> WorldDocument::Start() noexcept {
    // 앞선 Start가 문서 구독에서 실패했으면 editing_은 이미 시작했다 — 다시 부를 수 있게 건너뛴다.
    if (!editing_.IsStarted()) {
        if (auto started = editing_.Start(); !started) {
            return started;
        }
    }

    return EditDocument::Start();
}

bool WorldDocument::Contains(ObjectHandle object) const noexcept {
    if (object.IsNull()) {
        return false;
    }

    // 다른 Registry의 handle은 조회가 거부한다(handle이 Registry 번호를 담는다).
    auto state = world_.Objects().InspectLifecycle(world_.Access(), object);
    if (!state || state.Value() != ObjectLifecycle::Alive) {
        return false;
    }

    if (world_.HasActor(object)) {
        auto actor = world_.GetActorState(object);
        return actor && actor.Value() != ActorState::PendingDestroy;
    }

    auto component = world_.GetComponentState(object);
    if (component) {
        return component.Value() != ComponentState::PendingDestroy;
    }

    // Actor·Component가 아닌 World Registry 객체(하위 객체)다.
    return true;
}

Result<void> WorldDocument::CheckSelectionEntry() const noexcept {
    return world_.CheckSettle();
}

EditScope WorldDocument::TargetScope(ObjectHandle object) const noexcept {
    (void)object;
    return EditScope::Instance;
}

} // namespace rocks::editor
