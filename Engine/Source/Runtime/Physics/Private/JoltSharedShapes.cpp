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

    hash = HashCombine(hash, static_cast<uint64>(key.kind));
    hash = HashCombine(hash, key.convexRadius);
    return HashCombine(hash, key.contributesToMass ? 1u : 0u);
}

SharedShapeKey MakeSharedShapeKey(const BodyShapeElement& element) noexcept {
    SharedShapeKey key;
    key.kind = element.kind;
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
    if (key.source == element.cooked.Get()) {
        entry.cooked = element.cooked;
    } else if (key.source == element.convex.Get()) {
        entry.convex = element.convex;
    } else if (key.source == element.triangles.Get()) {
        entry.triangles = element.triangles;
    } else {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    entry.shape = Move(shape);
    auto inserted = entries_.Insert(key, Move(entry));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

bool SharedShapeCache::FirstFormatMismatch(const SharedPtr<CookedShape>& cooked) noexcept {
    const uptr address = reinterpret_cast<uptr>(cooked.Get());
    if (WeakPtr<CookedShape>* seen = mismatches_.Find(address); seen != nullptr) {
        if (!seen->IsExpired()) {
            return false;
        }

        *seen = WeakPtr<CookedShape>(cooked);
        return true;
    }

    (void)mismatches_.Insert(address, WeakPtr<CookedShape>(cooked));
    return true;
}

void SharedShapeCache::Release(const SharedShapeKey& key) noexcept {
    const Entry* entry = entries_.Find(key);
    // 참조가 캐시 하나뿐이면 쓰는 감싸기(body)가 없다. 게임 스레드 전용이라 사이에 늘지 않는다.
    if (entry != nullptr && entry->shape->GetRefCount() == 1) {
        (void)entries_.Erase(key);
    }
}

} // namespace rocks::physics
