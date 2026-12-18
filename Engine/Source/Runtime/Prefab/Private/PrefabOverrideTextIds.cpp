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

// 다시 쓰기 동안 바꾼 값과 걷지 못한 자리 수다(chosen이 비면 모든 id — 복제).
struct TextIdRewrite {
    Allocator& scratch;
    AssetId copy;
    Span<const Guid> chosen;
    usize rewritten = 0;
    usize opaque = 0;
};

// 걷기 콜백이다(user는 TextIdRewrite — 고른 id만, 목록이 비면 모두).
Guid DeriveOverrideTextId(void* user, Guid id) noexcept {
    const TextIdRewrite& walk = *static_cast<const TextIdRewrite*>(user);
    return DeriveChosenTextId(walk.copy, walk.chosen, id);
}

Result<void> RewriteTextPayload(TextIdRewrite& walk, uint32 wireType,
                                Span<uint8> payload) noexcept {
    auto rewritten =
        RewriteWireTextIds(walk.scratch, wireType, payload, &DeriveOverrideTextId, &walk);
    if (!rewritten) {
        return Result<void>::Failure(rewritten.Error());
    }

    walk.rewritten += rewritten.Value().rewritten;
    walk.opaque += rewritten.Value().opaque;
    return Result<void>::Success();
}

// 읽기 걷기 동안 지금 자리와 합이다(ScanPrefabOverrideTexts).
struct TextScanWalk {
    Allocator& scratch;
    PrefabOverrideTextVisit visit = nullptr;
    void* user = nullptr;
    PrefabOverrideTextSite site{};
    WireTextScan total{};
};

// ScanWireTexts 콜백이다(user는 TextScanWalk — 지금 자리를 붙여 넘긴다).
Result<void> VisitOverrideText(void* user, const TextWireValue& value) noexcept {
    TextScanWalk& walk = *static_cast<TextScanWalk*>(user);
    return walk.visit(walk.user, walk.site, value);
}

Result<void> ScanTextPayload(TextScanWalk& walk, PrefabOverrideTextSite::Kind kind, usize index,
                             uint32 wireType, Span<const uint8> payload) noexcept {
    walk.site.kind = kind;
    walk.site.index = index;
    auto scanned = ScanWireTexts(walk.scratch, wireType, payload, &VisitOverrideText, &walk);
    if (!scanned) {
        return Result<void>::Failure(scanned.Error());
    }

    walk.total.visited += scanned.Value().visited;
    walk.total.opaque += scanned.Value().opaque;
    return Result<void>::Success();
}

} // namespace

Result<usize> RewritePrefabOverrideTextIds(Allocator& scratch, PrefabOverrideSet& set,
                                           AssetId owner, Span<const Guid> chosen) noexcept {
    if (owner.IsNull() || !IsChosenTextIdList(chosen)) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    TextIdRewrite walk{scratch, owner, chosen};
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

Result<WireTextScan> ScanPrefabOverrideTexts(Allocator& scratch, const PrefabOverrideSet& set,
                                             PrefabOverrideTextVisit visit, void* user) noexcept {
    if (visit == nullptr) {
        return Result<WireTextScan>::Failure(ErrorCode::InvalidArgument);
    }

    using Kind = PrefabOverrideTextSite::Kind;
    TextScanWalk walk{scratch, visit, user};
    for (usize i = 0; i < set.values.Size(); ++i) {
        const PrefabValueOverride& value = set.values[i];
        if (auto done = ScanTextPayload(walk, Kind::Value, i, value.wireType, value.payload.View());
            !done) {
            return Result<WireTextScan>::Failure(done.Error());
        }
    }

    // key byte는 PathKey 정규형이라 Text가 없다 — 값 payload만 본다.
    for (usize i = 0; i < set.keys.Size(); ++i) {
        const PrefabKeyOverride& key = set.keys[i];
        if (key.valueWireType == 0) {
            continue;
        }

        if (auto done = ScanTextPayload(walk, Kind::Key, i, key.valueWireType, key.value.View());
            !done) {
            return Result<WireTextScan>::Failure(done.Error());
        }
    }

    const uint32 recordWire = static_cast<uint32>(WireType::Record);
    for (usize i = 0; i < set.added.Size(); ++i) {
        const PrefabAddedNode& node = set.added[i];
        if (node.record.IsEmpty()) {
            continue;
        }

        if (auto done = ScanTextPayload(walk, Kind::Added, i, recordWire, node.record.View());
            !done) {
            return Result<WireTextScan>::Failure(done.Error());
        }
    }

    return Result<WireTextScan>::Success(walk.total);
}

} // namespace rocks
