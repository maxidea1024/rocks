// 장면 공유 형상 캐시(Docs/Design/PhysicsModule 7.1.30절 PH6e1).
#include "JoltSharedShapes.h"

#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

namespace rocks::physics {

uint64 SharedShapeKeyHash::operator()(const SharedShapeKey& key) const noexcept {
    uint64 hash = MixHash(static_cast<uint64>(reinterpret_cast<uptr>(key.source)));
    for (const uint64 value : key.center) {
        hash = HashCombine(hash, value);
    }

    for (const uint64 value : key.rotation) {
        hash = HashCombine(hash, value);
    }

    hash = HashCombine(hash, key.convexRadius);
    return HashCombine(hash, key.contributesToMass ? 1u : 0u);
}

SharedShapeKey MakeSharedShapeKey(const BodyShapeElement& element) noexcept {
    SharedShapeKey key;
    if (element.kind == BodyGeometryKind::Convex) {
        key.source = element.convex.Get();
    } else if (element.kind == BodyGeometryKind::TriangleMesh) {
        key.source = element.triangles.Get();
    }

    key.center[0] = platform::BitCast<uint64>(element.center.x);
    key.center[1] = platform::BitCast<uint64>(element.center.y);
    key.center[2] = platform::BitCast<uint64>(element.center.z);
    key.rotation[0] = platform::BitCast<uint64>(element.rotation.x);
    key.rotation[1] = platform::BitCast<uint64>(element.rotation.y);
    key.rotation[2] = platform::BitCast<uint64>(element.rotation.z);
    key.rotation[3] = platform::BitCast<uint64>(element.rotation.w);
    return key;
}

JPH::RefConst<JPH::Shape> SharedShapeCache::Find(const SharedShapeKey& key) const noexcept {
    const Entry* entry = entries_.Find(key);
    return entry != nullptr ? entry->shape : JPH::RefConst<JPH::Shape>();
}

Result<void> SharedShapeCache::Add(const SharedShapeKey& key, const BodyShapeElement& element,
                                   JPH::RefConst<JPH::Shape> shape) noexcept {
    if (key.source == nullptr || shape == nullptr || entries_.Contains(key)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Entry entry;
    if (element.kind == BodyGeometryKind::Convex) {
        entry.convex = element.convex;
    } else {
        entry.triangles = element.triangles;
    }

    entry.shape = Move(shape);
    auto inserted = entries_.Insert(key, Move(entry));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

void SharedShapeCache::Release(const SharedShapeKey& key) noexcept {
    const Entry* entry = entries_.Find(key);
    // 참조가 캐시 하나뿐이면 쓰는 감싸기(body)가 없다. 게임 스레드 전용이라 사이에 늘지 않는다.
    if (entry != nullptr && entry->shape->GetRefCount() == 1) {
        (void)entries_.Erase(key);
    }
}

} // namespace rocks::physics
