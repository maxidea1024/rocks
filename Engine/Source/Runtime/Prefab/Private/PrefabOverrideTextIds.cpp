#include <AssetRuntime/DuplicatedTextId.h>
#include <Core/Diagnostics/Log.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabOverride.h>
#include <Serialization/Record.h>

// 프리팹 override 집합 payload 안 에셋 문구 id 바꾸기다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2, Docs/Design/Prefab/26-Pf7fDuplicate.ko.md
// 16.34.2절 D10).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabTextIds{"Prefab"};

// 걷기 콜백이다(user는 사본 AssetId).
Guid DeriveOverrideTextId(void* user, Guid id) noexcept {
    return DeriveDuplicatedTextId(*static_cast<const AssetId*>(user), id);
}

// 다시 쓰기 동안 바꾼 값과 걷지 못한 자리 수다.
struct TextIdRewrite {
    Allocator& scratch;
    AssetId copy;
    usize rewritten = 0;
    usize opaque = 0;
};

Result<void> RewriteTextPayload(TextIdRewrite& walk, uint32 wireType,
                                Span<uint8> payload) noexcept {
    auto rewritten =
        RewriteWireTextIds(walk.scratch, wireType, payload, &DeriveOverrideTextId, &walk.copy);
    if (!rewritten) {
        return Result<void>::Failure(rewritten.Error());
    }

    walk.rewritten += rewritten.Value().rewritten;
    walk.opaque += rewritten.Value().opaque;
    return Result<void>::Success();
}

} // namespace

Result<usize> RewritePrefabOverrideTextIds(Allocator& scratch, PrefabOverrideSet& set,
                                           AssetId copy) noexcept {
    if (copy.IsNull()) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    TextIdRewrite walk{scratch, copy};
    for (PrefabValueOverride& value : set.values) {
        if (auto done = RewriteTextPayload(walk, value.wireType, value.payload.View()); !done) {
            return Result<usize>::Failure(done.Error());
        }
    }

    // key byte는 PathKey 정규형이라 Text가 없다(차례가 바뀌지 않는다) — 값 payload만 본다.
    for (PrefabKeyOverride& key : set.keys) {
        if (key.valueWireType == 0) {
            continue;
        }

        if (auto done = RewriteTextPayload(walk, key.valueWireType, key.value.View()); !done) {
            return Result<usize>::Failure(done.Error());
        }
    }

    const uint32 recordWire = static_cast<uint32>(WireType::Record);
    for (PrefabAddedNode& node : set.added) {
        if (node.record.IsEmpty()) {
            continue;
        }

        if (auto done = RewriteTextPayload(walk, recordWire, node.record.View()); !done) {
            return Result<usize>::Failure(done.Error());
        }
    }

    if (walk.opaque != 0) {
        Log::Debug(LogPrefabTextIds,
                   "Prefab override set has {Count} opaque payload spots; asset texts inside them "
                   "keep their ids",
                   walk.opaque);
    }

    return Result<usize>::Success(walk.rewritten);
}

} // namespace rocks
