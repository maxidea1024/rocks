#pragma once

#include <PrefabEditor/PrefabNestedEdit.h>
#include <PrefabEditor/PrefabRebase.h>
#include "PrefabLayeredTestScene.h"

// 전파 시험의 공용 도우미다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.20–16.22절 —
// PrefabRebaseWorldTests.cpp·PrefabRebaseEdgeTests.cpp가 함께 쓴다): Pair·Duo 저작과 다시 저장,
// Level 지정 배치, 노드·결과 찾기, Outer·variant 저장, World 전파 호출, 세션 fill.
namespace rocks::prefab_placement_test::rebase_test {

using namespace layered_test;

// 원형을 다시 저장할 때의 score다.
inline constexpr int32 RevisedScore = 31;
inline constexpr int32 RevisedHolderScore = 32;
// 인스턴스에서 바꾼 score다.
inline constexpr int32 InstanceScore = 7;
// 층 extra의 새 score다.
inline constexpr int32 RevisedLayerScore = 41;
// 세션이 더한 Actor의 score다.
inline constexpr int32 SessionScore = 23;
// Outer 안 Pair 중첩의 NodeGuid다.
inline constexpr Guid NestedPairNode{0x4e455354ull, 2};

// 저장 World에서 저작한 Pair(holder·target)·Duo(sub·extra) handle과 NodeGuid다(다시 저장용).
struct Authors {
    ObjectHandle holder;
    ObjectHandle target;
    ObjectHandle sub;
    ObjectHandle extra;
    Authored nodes;
};

inline bool AuthorAll(SaveScene& save, Authors& out) noexcept {
    if (!save.NewPrefab(PairId, PairPath) || !save.NewPrefab(DuoId, DuoPath)) {
        return false;
    }

    out.holder = save.Spawn<SaveActor>();
    out.target = save.Spawn<SaveActor>();
    out.sub = save.Spawn<SubobjectActor>();
    out.extra = save.Spawn<SaveActor>();
    const ObjectHandle pair[] = {out.holder, out.target};
    const ObjectHandle duo[] = {out.sub, out.extra};
    if (!save.Save(MakePrefabBodySaveInput(pair), PairId) ||
        !save.Save(MakePrefabBodySaveInput(duo), DuoId)) {
        return false;
    }

    World& world = *save.side.world;
    out.nodes = Authored{EntityOf(world, out.holder), EntityOf(world, out.target),
                         EntityOf(world, out.sub), EntityOf(world, out.extra)};
    return true;
}

inline bool ResavePair(SaveScene& save, const Authors& authors) noexcept {
    const ObjectHandle roots[] = {authors.holder, authors.target};
    return save.Save(MakePrefabBodySaveInput(roots), PairId).IsOk();
}

inline bool ResaveDuo(SaveScene& save, const Authors& authors) noexcept {
    const ObjectHandle roots[] = {authors.sub, authors.extra};
    return save.Save(MakePrefabBodySaveInput(roots), DuoId).IsOk();
}

// asset 원형 인스턴스를 level에 추적 spawn한다(set이 있으면 그 override 집합으로).
inline Result<PrefabInstanceId> PlaceIn(PrefabLevelPlacements& placements, ObjectHandle level,
                                        Allocator& allocator, Guid instance, uint64 asset,
                                        const PrefabOverrideSet* set = nullptr) noexcept {
    PrefabPlacement placement(allocator);
    placement.instanceGuid = instance;
    if (!placement.prefab.TryAssign(FixedId(asset), StringView())) {
        return Result<PrefabInstanceId>::Failure(ErrorCode::OutOfMemory);
    }

    if (set != nullptr) {
        if (auto copied = CopyPrefabOverrideSet(*set, placement.overrides); !copied) {
            return Result<PrefabInstanceId>::Failure(copied.Error());
        }
    }

    return SpawnPrefabPlacement(placements, level, placement);
}

inline ObjectHandle NodeOf(PrefabWorld& prefabs, PrefabInstanceId id, const Guid& node) noexcept {
    auto found = FindPrefabNode(prefabs, id, node);
    return found ? found.Value() : ObjectHandle{};
}

// results에서 old가 id인 원소다.
inline const PrefabRebaseResult* ResultOf(const Array<PrefabRebaseResult>& results,
                                          PrefabInstanceId id) noexcept {
    for (const PrefabRebaseResult& result : results) {
        if (result.old == id) {
            return &result;
        }
    }

    return nullptr;
}

// Outer(Pair 중첩 하나)를 저장한다.
inline bool SaveOuter(SaveScene& save) noexcept {
    auto nested = save.Place(NestedPairNode, PairId, At(FirstX, 0.0, 0.0));
    if (!nested) {
        return false;
    }

    const PrefabInstanceId nestedIds[] = {nested.Value()};
    return save.Save(save.Input(nestedIds), OuterId).IsOk();
}

// base의 variant V를 overrides 없이 저장한다.
inline bool SaveVariant(SaveScene& save, uint64 base) noexcept {
    if (!save.NewPrefab(VariantId, VariantPath)) {
        return false;
    }

    auto edit = PlaceVariantEdit(save, base, VariantId);
    return edit && save.Save(VariantInput(save, edit.Value()), VariantId).IsOk();
}

// 제자리 갱신 판정 없이 다시 spawn하는 선택이다(다시 spawn 동작 — 새 id·본문 훑기·fill Actor를 추가
// 노드로 — 을 보는 시험).
inline PrefabRebaseOptions RespawnOnlyOptions() noexcept {
    PrefabRebaseOptions options;
    options.respawnOnly = true;
    return options;
}

inline Result<void> RebaseWorld(EditorSide& side, Span<PrefabEditSession* const> sessions,
                                Array<PrefabRebaseResult>& out,
                                const PrefabRebaseOptions& options = {},
                                const PrefabSessionInputs& inputs = {},
                                AssetDiagnostic* failure = nullptr) noexcept {
    return RebasePrefabWorldInstances(*side.placements, side.sync.Get(), sessions, inputs, options,
                                      out, failure);
}

// 세션 variant 인스턴스에 세션이 더한 Actor 하나를 addedRoots로 주는 세션 fill이다.
struct SessionRootsFill {
    static Result<void> Fill(PrefabEditSession& session, PrefabInstanceId instance,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        auto* self = static_cast<SessionRootsFill*>(user);
        ++self->calls;
        if (&session == self->session && instance == session.Variant()) {
            input.addedRoots = self->roots;
        }

        return Result<void>::Success();
    }

    PrefabSessionInputs Inputs() noexcept {
        return PrefabSessionInputs{&SessionRootsFill::Fill, this};
    }

    PrefabEditSession* session = nullptr;
    ObjectHandle roots[1];
    uint32 calls = 0;
};

} // namespace rocks::prefab_placement_test::rebase_test
