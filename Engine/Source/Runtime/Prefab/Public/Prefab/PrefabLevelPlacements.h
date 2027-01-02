#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/InstancedStruct.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabSpawn.h>
#include <World/LevelPlacementSyncPurpose.h>

// 레벨 배치 기록의 Prefab 몫이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e2). World
// Level의 PrefabPlacement 원소를 레벨 편입 뒤 추적 spawn하고(spawn hook), 저장 직전 동기화는
// 편집기가 더한 sync 몫(PrefabEditor PrefabPlacementSync)에 넘긴다. UE 5.8 Level Instance 액터가
// 로드 때 world asset을 펼치는 자리다.
//
// 사용 예(편집기 — 레벨 열기 전에 묶는다):
//   PrefabEditorArchetypes source{&set, &cache, &types, &allocator};
//   auto placements = PrefabLevelPlacements::Create(allocator, prefabs,
//                                                   MakePrefabPlacementArchetypes(source));
//   auto opened = OpenLevel(allocator, set, world, levelId);   // 배치를 펼친다
//
// 스레드: World 소유 스레드(Game) 전용이다.
namespace rocks {

struct LevelPlacementMember;

// 배치 하나의 원형 공급 결과다(14.7절 PF5e3).
struct PrefabPlacementSource {
    // PrefabWorld와 같은 구성의 해석된 원형이다.
    SharedPtr<const PrefabArchetype> archetype;
    // 게임 형태의 원형 상주 lease다(편집기 형태는 빈 값). 있으면 spawn이 장부에 사본을 쥐어 상주가
    // 펼친 Actor 수명을 따른다 — lease.Asset()은 배치 에셋과 같아야 한다.
    AssetLease lease;
};

// 배치 원형 공급이다. 편집기 형태는 PrefabEditor MakePrefabPlacementArchetypes, 게임 형태는
// MakeResidentPrefabArchetypes다.
struct PrefabPlacementArchetypes {
    // asset 원형을 돌려준다(null 원형은 계약 위반 — spawn이 InvalidArgument로 센다). 오류는 그
    // 배치의 실패이고 진단은 failure(null 가능)에 담는다.
    Result<PrefabPlacementSource> (*resolve)(AssetId asset, AssetDiagnostic* failure,
                                             void* user) noexcept = nullptr;
    // 펼칠 배치의 사본을 resolve가 줄 원형에 맞춘다(null이면 그대로). SpawnPrefabPlacement가
    // 원형을 찾기 전에 부른다. 보관하는 원소와 저장하는 기록은 바꾸지 않는다. 오류는 그 배치의
    // 실패다. Tryout이 편집 레벨의 배치를 쿠킹 모양으로 바꿀 때 쓴다(Docs/Design/Prefab
    // 16.45.16절).
    Result<void> (*adapt)(PrefabPlacement& placement, AssetDiagnostic* failure,
                          void* user) noexcept = nullptr;
    // 참이면 쿠킹 구성에서도 맞지 않는 override를 진단만 남기고 펼친다
    // (SpawnPrefabParams::acceptStaleOverrides).
    bool acceptStaleOverrides = false;
    // resolve와 adapt에 그대로 넘긴다. PrefabLevelPlacements보다 오래 산다.
    void* user = nullptr;
};

class PrefabLevelPlacements;

// 편집기가 더하는 배치 동기화 몫이다(Prefab은 override 수집을 모른다). level의 PrefabPlacement
// 원소를 out 끝에 더한다(World 배치 sync hook 계약 — 다른 타입·빈 원소 금지). purpose는 World
// sync가 받은 까닭 그대로다(레벨 저장·Tryout 복제 — 담을 수 있는 것이 다르다, 15.29.19절).
struct PrefabPlacementSyncHook {
    Result<void> (*sync)(PrefabLevelPlacements& placements, ObjectHandle level,
                         LevelPlacementSyncPurpose purpose, Array<InstancedStruct<>>& out,
                         void* user) noexcept = nullptr;
    // sync에 그대로 넘긴다. ClearSync까지 살아 있다.
    void* user = nullptr;
};

// 누적 계수다(시험·진단).
struct PrefabPlacementStats {
    // 추적 spawn한 배치 수다.
    uint64 spawned = 0;
    // 펼치지 못한 배치 수다(spawn hook과 SpawnPrefabPlacement 실패).
    uint64 failed = 0;
    // 저장한 baseRevision과 지금 원형 revision이 달랐던 배치 수다(Warning
    // PrefabPlacementRevisionChanged — 편집기의 레벨 dirty 표시는 ST 몫).
    uint64 revisionChanged = 0;
};

// World 하나의 PrefabPlacement 원소 배치 hook이다(World::BindLevelPlacementHooks — 타입
// GeneratedType<PrefabPlacement>::Id()). spawn과 sync를 함께 묶는다: sync 몫(SetSync)이 없으면
// sync는 지금 PrefabPlacement 원소를 그대로 옮겨 적는다(게임 World — 배치 기록을 바꾸지 않는다).
// spawn hook이 펼치지 못한 원소는 사본을 보관하고 sync 몫이 그것을 다시 낸다(Docs/Design/Prefab
// 16.6a절 — World 배치 hook 계약: 펼치지 못한 배치를 저장이 조용히 지우지 않는다).
//
// 수명: PrefabWorld·World보다 먼저, sync 몫(PrefabPlacementSync)보다 나중에 없앤다. 소멸이 묶음을
// 푼다 — 푸는 것이 실패하면(배치 hook 안 Busy, 남이 푼 NotFound) 해제된 객체가 hook 표에 남고, sync
// 몫이 남아 있으면 그 주인이 해제된 서비스를 가리키므로 둘 다 계약 위반이다(Error 로그 뒤
// platform::Fatal).
class ROCKS_PREFAB_API PrefabLevelPlacements {
public:
    // prefabs의 World에 PrefabPlacement hook을 묶는다. 오류: resolve null InvalidArgument,
    // World::BindLevelPlacementHooks의 오류(이미 묶임 AlreadyExists, 종료 뒤 ShuttingDown, 배치
    // hook 안 Busy, 한도 CapacityExceeded), 할당 실패.
    static Result<UniquePtr<PrefabLevelPlacements>>
    Create(Allocator& allocator, PrefabWorld& prefabs,
           const PrefabPlacementArchetypes& archetypes) noexcept;

    // UniquePtr::TryMake가 쓴다(Create로 만든다).
    PrefabLevelPlacements(Allocator& allocator, PrefabWorld& prefabs,
                          const PrefabPlacementArchetypes& archetypes) noexcept;
    ~PrefabLevelPlacements();
    PrefabLevelPlacements(const PrefabLevelPlacements&) = delete;
    PrefabLevelPlacements& operator=(const PrefabLevelPlacements&) = delete;

    PrefabWorld& Prefabs() const noexcept {
        return *prefabs_;
    }

    // 배치 사본·임시 목록의 allocator다.
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    const PrefabPlacementArchetypes& Archetypes() const noexcept {
        return archetypes_;
    }

    // 원형 공급을 바꾼다. 펼친 추적 인스턴스나 보관한 배치가 없을 때만 된다(앞 공급의 원형과
    // 섞이지 않게). 성공한 뒤에는 앞 공급을 부르지 않는다. 오류: resolve null InvalidArgument,
    // 인스턴스·보관 배치가 있거나 배치를 펼치는 중·sync 몫 실행 중 Busy.
    Result<void> ReplaceArchetypes(const PrefabPlacementArchetypes& archetypes) noexcept;

    const PrefabPlacementStats& Stats() const noexcept {
        return stats_;
    }

    // 편집기 sync 몫을 둔다(World 묶음은 그대로). 몫은 하나다 — 앞 몫을 조용히 덮지 않는다.
    // 오류: sync null InvalidArgument, sync 몫 실행 중 Busy, 이미 몫이 있음 AlreadyExists(Error
    // 로그).
    Result<void> SetSync(const PrefabPlacementSyncHook& hook) noexcept;

    // 지금 걸린 sync 몫이다. 없으면 sync가 null이다.
    const PrefabPlacementSyncHook& SyncHook() const noexcept {
        return sync_;
    }

    // user가 둔 sync 몫을 지운다(sync는 원소를 그대로 옮겨 적는다). 지금 몫의 user가 user가
    // 아니거나 몫이 없으면(남의 몫을 지우면 새 배치가 조용히 저장에서 빠진다), sync 몫 실행
    // 중이면(실행 중인 몫의 user가 사라진다) 계약 위반이다(Error 로그 뒤 platform::Fatal).
    void ClearSync(const void* user) noexcept;

    // level에서 spawn hook이 펼치지 못해 보관한 배치 원소 수다(Docs/Design/Prefab 16.6a절 — 저장
    // sync가 원래 byte 그대로 다시 내고 RetryFailedPrefabPlacements가 다시 펼친다). 보관하지 못한
    // 원소는 세지 않는다(spawn hook이 오류를 돌려줘 World가 그 Level의 저장 sync를 거부한다).
    // 레코드가 없어진 Level이면 0이다.
    uint32 FailedCount(ObjectHandle level) const noexcept;

    // level의 보관 원소 사본을 instanceGuid GuidLess 순으로 out 끝에 더한다(sync 몫이 추적 기록과
    // 섞어 낸다 — 16.6a절). 오류: 할당 실패(out은 그대로).
    //
    // 사용 예(sync 몫):
    //   Array<InstancedStruct<>> kept(allocator);
    //   if (auto listed = placements.CollectFailed(level, kept); !listed) { return listed; }
    Result<void> CollectFailed(ObjectHandle level, Array<InstancedStruct<>>& out) const noexcept;

    // 편집 길이 잃은 추적 인스턴스의 배치 기록 placement를 level 보관에 넣는다(Docs/Design/Prefab
    // 16.22절 — PrefabEditor 전파·되돌리기의 다시 spawn이 실패해 인스턴스를 잃은 경우): 펼치지 못한
    // 배치와 같이 저장 sync가 그 기록을 내고 RetryFailedPrefabPlacements가 다시 펼친다(저장이
    // 배치를 조용히 지우지 않는다). 사본은 이 서비스 allocator로 만든다. 빈 instanceGuid도
    // 받는다(펼치지 못한 배치와 같이 다시 시도가 InvalidArgument로 보관에 남긴다). 저장 sync는
    // 보관 기록의 추가 중첩(NestedInstance)도 거부한다(16.23절).
    //
    // 사용 예:
    //   if (auto kept = placements.KeepPlacement(level, placement); !kept) { ... }
    //
    // 오류: level이 이 World의 Level이 아님(레코드 없음) StaleHandle, 할당 실패(보관은 그대로).
    // RetryFailedPrefabPlacements 안에서 부르면 계약 위반이다(Error 로그 뒤 platform::Fatal).
    Result<void> KeepPlacement(ObjectHandle level, const PrefabPlacement& placement) noexcept;

    // level이 보관한 배치 가운데 instanceGuid의 첫 원소를 보관에서 꺼내 out에 옮긴다(Docs/Design/
    // Prefab/38-Pf10Stages.ko.md 16.45.17절 — 펼치지 못한 배치를 편집기에서 지운다). 꺼낸 배치는
    // 저장 sync가 내지 않고 다시 펼치지도 않는다. 원소는 복사하지 않으므로 그대로 돌려주면 다시
    // 저장한 byte가 같다. 소유 스레드에서 부른다.
    //
    // 사용 예:
    //   InstancedStruct<> element;
    //   if (auto taken = placements.TakeKept(level, guid, element); !taken) { return taken; }
    //   ... undo ...
    //   return placements.ReturnKept(level, element);
    //
    // 오류: level이 이 World의 Level이 아님 StaleHandle, 그런 원소가 없음 NotFound(out은 그대로).
    // RetryFailedPrefabPlacements 안에서 부르면 계약 위반이다(KeepPlacement와 같다).
    Result<void> TakeKept(ObjectHandle level, const Guid& instanceGuid,
                          InstancedStruct<>& out) noexcept;

    // TakeKept로 꺼낸 element를 level 보관에 돌려준다. 같은 instanceGuid의 원소보다 앞에 두므로,
    // 꺼낸 순서의 거꾸로 돌려주면 처음 순서가 된다. 성공하면 element는 빈다.
    //
    // 오류: level이 이 World의 Level이 아님 StaleHandle, element가 PrefabPlacement가 아님(빈 값
    // 포함) TypeMismatch, 할당 실패 OutOfMemory. 실패하면 element와 보관은 그대로다.
    Result<void> ReturnKept(ObjectHandle level, InstancedStruct<>& element) noexcept;

private:
    friend struct PrefabLevelPlacementsAccess;

    // spawn hook이 펼치지 못한 배치 원소다(16.6a절).
    struct FailedPlacement {
        ObjectHandle level;
        // 원소의 instanceGuid다(정렬 열쇠 — 비었거나 같은 값의 원소도 따로 둔다).
        Guid instanceGuid;
        // 원래 원소 사본(PrefabPlacement)이다.
        InstancedStruct<> element;
    };

    static Result<uint32> OnSpawn(World& world, ObjectHandle level, Span<const uint32> elements,
                                  void* user) noexcept;
    static Result<void> OnSync(World& world, ObjectHandle level, LevelPlacementSyncPurpose purpose,
                               Array<InstancedStruct<>>& out, void* user) noexcept;
    // actor를 펼친 추적 인스턴스다(instanceGuid — 배치 기록 값). 추적 Actor가 아니면 빈 값이다.
    static LevelPlacementMember OnMemberOf(World& world, ObjectHandle actor, void* user) noexcept;
    // level이 이 World의 Level인지다(레코드가 있음).
    bool LevelAlive(ObjectHandle level) const noexcept;
    // Level 레코드가 없어진 보관 항목을 지운다(World에 Level 파괴 통지가 없다 — 16.6a절).
    void PruneFailed() noexcept;
    // level의 index 원소를 보관한다. 다시 시도 중에 불리면 계약 위반이다(다시 시도가 쥔 보관 원소가
    // 옮겨진다 — Error 로그 뒤 platform::Fatal). 오류: 사본·보관 할당 실패 등(Error 로그 —
    // OnSpawn이 hook 오류로 돌려줘 World가 Save sync를 거부한다).
    Result<void> KeepFailed(World& world, ObjectHandle level, uint32 index) noexcept;
    // 보관 넣기 전 검사다: 다시 시도 중이면 Fatal, 없어진 Level 항목을 지운다.
    void BeginKeep() noexcept;
    // entry를 instanceGuid 순 자리(같은 Guid 뒤)에 넣는다. 오류: 할당 실패.
    Result<void> InsertFailed(FailedPlacement&& entry) noexcept;

    Allocator& allocator_;
    PrefabWorld* prefabs_ = nullptr;
    PrefabPlacementArchetypes archetypes_;
    PrefabPlacementSyncHook sync_;
    PrefabPlacementStats stats_;
    // 보관 배치다(instanceGuid GuidLess 순, 같은 Guid는 넣은 순 — 16.6a절).
    Array<FailedPlacement> failed_;
    // sync 몫 실행 깊이다(0이 아니면 SetSync Busy·ClearSync Fatal).
    uint32 syncing_ = 0;
    // RetryFailedPrefabPlacements 깊이다(0이 아니면 KeepFailed Fatal).
    uint32 retrying_ = 0;
    // 배치를 펼치는 깊이다(0이 아니면 ReplaceArchetypes Busy — 공급을 부르는 중이다).
    uint32 spawning_ = 0;
    bool bound_ = false;
};

// 배치 하나를 level에 추적 spawn한다(spawn hook과 편집 undo 공용 — 같은 기록이면 같은 파생 Entity
// ID·값이다). 원형을 placements.Archetypes()로 공급받아 추적 spawn(tracked, instanceGuid,
// transform, level, 비지 않은 overrides)한다: 공급 lease가 있으면 SpawnPrefab(lease — 장부가 사본을
// 쥔다), 없으면 SpawnPrefabArchetype이다. Editor 구성이면 원형 revision이 baseRevision과 다를 때
// Warning(PrefabPlacementRevisionChanged) 뒤 지금 원형으로 계속한다(revisionChanged는 spawn이
// 성공한 배치만 센다). Cooked 구성은 ResolvePrefabPlacement가 쿠킹 키로 대조해 다르면 거부한다.
// issues는 SpawnPrefabArchetype과 같고 failure는 들어올 때 비운 뒤 resolve·spawn의 진단을 받는다
// (진단 없는 실패도 error·asset을 채운다). 성공·실패는 Stats에 센다. overrides에 NestedInstance
// 추가 노드가 있으면 MakePlacementLayeredArchetype으로 층 원형을 만들어 그 원형으로 spawn한다
// (Docs/Design/Prefab 15.29.15절 — 편집 undo·배치 sync·복사·중첩 열기가 한 곳, Cooked 구성은
// 29-Pf8Cook.ko.md 16.37.3절 B9 4 — 게임 형태면 층 원형이 기준·층 lease를 쥔다). 공급에 adapt가
// 있으면 placement의 사본을 맞춘 뒤 그 사본으로 펼친다.
//
// 사용 예(편집 undo — 삭제 전에 Capture한 기록으로 되살리기):
//   auto restored = SpawnPrefabPlacement(placements, level, captured);
//
// 오류: 빈 instanceGuid·빈 prefab·resolve가 null 원형 InvalidArgument, 공급 lease·원형의 에셋이
// 배치 에셋과 다름 InvalidArgument(공급 계약 위반), Level의 레벨 Transform 조회 오류(이 World의
// Level이 아님 StaleHandle — 배치 transform은 레벨 좌표라 레벨 Transform을 씌워 spawn한다,
// Docs/Design/Prefab 16.42절 T4), adapt·resolve 오류 그대로, 층 원형 만들기 오류
// (MakePlacementLayeredArchetype), SpawnPrefab·SpawnPrefabArchetype의 오류(같은 열쇠의 추적
// 인스턴스 AlreadyExists, Level StaleHandle·Destroyed 등), 추적 id가 무효(인스턴스 hook 구간 실패)
// InvalidArgument.
ROCKS_PREFAB_API Result<PrefabInstanceId>
SpawnPrefabPlacement(PrefabLevelPlacements& placements, ObjectHandle level,
                     const PrefabPlacement& placement, Array<PrefabOverrideIssue>* issues = nullptr,
                     AssetDiagnostic* failure = nullptr) noexcept;

// 배치 하나를 공급에 묻지 않고 archetype으로 추적 spawn한다. 이미 놓인 인스턴스의 사본을 만들 때
// 쓴다(Docs/Design/Prefab/41-Pf10dDuplicate.ko.md 16.45.20절). 공급은 열어 둔 prefab의 지금 값으로
// 원형을 만들므로, 저장하지 않은 편집이 사본에만 나타나는 것을 막는다. archetype은 그 인스턴스의
// PrefabInstanceRecord::archetype이다(층까지 쌓은 것이라 층을 다시 쌓지 않는다). 공급의 adapt는
// 부르지 않는다. issues와 failure, Stats는 SpawnPrefabPlacement와 같다.
//
// 사용 예:
//   const SharedPtr<const PrefabArchetype> archetype = record->archetype;   // spawn 전에 복사한다
//   auto copy = SpawnPrefabPlacementAs(placements, level, captured, archetype);
//
// 오류: 빈 instanceGuid·null 원형·다른 에셋의 원형 InvalidArgument, 편집기 구성이 아닌 원형
// Unsupported(게임 형태는 lease로 펼친다), 그 밖은 SpawnPrefabPlacement의 펼치기 오류와 같다.
ROCKS_PREFAB_API Result<PrefabInstanceId> SpawnPrefabPlacementAs(
    PrefabLevelPlacements& placements, ObjectHandle level, const PrefabPlacement& placement,
    const SharedPtr<const PrefabArchetype>& archetype, Array<PrefabOverrideIssue>* issues = nullptr,
    AssetDiagnostic* failure = nullptr) noexcept;

// 배치 하나의 spawn 원형 해석 결과다(ResolvePrefabPlacement).
struct PrefabPlacementResolved {
    // 공급이 준 기준 원형과 lease다(원형·lease의 에셋은 배치 에셋).
    PrefabPlacementSource source;
    // 층 원형이다(집합에 NestedInstance 추가 노드가 있으면 — 아니면 null). 게임 형태면 기준 lease는
    // 층 원형으로 옮겨 가 source.lease는 빈다.
    SharedPtr<const PrefabArchetype> layered;

    // spawn할 원형이다(층 원형이 있으면 그것, 없으면 기준 원형).
    const SharedPtr<const PrefabArchetype>& Spawned() const noexcept {
        return layered.Get() != nullptr ? layered : source.archetype;
    }
};

// SpawnPrefabPlacement가 spawn 전에 하는 원형 해석이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md
// 16.18절 — 편집기 전파가 같은 길로 다음 원형을 얻는다): 빈 instanceGuid·빈 prefab 검사 → 공급
// resolve → 공급 계약(null 원형·다른 에셋의 원형·lease) → Cooked 구성 원형이면 ResolvedRevision과
// baseRevision 대조(레벨 쿠커가 쿠킹 키로 맞춘다 — Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절
// B4) → 집합에 NestedInstance 추가 노드가 있으면 편집기 형태의 상주 lease 거부(15.29.19절 R3)와
// MakePlacementLayeredArchetype(게임 형태면 기준 lease를 층 원형에 옮김) → Cooked 구성이면
// layerRevisions와 층 G 키 대조(B9 4). Stats는 세지 않고 Editor 구성 revision 비교도 하지 않는다
// (SpawnPrefabPlacement 몫). failure는 들어올 때 비운다.
//
// 사용 예(편집기 전파 — 지금 기록 S로 다음 원형):
//   auto resolved = ResolvePrefabPlacement(placements, captured, &failure);
//   if (!resolved) { return resolved.Error(); }
//   const SharedPtr<const PrefabArchetype>& next = resolved.Value().Spawned();
//
// 오류: 빈 instanceGuid·빈 prefab·null 원형 InvalidArgument, 공급 원형·lease의 에셋이 배치 에셋과
// 다름 InvalidArgument(Error 로그), resolve 오류 그대로, Cooked 원형 키와 baseRevision 다름
// Unsupported·PrefabCookedRevisionMismatch(Error 로그 — 레벨을 다시 쿠킹), 편집기 형태의 추가 중첩
// + 상주 lease Unsupported(Error 로그), MakePlacementLayeredArchetype의 오류, Cooked 구성
// layerRevisions 수 다름(asset = 배치 prefab)·값 다름(asset = 그 G) Unsupported·
// PrefabCookedRevisionMismatch(Error 로그).
ROCKS_PREFAB_API Result<PrefabPlacementResolved>
ResolvePrefabPlacement(PrefabLevelPlacements& placements, const PrefabPlacement& placement,
                       AssetDiagnostic* failure = nullptr) noexcept;

// level에 보관한 배치(spawn hook이 펼치지 못한 원소 — Docs/Design/Prefab 16.6a절)를 instanceGuid
// GuidLess 순으로 SpawnPrefabPlacement로 다시 펼치고, 성공한 것은 보관에서 뺀 뒤 아직 펼치지 못한
// 보관 수를 돌려준다. 실패한 배치는 Error 로그(PrefabPlacementSpawnFailed) 뒤 보관에 남는다(Stats
// failed에도 센다). 잃음 표지는 다시 시도하지 않는다. prefab을 되살리거나 고친 저장 뒤
// RebasePrefabWorldInstances가 처음에 부른다.
//
// 사용 예:
//   auto remaining = RetryFailedPrefabPlacements(placements, level);
//
// 오류: 이 World의 Level이 아님 StaleHandle, 파괴 대기 Level Destroyed(World::CheckPlacementLevel).
ROCKS_PREFAB_API Result<uint32> RetryFailedPrefabPlacements(PrefabLevelPlacements& placements,
                                                            ObjectHandle level) noexcept;

// 층 원형을 배치 공급으로 만든다(Docs/Design/Prefab 15.29.15절, Cooked는 29-Pf8Cook.ko.md 16.37.3절
// B9): set의 NestedInstance 추가 노드마다 그 prefab 원형을 placements.Archetypes().resolve로 얻어
// (원형 에셋 = 요청 에셋) base 위에 MakePrefabLayeredArchetype한다(name pool은 World Registry의
// 것 — 공급과 같다). base는 그 공급이 준 기준 원형이다. 게임 형태(Prefabs().Assets() 있음)면
// baseLease(null 가능 — 옮겨 간다)와 G 공급 lease를 층 원형이 쥔다. 편집기 형태는 lease 있는 G
// 공급을 거부한다(15.29.19절 R3). SpawnPrefabPlacement와 variant 편집 열기가 부른다.
//
// 사용 예(variant 열기):
//   auto layered = MakePlacementLayeredArchetype(placements, base, copied.overrides, nullptr,
//                                                failure);
//
// 오류(failure 진단 — 층 prefab 공급 실패면 그 prefab): 층 prefab resolve 오류 그대로, 공급
// 원형이 null이거나 다른 에셋의 것 InvalidArgument(Error 로그), 편집기 형태의 lease 있는 G 공급
// Unsupported(Error 로그), MakePrefabLayeredArchetype의 오류, 할당 실패.
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
MakePlacementLayeredArchetype(PrefabLevelPlacements& placements,
                              const SharedPtr<const PrefabArchetype>& base,
                              const PrefabOverrideSet& set, AssetLease* baseLease,
                              AssetDiagnostic* failure = nullptr) noexcept;

// 게임 형태 원형 공급이다(14.7절 PF5e3): resolve는 prefabs의 AssetManager에서 상주 lease를 얻고
// (AcquireResidentLease — 레벨 편입 때 배치 prefab은 레벨의 Hard 의존이라 상주다) 그 원형을
// GetLeasedPrefabArchetype으로 얻는다. prefabs는 결과 공급보다 오래 산다.
//
// 사용 예(게임 World — PrefabSubsystem이 묶는다):
//   auto placements = PrefabLevelPlacements::Create(allocator, prefabs,
//                                                   MakeResidentPrefabArchetypes(prefabs));
//
// resolve 오류(failure는 error·asset): 편집기 형태(AssetManager 없음) Unsupported, 상주가 아님
// NotReady(Error 로그 PrefabPlacementNotResident), 매니페스트에 없음 NotFound,
// AcquireResidentLease· GetLeasedPrefabArchetype의 오류.
ROCKS_PREFAB_API PrefabPlacementArchetypes
MakeResidentPrefabArchetypes(PrefabWorld& prefabs) noexcept;

} // namespace rocks
