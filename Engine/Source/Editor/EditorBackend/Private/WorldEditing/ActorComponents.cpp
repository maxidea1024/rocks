#include <EditorBackend/WorldEditing/ActorComponents.h>

#include <World/World.h>

namespace rocks::editor {

namespace {

Result<void> AppendOwnComponents(World& world, ObjectHandle actor,
                                 Array<ObjectHandle>& out) noexcept {
    const auto count = world.GetComponents(actor, {});
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    const usize first = out.Size();
    if (auto resized = out.TryResize(first + count.Value()); !resized) {
        return resized;
    }

    const auto read =
        world.GetComponents(actor, Span<ObjectHandle>(out.Data() + first, out.Size() - first));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

} // namespace

Result<void> AppendShownComponents(World& world, ObjectHandle actor,
                                   Array<ObjectHandle>& out) noexcept {
    const usize first = out.Size();
    auto added = AppendOwnComponents(world, actor, out);
    // 자식의 컴포넌트도 끝에 붙으므로 한 번 훑으면 자식의 자식까지 본다.
    for (usize index = first; added && index < out.Size(); ++index) {
        if (const ObjectHandle child = world.ChildActorOf(out[index]); !child.IsNull()) {
            added = AppendOwnComponents(world, child, out);
        }
    }

    if (!added) {
        (void)out.TryResize(first);
    }

    return added;
}

} // namespace rocks::editor
