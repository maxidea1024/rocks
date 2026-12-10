#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabSpawn.h>

// 프리팹을 편집 World로 열기다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.7절 PF3d). 원형을 편집
// World의 Level에 영속 Actor로 펼치고(PlacePrefabArchetype), 저장(SavePrefab)이 물을 NodeGuid를
// 기억하는 세션을 채운다 — 다시 저장해도 Actor·Component의 NodeGuid가 그대로다.
//
// 사용 예(편집기 — 프리팹 편집 열기·저장):
//   PrefabEditSession session(allocator);
//   if (auto opened = OpenPrefabForEditing(prefabs, archetype, level, session); !opened) { ... }
//   ... 편집(AddComponent 등) ...
//   PrefabSaveInput input;
//   input.roots = session.Actors();
//   input.guids = session.Guids();
//   auto saved = SavePrefab(allocator, set, lock, world, input, session.Asset());
//
// 스레드: 편집기 게임 스레드(World 소유 스레드) 전용이다.
namespace rocks {

// 연 프리팹 하나의 편집 상태다: 연 Actor(원형 root 순서)와 노드 대응표(handle → NodeGuid —
// Actor·선언 subobject가 아닌 노드만. Actor는 entityGuid, 선언 subobject는 소유 노드에서
// 파생되므로 저장이 묻지 않는다). 대응표에 없는 노드(편집 중 더한 Component)는 처음 물을 때
// 무작위 NodeGuid를 발급해 기억한다(같은 노드에 같은 값 — PrefabNodeGuids 계약).
//
// 수명: World·PrefabWorld와 묶이지 않는다(handle만 쥔다). 닫기는 호출자가 연 Actor를 파괴하고
// 세션을 버린다. Guids()가 돌려준 콜백은 세션을 가리키므로 세션보다 오래 쓰지 않는다.
class ROCKS_PREFABEDITOR_API PrefabEditSession {
public:
    explicit PrefabEditSession(Allocator& allocator) noexcept;
    PrefabEditSession(const PrefabEditSession&) = delete;
    PrefabEditSession& operator=(const PrefabEditSession&) = delete;

    // 연 프리팹의 AssetId다(열기 전·실패 뒤 0).
    AssetId Asset() const noexcept {
        return asset_;
    }

    // 연 Actor다(원형 root 순서 — 열 때 값으로 고정된다). 편집 중 Actor를 더하거나 지우지 않았으면
    // SavePrefab의 roots로 쓴다. 더하거나 지웠으면 저장할 때 Level의 영속 actors에서 다시 모은다
    // (PF3d 한계 — 세션은 Actor 목록 변경을 따라가지 않는다).
    Span<const ObjectHandle> Actors() const noexcept {
        return actors_.View();
    }

    // node의 NodeGuid다. 대응표에 없으면 무작위로 발급해 기억한다. 오류: node가 null
    // InvalidArgument, 발급·할당 실패.
    Result<Guid> NodeGuid(ObjectHandle node) noexcept;

    // SavePrefab에 넘길 NodeGuid 콜백이다(이 세션을 가리킨다).
    PrefabNodeGuids Guids() noexcept;

    // 지운 노드를 대응표에서 뺀다(없으면 아무것도 안 한다). undo할 수 있는 삭제에서는 부르지
    // 않는다(구조 복원이 같은 handle로 되살린다 — 지우면 undo 뒤 새 NodeGuid가 붙는다).
    void Forget(ObjectHandle node) noexcept;

    // 대응표 항목 수다.
    usize NodeCount() const noexcept {
        return nodes_.Count();
    }

    // 비운다(열기 전 상태).
    void Clear() noexcept;

private:
    // friend 선언이 첫 선언이라 export 속성을 같이 둔다(DLL 빌드의 재선언 속성 오류 방지).
    friend ROCKS_PREFABEDITOR_API Result<void>
    OpenPrefabForEditing(PrefabWorld&, const SharedPtr<const PrefabArchetype>&, ObjectHandle,
                         PrefabEditSession&, AssetDiagnostic*) noexcept;

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept;

    AssetId asset_{};
    Array<ObjectHandle> actors_;
    HashMap<ObjectHandle, Guid> nodes_;
};

// archetype(편집기 구성으로 해석한 원형)을 편집 World의 level에 열고 out을 채운다(12.7절):
// out을 비우고 대응표·Actor 목록 용량을 먼저 확보한 뒤 PlacePrefabArchetype으로 펼치고, 선언
// subobject가 아니고 root가 아닌 노드(World 본문에서 root ⇔ Actor — 저장이 NodeGuid를 묻는
// 노드)의 handle → 원형 NodeGuid를 대응표에 넣고 Actor handle과 AssetId를 기억한다. 실패하면 out은
// 빈 채고 World에 아무것도 남지 않는다(할당은 편입 전에 끝낸다). failure는 들어올 때 비운다.
//
// 오류: 용량 확보 실패 OutOfMemory, PlacePrefabArchetype의 오류(편집 World·편집기 구성 아님
// Unsupported, 같은 Entity ID가 이미 있음 AlreadyExists 등).
ROCKS_PREFABEDITOR_API Result<void>
OpenPrefabForEditing(PrefabWorld& prefabs, const SharedPtr<const PrefabArchetype>& archetype,
                     ObjectHandle level, PrefabEditSession& out,
                     AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
