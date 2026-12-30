#include <World/ActorDuplicateContext.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Guid.h>

// Actor 복제의 문맥이다(Docs/Design/Terrain 19.3절).
namespace rocks {

ActorDuplicateContext::ActorDuplicateContext(Allocator& allocator) noexcept
    : rows_(allocator), fresh_(allocator) {
}

Result<void> ActorDuplicateContext::TryAdd(ObjectHandle copy, ObjectHandle source,
                                           uint32 root) noexcept {
    if (rows_.Contains(copy)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto added = rows_.Insert(copy, Row{source, root});
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

ObjectHandle ActorDuplicateContext::SourceOf(ObjectHandle actor) const noexcept {
    const Row* row = rows_.Find(actor);
    return row != nullptr ? row->source : ObjectHandle{};
}

Result<Guid> ActorDuplicateContext::FreshGuid(ObjectHandle owner, const Guid& old) noexcept {
    const Row* row = rows_.Find(owner);
    if (row == nullptr) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    if (old == Guid{}) {
        return Result<Guid>::Success(Guid{});
    }

    const detail::ActorDuplicateGuidKey key{row->root, old};
    if (const Guid* made = fresh_.Find(key); made != nullptr) {
        return Result<Guid>::Success(*made);
    }

    auto fresh = TryNewGuid();
    if (!fresh) {
        return fresh;
    }

    if (auto added = fresh_.Insert(key, fresh.Value()); !added) {
        return Result<Guid>::Failure(added.Error());
    }

    return fresh;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
