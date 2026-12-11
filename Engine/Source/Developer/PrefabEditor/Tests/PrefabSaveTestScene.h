#pragma once

#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <TestSupport/Test.h>
#include "PrefabPlacementTestScene.h"

// 편집기 중첩 저장 시험 장면이다(Docs/Design/Prefab/13-Pf6eEditor.ko.md 15.29.3절): 배치 장면(편집
// World는 패키지 집합과 같은 이름 pool)과 열린 빈 레벨, 빈 Outer 패키지.
namespace rocks::prefab_placement_test::save_test {

// 저장할 바깥 prefab이다.
inline constexpr uint64 OuterId = 5731;
inline constexpr const char* OuterPath = "/Game/Prefabs/Outer";
// PrefabLinkActor 하나인 prefab이다.
inline constexpr uint64 LinkId = 5732;
inline constexpr const char* LinkPath = "/Game/Prefabs/Link";
// SubobjectActor 원형 노드 수다(Actor + 선언 subobject 셋).
inline constexpr usize LeafNodes = 4;

template <class T>
ErrorCode SaveErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 저장 전후를 대조할 패키지 칸이다.
struct Snapshot {
    ContentHash revision{};
    uint32 objects = 0;
    usize nested = 0;
    usize crossReferences = 0;
    bool bodyEmpty = true;

    friend bool operator==(const Snapshot&, const Snapshot&) = default;
};

struct SaveScene {
    explicit SaveScene(const char* name) noexcept : scene(name), side(scene) {
        scene.worldNames = &scene.env.names;
        ready = scene.ready && side.Start(1) && side.Open().IsOk() && NewPrefab(OuterId, OuterPath);
    }

    bool NewPrefab(uint64 id, StringView path) noexcept {
        auto logical = ParseLogicalPath(scene.env.allocator, path);
        return logical &&
               scene.set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(id))
                   .IsOk();
    }

    PrefabAsset* Asset(uint64 id) noexcept {
        auto package = scene.set->Open(FixedId(id));
        if (!package) {
            return nullptr;
        }

        auto representative =
            scene.set->Registry().FindChild(scene.set->Access(), package.Value(), StringView());
        return representative ? Pointer<PrefabAsset>(scene.set->Registry(), representative.Value())
                              : nullptr;
    }

    Snapshot Take(uint64 id) noexcept {
        const PrefabAsset* asset = Asset(id);
        CHECK(asset != nullptr);
        if (asset == nullptr) {
            return Snapshot{};
        }

        return Snapshot{asset->contentRevision, asset->objectCount, asset->nested.Size(),
                        asset->crossReferences.Size(), asset->body.IsEmpty()};
    }

    // asset 원형 인스턴스를 편집 레벨에 추적 spawn한다(set이 있으면 그 override 집합으로).
    Result<PrefabInstanceId> Place(Guid instance, uint64 asset, const Transform& at,
                                   const PrefabOverrideSet* set = nullptr,
                                   Span<const Guid> frame = {}) noexcept {
        PrefabPlacement placement(scene.env.allocator);
        placement.instanceGuid = instance;
        placement.transform = at;
        if (!placement.prefab.TryAssign(FixedId(asset), StringView()) ||
            !placement.entityFrame.TryAppend(frame)) {
            return Result<PrefabInstanceId>::Failure(ErrorCode::OutOfMemory);
        }

        if (set != nullptr) {
            if (auto copied = CopyPrefabOverrideSet(*set, placement.overrides); !copied) {
                return Result<PrefabInstanceId>::Failure(copied.Error());
            }
        }

        return SpawnPrefabPlacement(*side.placements, side.level, placement);
    }

    template <class T>
    ObjectHandle Spawn(ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level.IsNull() ? side.level : level;
        auto actor = side.world->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    PrefabSaveInput Input(Span<const PrefabInstanceId> nested,
                          Span<const ObjectHandle> roots = {}) noexcept {
        PrefabSaveInput input;
        input.roots = roots;
        input.prefabs = side.prefabs.Get();
        input.nested = nested;
        return input;
    }

    Result<PrefabSaveResult> Save(const PrefabSaveInput& input, uint64 id = OuterId,
                                  AssetDiagnostic* failure = nullptr) noexcept {
        if (auto settled = side.world->Settle(); !settled) {
            return Result<PrefabSaveResult>::Failure(settled.Error());
        }

        return SavePrefab(scene.env.allocator, *scene.set, scene.lock, *side.world, input,
                          FixedId(id), failure);
    }

    // asset의 펼친 원형이다(편집기 배치 공급).
    Result<PrefabPlacementSource> Archetype(uint64 asset) noexcept {
        const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(side.source);
        return archetypes.resolve(FixedId(asset), nullptr, archetypes.user);
    }

    PackageDependencyKind DependencyOf(uint64 from, uint64 to) noexcept {
        auto entry = scene.project.index.FindById(FixedId(from));
        if (!entry) {
            return static_cast<PackageDependencyKind>(0);
        }

        for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
            if (dependency.asset == FixedId(to)) {
                return dependency.kind;
            }
        }

        return static_cast<PackageDependencyKind>(0);
    }

    PlacementScene scene;
    EditorSide side;
    bool ready = false;
};

// 저장 실패의 오류·진단 코드와 패키지 불변을 본다.
inline void CheckRefused(SaveScene& save, const PrefabSaveInput& input, uint64 id, ErrorCode error,
                         AssetDiagnosticCode code, const char* label) noexcept {
    const Snapshot before = save.Take(id);
    AssetDiagnostic failure;
    const ErrorCode actual = SaveErrorOf(save.Save(input, id, &failure));
    if (actual != error || failure.code != code || !(save.Take(id) == before)) {
        test::RecordFailure(label, __FILE__, __LINE__);
    }
}

} // namespace rocks::prefab_placement_test::save_test
