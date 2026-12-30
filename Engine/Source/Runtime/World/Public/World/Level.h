#pragma once

#include <Base/Compiler.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRefArray.h>
#include <World/Actor.h>
#include <World/LevelEntityLink.h>
#include <World/LevelExpandedReference.h>
#include <World/LevelFolder.h>
#include <World/LevelScript.h>
#include <World/WorldTypes.h>

namespace rocks {

namespace detail {
struct EntityRemapAccess;
struct LevelGraphTestAccess;
struct LevelStripAccess;
} // namespace detail

// Level 하나의 배치 기록 원소 수 한도다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 — Prefab
// 3.8절 MaxPrefabPlacementsPerLevel과 같은 값). Level::placements_의 MaxElements와 같다.
inline constexpr uint32 MaxLevelPlacements = 65536;

// Level 하나의 Actor 폴더 수 한도다(Docs/Design/RocksStrata 46.3절). Level::folders_의
// MaxElements와 같다.
inline constexpr uint32 MaxLevelFolders = 65536;

// World 안의 Actor 묶음이다. Level이 자기 Actor를 강한 GC 간선 목록으로 소유하고, World는 Level의
// 루트만 보유한다(World -> Level -> Actor -> Component). World는 시작할 때 영구(persistent) Level을
// 하나 만들며, 서브 Level은 World::CreateLevel로 추가한다. 향후 레벨 스트리밍·월드 분할의
// 로드·언로드 단위다(이번 단계는 동기 생성·파괴만 지원한다).
//
// 사용 예:
//   auto dungeon = world.CreateLevel("Dungeon");
//   if (!dungeon) { ... }
//   SpawnParams params;
//   params.level = dungeon.Value();
//   auto orc = world.SpawnActor<Orc>(params);
//   auto unloaded = world.DestroyLevel(dungeon.Value());   // 소속 Actor를 정리한 뒤 Level 회수
//
// 리플렉션(Docs/Design/ReflectionFoundations.ko.md 9.1절): WorldOnly 리플렉션 클래스다. 영속
// 필드는 actors(소속 Actor 목록)·name·placements(배치 기록)·expandedReferences(펼친 노드 참조
// 행)·entityLinks(셀 사이 참조 행)·levelScript(레벨 스크립트)이고 ReadOnly다(Spawn·정리·배치
// 동기화·참조 되살리기·레벨 스크립트 교체는 World API로만 한다). 실행 중 생성 목록 spawnedActors는
// Transient다. World 포인터·영구 여부·파괴 대기는 ROCKS_NATIVE다. 객체 그래프(graph v2 편의 API)로
// Level을 저장할 수 있지만 구조 시험용이다 — 부착 계층(parent·children)은 저장되지 않고, 로드한
// 객체는 World 장부 밖이다(편입은 레벨 패키지 단계, EngineRuntime 문서 4.6절). 그래프에 native
// 파생(ROCKS_NATIVE_TYPE) Actor가 하나라도 있으면 저장은 Unsupported다. 저장 안전 지점은 Tick
// 밖·파괴 대기 정리 뒤다.
//
// 객체 포인터는 World가 준 Borrow 범위에서만 쓴다. 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly)
class Level final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit Level(Allocator& allocator) noexcept
        : actors_(allocator), spawnedActors_(allocator), name_(allocator), placements_(allocator),
          expandedReferences_(allocator), entityLinks_(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          folders_(allocator)
#endif
    {
    }

    // 소속 Actor handle 목록이다. 게임 World는 순서를 정하지 않는다(파괴가 끝 원소와 바꿔 뗀다 —
    // Docs/Design/EngineRuntime 7.2절). 편집 World는 순서를 지켜 뗀다(배열 순서가 저장 값 —
    // LevelPackage 6.2절). 이 Level의 Borrow 범위에서만 쓰며 Spawn·정리 후 다시 얻는다.
    Span<const ObjectHandle> Actors() const noexcept {
        return actors_.View();
    }

    // 실행 중 생성(프리팹 spawn — World::AdoptActors)한 Actor handle 목록이다(Docs/Design/Prefab
    // 12.2.1절). Transient라 저장하지 않고 GC 소유 간선 역할만 한다. 순서는 정하지 않는다(파괴가 끝
    // 원소와 바꿔 뗀다). Actors()와 같이 Borrow 범위에서만 쓴다.
    Span<const ObjectHandle> SpawnedActors() const noexcept {
        return spawnedActors_.View();
    }

    StringView Name() const noexcept {
        return name_.View();
    }

    // 배치 기록이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 — 프리팹 배치 등, 원소 타입은
    // World가 모르고 원소 타입별 배치 hook이 본다). 레벨 편입 뒤 World::SpawnLevelPlacements가
    // 펼치고, 저장 직전 World::SyncLevelPlacements가 통째로 다시 만든다. Borrow 범위에서만 쓴다.
    Span<const InstancedStruct<>> Placements() const noexcept {
        return placements_.View();
    }

    // 펼친 노드 참조 행이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절 — 로드부터
    // World::ApplyLevelExpandedReferences까지와 저장 인코딩 동안에만 있다). Borrow 범위에서만 쓴다.
    Span<const LevelExpandedReference> ExpandedReferences() const noexcept {
        return expandedReferences_.View();
    }

    // 다른 스트리밍 셀의 객체를 가리키는 참조 행이다(World/LevelEntityLink.h — 셀 나누기부터
    // World::AdoptEntityLinks까지만 있다. 편집 Level에는 없다). Borrow 범위에서만 쓴다.
    Span<const LevelEntityLink> EntityLinks() const noexcept {
        return entityLinks_.View();
    }

    // 이 Level의 레벨 스크립트 Actor다(Docs/Design/LevelScript 4.1절 — actors 안의 그 Actor, 없으면
    // null). 편집 World의 World::SetLevelScript와 그 되돌리기(DestroyLevelScript·
    // RestoreLevelScript)로만 바뀐다. Borrow 범위에서만 쓴다(편입한 Level은
    // World::GetLevelScript가 파괴 대기를 빼고 돌려준다).
    ObjectHandle LevelScriptActor() const noexcept {
        return levelScript_.Handle();
    }

#if ROCKS_WITH_EDITOR_DATA
    // --- Actor 폴더(Docs/Design/RocksStrata 46.3절 — UE ULevel ActorFolders). 편집기 정리용이고
    // 쿠킹 본문·에디터 데이터 없는 빌드에는 없다. 이 함수들은 목록만 고친다 — 되돌리기 기록과 규칙
    // (이름 겹침·고리·안의 것 옮기기)은 편집 명령(EditorBackend ActorFolders)이 한다 ---

    // 폴더 목록 필드의 도구 이름이다.
    static constexpr StringView FoldersFieldName = "folders";

    // 만든 차례의 폴더 목록이다. Borrow 범위에서만 쓴다.
    Span<const LevelFolder> Folders() const noexcept {
        return folders_.View();
    }

    // id의 폴더다(없으면 null). O(n)이라 많이 찾을 때는 목록으로 색인을 만든다.
    ROCKS_WORLD_API const LevelFolder* FindFolder(const Guid& id) const noexcept;

    // 폴더를 끝에 더한다. 오류: id가 영이거나 label이 Actor::MaxLabelBytes를 넘으면
    // InvalidArgument, 있는 id AlreadyExists, MaxLevelFolders 도달 CapacityExceeded, 할당 실패
    // (모두 값은 그대로).
    //
    // 사용 예:
    //   auto id = TryNewGuid();
    //   if (id) { (void)level.AddFolder(id.Value(), "Lights", Guid{}); }
    ROCKS_WORLD_API Result<void> AddFolder(const Guid& id, StringView label,
                                           const Guid& parent) noexcept;

    // 이름·부모를 바꾼다. 오류: 없는 id NotFound, 긴 label InvalidArgument, 할당 실패(값은 그대로).
    ROCKS_WORLD_API Result<void> SetFolderLabel(const Guid& id, StringView label) noexcept;
    ROCKS_WORLD_API Result<void> SetFolderParent(const Guid& id, const Guid& parent) noexcept;

    // 폴더 하나를 뺀다(하위 폴더와 Actor는 건드리지 않는다). 오류: 없는 id NotFound.
    ROCKS_WORLD_API Result<void> RemoveFolder(const Guid& id) noexcept;
#endif

    bool IsPersistent() const noexcept {
        return persistent_;
    }

    // World 장부에 편입된(World가 만든·받아들인) Level인지다(편입하지 않은 임시 Registry의 Level은
    // 거짓 — LevelPackage 6.2절).
    bool IsAdopted() const noexcept {
        return world_ != nullptr;
    }

    // 파괴가 요청되어 정리를 기다리는 중인지다. 이 상태에서는 새 Actor를 Spawn할 수 없다.
    bool IsPendingDestroy() const noexcept {
        return pendingDestroy_;
    }

private:
    friend class World;
    // 편입 시험이 장부 밖 그래프를 손상시킨다(Private/LevelGraphTestAccess.h — Tests/ 전용).
    friend struct detail::LevelGraphTestAccess;
    // 쿠킹 전처리가 소유 배열에서 EditorOnly 객체를 빼고(LevelStrip.cpp — LevelPackage 6.2절) 셀로
    // 나눈다(LevelCellSplit.cpp — WorldStreaming 3.6절).
    friend struct detail::LevelStripAccess;
    // 레벨 인코딩이 저장 검증의 행을 잠시 넣는다(World/LevelExpandedReference.h).
    friend class LevelExpandedReferenceSwap;
    // 옮긴 Level 저장이 World를 찾는다(World/LevelTransformSaveSwap.h — Prefab 16.42절 T5).
    friend class LevelTransformSaveSwap;
    // Entity ID 다시 매기기가 편입하지 않은 사본의 배치 원소를 고친다(World/EntityRemap.h —
    // Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절).
    friend struct detail::EntityRemapAccess;

#if ROCKS_WITH_EDITOR_DATA
    LevelFolder* FindMutableFolder(const Guid& id) noexcept;
#endif

    ROCKS_NATIVE() World* world_ = nullptr;
    ROCKS_PROPERTY(ReadOnly, Required, Name = "actors", MaxElements = 1048576)
    ObjectRefArray<Actor> actors_;
    // 실행 중 생성한 Actor다(저장하지 않는다 — 레벨 저장의 집합 밖 강한 참조가 되지 않게, Prefab
    // 3.3절 9항).
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "spawnedActors", MaxElements = 1048576)
    ObjectRefArray<Actor> spawnedActors_;
    // 표시 이름이다(편집·경로 쓰기는 setter — Docs/Design/WorldEditing.ko.md 3.2절).
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "name", Edit, Category = "Level",
                   Help = "Display name of the level.")
    String name_;
    ROCKS_SETTER(AssignName, name_)
    // 배치 기록이다(Placements). MaxElements는 MaxLevelPlacements와 같다.
    ROCKS_PROPERTY(ReadOnly, Name = "placements", MaxElements = 65536)
    Array<InstancedStruct<>> placements_;
    // 펼친 노드 참조 행이다(ExpandedReferences). MaxElements는 MaxLevelExpandedReferences와 같다.
    ROCKS_PROPERTY(ReadOnly, Name = "expandedReferences", MaxElements = 65536)
    Array<LevelExpandedReference> expandedReferences_;
    // 셀 사이 참조 행이다(EntityLinks). MaxElements는 MaxLevelEntityLinks와 같다.
    ROCKS_PROPERTY(ReadOnly, Name = "entityLinks", MaxElements = 65536)
    Array<LevelEntityLink> entityLinks_;
    // 레벨 스크립트다(LevelScriptActor — 강한 간선, LD4). actors_ 안의 Actor만 가리킨다(저장 검증
    // LD5).
    ROCKS_PROPERTY(ReadOnly, Name = "levelScript")
    ObjectRef<LevelScript> levelScript_;
#if ROCKS_WITH_EDITOR_DATA
    // Actor 폴더다(Folders — EditorOnly라 쿠킹 본문에 없다). Edit은 편집 명령이 쓰기 위해서다.
    // MaxElements는 MaxLevelFolders와 같다.
    ROCKS_PROPERTY(EditorOnly, Edit, Name = "folders", MaxElements = 65536, Category = "Level",
                   Help = "Folders that organize the actors of the level in the editor.")
    Array<LevelFolder> folders_;
#endif
    ROCKS_NATIVE() bool persistent_ = false;
    ROCKS_NATIVE() bool pendingDestroy_ = false;
};

} // namespace rocks
