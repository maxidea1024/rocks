#pragma once

#include <Base/Compiler.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/FieldCodecPolicy.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabAsset.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <World/ComponentAnchorFrame.h>
#include <World/Physics/SpawnCollisionMethod.h>
#include <World/WorldTypes.h>

// 프리팹 실행 중 생성(spawn)이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.4·12.5절 PF3c). 원형
// 본문을 World registry에 해석하고(WorldBody — 생성 출처 PrefabNode, 복제 제외 필드는 생성자 값)
// Actor 묶음으로 World에 편입한다(World::AdoptActors — 실행 중 생성 목록, 인스턴스 하나가 원자 hook
// 구간 하나). 추적하지 않는 spawn은 Actor마다 World 장부 칸 하나(원형별 장부 자리 번호) 말고 아무
// 상태도 남기지 않는다. 추적 spawn(tracked)은 인스턴스 항목(Prefab/PrefabInstance.h — 14.5절)을
// 더 남기고 Actor 둘째 칸에 그 자리를 쓴다.
//
// 사용 예(게임 — 원형 lease를 쥔 쪽):
//   PrefabWorldDesc desc;
//   desc.world = &world;
//   desc.cache = &cache;
//   desc.assets = &manager;
//   auto prefabs = PrefabWorld::Create(allocator, desc);
//   SpawnPrefabParams params;
//   params.level = world.PersistentLevel();
//   params.transform.translation = Vec3d(100, 0, 0);
//   auto spawned = SpawnPrefab(*prefabs.Value(), lease, params);
//   if (spawned) { use(spawned.Value().actors); }
namespace rocks {

class World;
struct PrefabOverrideSet;

// 프리팹 파생 Entity ID 도메인이다(12.4절 — 형식을 바꾸면 버전을 올린다).
inline constexpr char PrefabNodeIdDomain[] = "Rocks.Prefab.NodeId.v1";

// 인스턴스 instance의 원형 노드 node(NodeGuid)가 World 안에서 갖는 Entity ID다(12.4절):
// DeriveGuid(PrefabNodeIdDomain, [GuidBytes(instance), 주소]) — 주소 = 경로 원소 수 u32 LE(PF3은 0)
// + GuidBytes(node). 결정적이라 배치·네트워크가 같은 값을 만든다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   const Guid entity = DerivePrefabEntityId(spawned.instanceGuid, archetype.NodeInfo()[0].node);
ROCKS_PREFAB_API Guid DerivePrefabEntityId(const Guid& instance, const Guid& node) noexcept;

// 중첩 주소 (path, node)의 주소 entity다(Docs/Design/Prefab 15.2절 P6-D3 접기):
// AddressEntity([], X) = X, AddressEntity([N1] + rest, X) = DerivePrefabEntityId(N1,
// AddressEntity(rest, X)) — 뒤에서부터 감싼다. 인스턴스 I 안 Entity ID는
// DerivePrefabEntityId(I, AddressEntity(path, node))다(중첩 인스턴스 N 안 노드 X를 N의 인스턴스
// Guid로 spawn한 값과 같다). 펼친 본문의 Actor entityGuid·SoftEntityId가 이 값이다. 어느
// 스레드에서나 부른다.
//
// 사용 예:
//   const Guid entity = DerivePrefabEntityId(instanceGuid,
//                                            DerivePrefabAddressEntity(path.View(), node));
ROCKS_PREFAB_API Guid DerivePrefabAddressEntity(Span<const Guid> path, const Guid& node) noexcept;

// 파생 틀 frame(PrefabPlacement::entityFrame — 비면 [instanceGuid])인 인스턴스 instanceGuid의
// 인스턴스 지역 Entity e(원형 NodeEntity 또는 추가 노드 NodeGuid)가 갖는 Entity ID다
// (Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2): DerivePrefabAddressEntity(frame, e).
// 틀이 비면 DerivePrefabEntityId(instanceGuid, e)와 같다. 한 층 풀기가 남긴 인스턴스는 바깥
// 인스턴스 Guid부터 시작하는 틀을 지녀 풀기 전 Entity를 bit까지 그대로 낸다. 어느 스레드에서나
// 부른다.
//
// 사용 예:
//   const Guid entity = PrefabInstanceEntity(record.instanceGuid, record.entityFrame.View(),
//                                            archetype.NodeEntity(node));
ROCKS_PREFAB_API Guid PrefabInstanceEntity(const Guid& instanceGuid, Span<const Guid> frame,
                                           const Guid& entity) noexcept;

// archetype 경로 표 path번 행(PrefabArchetype::Paths() — 노드의 경로 번호는 NodePaths())의 앵커
// frame이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.27절 PF6d3 리뷰 반영): 그 행 중첩
// transform을 가장 안쪽부터 MakeComponentAnchorFrame(World/World.h)으로 합성한다. 추적 spawn이
// root마다 두는 frame이 이 값이고, 편집기가 원형에서 붙어 있던 중첩 root를 인스턴스에서 뗄 때도 이
// 값을 둔다(relative = 월드 행렬 × (frame × 인스턴스 앵커)의 역, 그다음 SetComponentAnchor(root,
// 인스턴스 앵커, frame) — 붙어 있던 root는 앵커가 없어 GetComponentAnchorFrame으로 읽을 frame이
// 없다). 0번 행(빈 경로)은 항등이다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   auto frame = MakePrefabPathAnchorFrame(archetype, archetype.NodePaths()[node]);
//   if (!frame) { return frame.Error(); }
//
// 오류: path가 행 수 이상 InvalidArgument, 행 깊이가 MaxPrefabNestingDepth 초과 CorruptData,
// MakeComponentAnchorFrame의 오류(유효하지 않은 transform InvalidArgument).
ROCKS_PREFAB_API Result<ComponentAnchorFrame>
MakePrefabPathAnchorFrame(const PrefabArchetype& archetype, uint32 path) noexcept;

// 추적 인스턴스의 World 안 열쇠다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 — 같은 레벨
// 패키지를 레벨 인스턴스 여럿으로 편입해도 겹치지 않게): levelInstanceGuid(World::
// GetLevelInstanceGuid)가 비면 instanceGuid 그대로, 아니면 DeriveGuid(World::
// LevelInstanceEntityDomain, levelInstanceGuid, instanceGuid)다. PrefabWorld 추적 색인과
// FindInstanceByGuid가 이 값을 쓴다. 어느 스레드에서나 부른다.
//
// 사용 예:
//   auto owner = world.GetLevelInstanceGuid(level);
//   const PrefabInstanceId id =
//       prefabs.FindInstanceByGuid(PrefabInstanceKey(owner.Value(), placement.instanceGuid));
ROCKS_PREFAB_API Guid PrefabInstanceKey(const Guid& levelInstanceGuid,
                                        const Guid& instanceGuid) noexcept;

// 뗀 추적 항목과 원형 사용 자리의 lease 사본이다(PrefabWorld::DetachInstance — Docs/Design/Prefab/
// 23-Pf7eUnpack.ko.md 16.32.4절, Unpack undo 상태). lease는 떼기 때 자리가 쥐던 lease의 사본이다
// (자리에 없었으면 무효 — 다시 넣기가 그 사본으로 자리를 얻거나 lease 없는 자리를 채운다). 이동
// 전용이다.
struct PrefabDetachedInstance {
    UniquePtr<PrefabInstanceRecord> record;
    AssetLease lease;
};

// World에서 없앤 추적 인스턴스다(PrefabWorld::RemoveInstance —
// Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절, 편집기 삭제의 undo 상태). 객체의 값은 들어
// 있지 않다. 부르는 쪽이 없애기 전에 그래프 스냅샷을 찍어 두고, 같은 handle로 만든 뒤
// RestoreInstance에 넘긴다. 이동 전용이다.
struct PrefabRemovedInstance {
    explicit PrefabRemovedInstance(Allocator& allocator) noexcept
        : entityIds(allocator), rootFrames(allocator), liveNodes(allocator), liveAdded(allocator) {
    }

    // 추적 항목이다. actors는 없앨 때 살아 있던 Actor다.
    UniquePtr<PrefabInstanceRecord> record;
    // 원형 사용 자리의 lease 사본이다(없었으면 무효).
    AssetLease lease;
    // record->actors와 같은 순서의 레벨 지역 Entity ID와 루트 앵커 frame이다.
    Array<Guid> entityIds;
    Array<ComponentAnchorFrame> rootFrames;
    // 없앨 때 살아 있던 노드의 번호다(record->nodes와 record->added). 없는 동안 스크립트를 다시
    // 올려 만들지 못한 노드를 사용자가 지운 노드와 가른다.
    Array<uint32> liveNodes;
    Array<uint32> liveAdded;
    // 레벨의 배치를 펼친 Actor였는지다(World::IsActorFromLevel).
    bool fromLevel = false;
};

// 한 층 풀기가 남기는 추적 항목 하나다(PrefabWorld::SplitInstance 입력 — Docs/Design/Prefab/
// 24-Pf7e3OneLevel.ko.md 16.33.2절 O5). record는 다 채운 J 항목이다(key·instanceGuid·
// entityFrame·asset·archetype·overrides·nodes·added·transform — actors는 나누는 인스턴스의 살아
// 있는 Actor 가운데 J 몫, liveActors는 그 수). lease는 J 원형 사용 자리에 줄 lease다(게임 형태 —
// 무효면 lease 없는 자리). 이동 전용이다.
struct PrefabSplitPart {
    UniquePtr<PrefabInstanceRecord> record;
    AssetLease lease;
};

// SplitInstance의 되돌리기 상태다(UnsplitInstance 입력 — 이동 전용). original은 뗀 원래 항목과
// 그 원형 사용 자리 lease 사본(actors = 나눌 때 살아 있던 Actor 전부, liveActors는 그 수)이고,
// bodyActors는 영속 목록으로 옮긴 Actor(그 순서), parts는 만든 J 항목 id다(입력 순서).
// original은 UnsplitInstance로만 되돌린다(AttachInstance에 넘기면 J Actor까지 다시 붙어 장부가
// 깨진다).
struct PrefabSplitState {
    explicit PrefabSplitState(Allocator& allocator) noexcept
        : bodyActors(allocator), parts(allocator) {
    }

    PrefabDetachedInstance original;
    Array<ObjectHandle> bodyActors;
    Array<PrefabInstanceId> parts;
};

// PrefabWorld를 만드는 인자다.
struct PrefabWorldDesc {
    // 대상 World다(Initialize 뒤 — PrefabWorld보다 오래 산다).
    World* world = nullptr;
    // 해석된 원형 캐시다(PrefabWorld보다 오래 산다 — 구성 하나에만 쓴다).
    PrefabArchetypeCache* cache = nullptr;
    // 게임 형태의 AssetManager다(lease spawn과 장부 lease 사본). null이면 편집기 형태라 lease 없는
    // spawn(SpawnPrefabArchetype)만 된다.
    AssetManager* assets = nullptr;
    // 원형 해석 구성이다(캐시·원형과 같아야 한다).
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Cooked;
};

// World 하나의 prefab 상태다(원형별 장부 — 3.9절 PrefabUsage, 추적 인스턴스 표 — 14.5절). World
// 외부 장부 칸을 묶어(World::BindActorLedger — World마다 하나) spawn한 Actor가 레코드에서 지워질 때
// 그 원형의 살아 있는 Actor 수를 내리고, 0이 되면 장부가 쥔 원형 lease를 반납한다(상주가 spawn한
// Actor 수명을 따른다). 추적 인스턴스도 같은 통지로 살아 있는 Actor 수를 내리고 0이면 항목을
// 지운다. Game 스레드 전용이다.
//
// 스크립트 재생성(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.79절 c6b-D2): World 재생성 handle
// listener를 더해 참조 교체 단계에서 추적 항목의 nodes·added·actors·attachParent를 새 객체로
// 옮긴다. 옮겨지지 않았는데 끝난 객체(새 revision이 지운 선언 부분·다시 만들지 못한 Actor)는 null로
// 두고 그 노드를 lostNodes(추가 노드는 unapplied)에, 그 노드를 가리키는 override를 unapplied에
// 넣는다(인스턴스마다 PrefabOverrideOrphaned Warning 하나).
//
// 수명: World·캐시·AssetManager보다 먼저 없앤다(World Shutdown 뒤도 된다 — WorldSubsystem이 쥐면
// Deinitialize에서 없앨 수 있다). spawn 중(그 hook 안 포함)에는 없애지 않는다(계약 위반 Fatal).
// 없애면 재생성 listener를 지우고 장부를 풀고(남은 Actor는 칸이 0이 되어 통지가 없다) 남은 lease를
// 반납하고 추적 항목을 모두 버린다.
class ROCKS_PREFAB_API PrefabWorld {
public:
    // desc로 만든다. 오류: world·cache 없음 InvalidArgument, World 장부가 이미 묶임 AlreadyExists
    // (World마다 PrefabWorld 하나), World 종료 이후 ShuttingDown, hook 안 Busy, 할당 실패.
    static Result<UniquePtr<PrefabWorld>> Create(Allocator& allocator,
                                                 const PrefabWorldDesc& desc) noexcept;

    // UniquePtr::TryMake가 쓴다(Create로 만든다).
    PrefabWorld(Allocator& allocator, const PrefabWorldDesc& desc) noexcept;
    ~PrefabWorld();
    PrefabWorld(const PrefabWorld&) = delete;
    PrefabWorld& operator=(const PrefabWorld&) = delete;

    World& GetWorld() const noexcept {
        return *world_;
    }

    // 결과·임시 목록과 장부가 쓰는 allocator다.
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    PrefabArchetypeCache& Cache() const noexcept {
        return *cache_;
    }

    // 게임 형태의 AssetManager다(편집기 형태는 null).
    AssetManager* Assets() const noexcept {
        return assets_;
    }

    ClassDefaultsConfiguration Configuration() const noexcept {
        return configuration_;
    }

    // 살아 있는 원형별 장부 항목 수다(살아 있는 spawn Actor가 있는 원형 수).
    usize UsageCount() const noexcept {
        return index_.Count();
    }

    // asset 원형으로 spawn해 아직 World 레코드에 있는 Actor 수다(없으면 0).
    uint32 LiveActors(AssetId asset) const noexcept;

    // asset 장부 항목이 원형 lease를 쥐고 있는지다(게임 형태 lease spawn — 시험·진단용. lease 없는
    // spawn이 만든 항목도 뒤 lease spawn이 사본을 채운다).
    bool HoldsLease(AssetId asset) const noexcept;

    // 살아 있는 추적 인스턴스 항목 수다.
    usize InstanceCount() const noexcept {
        return instanceIndex_.Count();
    }

    // id의 추적 항목이다(무효·낡은 id면 null). 포인터는 다음 spawn·Actor 정리(항목이 사라질 수
    // 있다)까지 유효하다.
    const PrefabInstanceRecord* FindInstance(PrefabInstanceId id) const noexcept;

    // id 추적 항목의 unapplied 표에서 entry를 뺀다(Docs/Design/Prefab 16.6절 — 편집기 되돌리기
    // RevertPrefabCarriedEntry가 쓴다, 다음 수집이 그 항목을 옮기지 않는다). overrides는 바꾸지
    // 않는다. 할당하지 않는다. 소유 스레드에서 부른다. 표에 있어 뺐으면 참이다. 오류: 무효·낡은 id
    // StaleHandle.
    Result<bool> ForgetUnappliedEntry(PrefabInstanceId id, PrefabOverrideEntryRef entry) noexcept;

    // id 추적 항목의 원형을 archetype으로 바꾼다(Docs/Design/Prefab/16-Pf7bInPlace.ko.md 16.24.4절
    // — 편집기 제자리 갱신이 값을 쓴 뒤 부른다): archetype·resolvedRevision(= archetype의 해석
    // 키)만 바꾸고 overrides(spawn 입력 기록)·added·unapplied·nodes·actors·장부는 그대로다. 노드
    // handle 표가 그대로 맞도록 지금 원형과 같은 노드 모양(SamePrefabArchetypeShape)이어야 한다.
    // 소유 스레드에서 부른다.
    //
    // 사용 예:
    //   if (auto rebound = prefabs.RebindInstanceArchetype(id, next); !rebound) { return rebound; }
    //
    // 오류: 무효·낡은 id StaleHandle, null archetype·다른 에셋·다른 구성·다른 노드 모양
    // InvalidArgument(Error 로그 — 계약 위반), 모양 비교의 오류(본문 읽기·할당 실패).
    Result<void> RebindInstanceArchetype(PrefabInstanceId id,
                                         SharedPtr<const PrefabArchetype> archetype) noexcept;

    // 스크립트 재생성 뒤 추적 인스턴스의 원형에서 클래스가 더는 선언하지 않는 부분을 뺀다(Docs/
    // Design/Prefab/39-VanishedSubobjects.ko.md 16.46.6절). 재생성이 없었으면 아무것도 하지 않는다.
    // 같은 원형을 쓰는 인스턴스는 한 번만 정리한다. 바꾼 인스턴스 수를 돌려준다.
    //
    // 항목마다 archetype·nodes·lostNodes를 새 원형에 맞추고, 사라진 부분을 가리키던 override는
    // unapplied에 남긴다. 사라진 root의 자리를 고친 override는 새 root가 이어받았으므로 남기지
    // 않는다. overrides와 해석 키는 그대로다.
    //
    // 스크립트 프로그램을 적용하고 세대를 바꾼 뒤(ScriptProgramHost::Collect 뒤)에 부른다. 적용하는
    // 도중에는 임시 Registry에 프로그램을 묶을 수 없다. 편집기는 EditorLevelSession::
    // FinishScriptReload가 부른다. 정리에 실패한 원형은 Error를 남기고 그대로 둔다. 그 인스턴스의
    // 수집과 저장은 오류로 거부된다.
    //
    // 사용 예:
    //   host.Collect();
    //   (void)prefabs.RefreshVanishedInstances();
    uint32 RefreshVanishedInstances() noexcept;

    // RestoreInstance가 성공한 수다. 되살린 인스턴스는 없앨 때의 원형을 쓴다. 편집기가 이 수의
    // 변화로 되살린 것이 있는지 알고, 그사이 저장된 원형에 맞춘다.
    uint64 RestoredInstances() const noexcept {
        return restored_;
    }

    // World 안 열쇠 key(PrefabInstanceKey — 레벨 인스턴스가 아닌 Level이면 instanceGuid 그대로)의
    // 추적 인스턴스 id다(없으면 무효).
    PrefabInstanceId FindInstanceByGuid(const Guid& key) const noexcept;

    // actor가 속한 추적 인스턴스 id다(추적 spawn의 Actor가 아니거나 World 레코드가 없으면 무효).
    PrefabInstanceId InstanceOf(ObjectHandle actor) const noexcept;

    // level에 들어간 살아 있는 추적 인스턴스 id를 out에 담는다(out은 비운 뒤 채운다). 순서는 항목의
    // 지역 instanceGuid의 GuidLess 순이다(배치 기록 저장 byte 결정성 — Docs/Design/Prefab 14.7절).
    // 오류: 할당 실패 OutOfMemory(out은 빈다).
    //
    // 사용 예:
    //   Array<PrefabInstanceId> ids(allocator);
    //   if (auto listed = prefabs.CollectInstances(level, ids); !listed) { return listed; }
    Result<void> CollectInstances(ObjectHandle level, Array<PrefabInstanceId>& out) const noexcept;

    // id 추적 항목을 떼어 돌려준다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.4절 — 편집기
    // Unpack). 살아 있는 인스턴스 Actor(World 레코드가 있고 이 항목의 장부 칸을 가진 것 — 항목
    // actors를 그것으로 줄이고 liveActors를 그 수로 둔다)를 World::MoveActorsToList(Placed)로 영속
    // 목록에 옮기고(장부 칸 0, 통지 없음) 원형 사용 계수를 그 수만큼 내린 뒤(0이면 자리를 비운다 —
    // 자리가 lease를 쥐면 계수와 무관하게 먼저 사본을 떠 결과에 담는다) 항목을 표에서 뺀다(id는
    // 낡는다). 노드
    // 표·override 기록·원점은 그대로다. 소유 스레드에서 부른다.
    //
    // 사용 예:
    //   auto detached = prefabs.DetachInstance(id);
    //   if (!detached) { return detached.Error(); }
    //   state.detached = Move(detached.Value());   // undo: AttachInstance(state.detached)
    //
    // 오류: 무효·낡은 id StaleHandle, 살아 있는 Actor 없음·사용 자리 없음 InvalidArgument(Error
    // 로그 — 계약 위반), MoveActorsToList의 오류(편집 World 아님 Unsupported·hook 안 Busy·파괴 대기
    // Destroyed 등), lease 사본·할당 실패 — 실패하면 아무것도 바뀌지 않는다.
    Result<PrefabDetachedInstance> DetachInstance(PrefabInstanceId id) noexcept;

    // DetachInstance가 뗀 항목을 다시 넣는다(16.32.4절 — Unpack undo): 원형 사용 자리를
    // 얻어(lease가 유효하면 그 사본으로) 계수를 올리고 항목을 표에 넣은 뒤 record.actors를
    // World::MoveActorsToList(Spawned, 사용 자리 + 1, 항목 자리 + 1)로 실행 중 생성 목록에
    // 되돌린다. 성공하면 detached는 비고 새 id를 돌려준다. 소유 스레드에서 부른다.
    //
    // 사용 예:
    //   auto attached = prefabs.AttachInstance(state.detached);
    //
    // 오류: null record·빈 actors·liveActors가 actors 수와 다름 InvalidArgument, 같은 열쇠의 항목이
    // 있음 AlreadyExists, MoveActorsToList의 오류, lease 사본·할당 실패 — 실패하면 아무것도 바뀌지
    // 않고 detached는 그대로다.
    Result<PrefabInstanceId> AttachInstance(PrefabDetachedInstance& detached) noexcept;

    // id 추적 인스턴스의 살아 있는 Actor를 모두 World에서 없애고 추적 항목을 out에 넘긴다(Docs/
    // Design/Prefab/38-Pf10Stages.ko.md 16.45.17절 — 편집기 삭제). 슬롯은 빈 hold가 잡아 같은
    // handle로 되살릴 수 있다(Actor는 out.record->actors 순서 — 그래프 스냅샷의 루트도 이 순서여야
    // 한다). id는 낡고 원형 사용 계수는 그만큼 준다. 정리와 회수(World::Settle, Collect)는 부르는
    // 쪽이 한다. 편집 World 전용이고 소유 스레드에서 부른다.
    //
    // 사용 예:
    //   PrefabRemovedInstance removed(allocator);
    //   ObjectSlotHold hold;
    //   ... 그래프 스냅샷을 찍는다 ...
    //   if (auto gone = prefabs.RemoveInstance(id, hold, removed); !gone) { return gone; }
    //
    // 오류: 무효·낡은 id StaleHandle, 살아 있는 Actor 없음·사용 자리 없음 InvalidArgument(Error
    // 로그 — 계약 위반), World::DestroyActors의 오류, lease 사본·할당 실패 — 실패하면 아무것도
    // 바뀌지 않는다(out은 비운다).
    Result<void> RemoveInstance(PrefabInstanceId id, ObjectSlotHold& hold,
                                PrefabRemovedInstance& out) noexcept;

    // RemoveInstance가 없앤 인스턴스를 다시 넣는다(삭제의 undo). roots는 되살려 공개했지만 아직
    // World에 넣지 않은 Actor이고 removed.record->actors의 순서다. 만들지 못한 Actor(없는 동안
    // 스크립트 클래스가 사라짐)는 빠져도 된다. 앵커, frame, 장부 칸, Entity ID는 없앨 때와 같고
    // Actor는 실행 중 생성 목록의 끝에 든다. 없앨 때 살아 있었는데 지금 없는 노드는 스크립트
    // 재생성이 잃은 노드로 적는다(PrefabInstanceRecord::lostNodes·unapplied). 클래스가 선언을 잃은
    // 노드는 원형에서도 뺀다(RefreshVanishedInstances). 성공하면 removed는 비고 새 id를 돌려준다.
    // 편집 World 전용이고 소유 스레드에서 부른다.
    //
    // 사용 예:
    //   auto restored = prefabs.RestoreInstance(removed, roots);
    //
    // 오류: null record·빈 roots·roots가 actors의 순서가 아님 InvalidArgument, 편집 World가 아님
    // Unsupported, 같은 열쇠의 인스턴스가 있음 AlreadyExists, World::AdoptActors의 오류, 등록
    // hook이 실패함 DependencyFailed, lease 사본·할당 실패. 실패하면 roots를 없애고 removed는
    // 그대로다. DependencyFailed면 그 Actor들이 파괴 대기이므로 정리하고 회수한 뒤에 다시 만든다.
    Result<PrefabInstanceId> RestoreInstance(PrefabRemovedInstance& removed,
                                             Span<RootRef<Object>> roots) noexcept;

    // id 추적 항목(I)을 나눈다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O5 — 편집기 한
    // 층 풀기, 원자 연산 하나): bodyActors는 영속 목록으로 옮기고(World::MoveActorsToList(Placed) —
    // 장부 칸 0, 본문이 된다), parts마다 J 항목을 넣고 그 Actor의 장부 칸을 J 원형 사용 자리·J 항목
    // 자리로 바꾼다(World::RetagActorLedgers — 목록·순서는 그대로). 원형 사용 계수는 I 원형에서
    // 살아 있는 Actor 수만큼 내리고 J 원형마다 J Actor 수만큼 올린다. I 항목은 표에서 빠져 결과
    // original에 담긴다(id는 낡는다 — 자리가 lease를 쥐면 사본을 뜬다). 모든 검사와 할당을 먼저
    // 하고 World 바꾸기가 실패하면 앞 바꾸기를 되돌리므로 실패하면 아무것도 바뀌지 않는다(되돌리기
    // 실패는 계약 위반 Fatal). 성공하면 parts의 record는 빈다. 소유 스레드에서 부른다.
    //
    // 사용 예:
    //   auto split = prefabs.SplitInstance(id, bodyActors.View(), parts.View());
    //   if (!split) { return split.Error(); }
    //   state.split = Move(split.Value());   // undo: UnsplitInstance(state.split)
    //
    // 오류: 무효·낡은 id StaleHandle, 사용 자리 없음·살아 있는 Actor 없음·bodyActors와 parts
    // Actor가 살아 있는 Actor를 겹침 없이 다 나누지 않음·null record·빈 actors·liveActors가 actors
    // 수와 다름·빈 key·null 원형·빈 asset·parts 사이 key 겹침 InvalidArgument(Error 로그 — 계약
    // 위반), 표에 같은 key AlreadyExists, World 바꾸기(RetagActorLedgers·MoveActorsToList)의 오류,
    // lease 사본·할당 실패.
    Result<PrefabSplitState> SplitInstance(PrefabInstanceId id, Span<const ObjectHandle> bodyActors,
                                           Span<PrefabSplitPart> parts) noexcept;

    // SplitInstance의 역연산이다(같은 원자성): J 항목마다 살아 있는 Actor가 나눌 때와 같은지 본
    // 뒤 J Actor의 장부 칸을 원래 항목으로 되돌리고 bodyActors를 실행 중 생성 목록에 되돌린다
    // (MoveActorsToList(Spawned)). J 항목은 표에서 빠지고 원래 항목이 새 id로 들어간다. 성공하면
    // state는 빈다. 소유 스레드에서 부른다.
    //
    // 사용 예:
    //   auto restored = prefabs.UnsplitInstance(state.split);
    //
    // 오류: null original·J 항목이 없거나 낡음·J 살아 있는 Actor가 나눌 때와 다름·Actor 수가 원래
    // 항목과 다름 InvalidArgument(Error 로그), 같은 열쇠의 항목이 있음 AlreadyExists, World
    // 바꾸기의 오류, lease 사본·할당 실패 — 실패하면 아무것도 바뀌지 않고 state는 그대로다.
    Result<PrefabInstanceId> UnsplitInstance(PrefabSplitState& state) noexcept;

    // UnsplitInstance의 검사만 한다(아무것도 바꾸지 않는다 — 16.33.10절). 편집기 되돌리기가 앞
    // 단계(J 루트 앵커 되쓰기)를 하기 전에 불러, UnsplitInstance가 할당·World 바꾸기 오류 말고는
    // 실패하지 않게 한다. 소유 스레드에서 부른다.
    //
    // 사용 예:
    //   if (auto checked = prefabs.CheckUnsplitInstance(state.split); !checked) { return checked; }
    //
    // 오류: UnsplitInstance의 검사 오류와 같다(null original·J 항목이 없거나 낡음·J 살아 있는
    // Actor가 나눌 때와 다름·본문 Actor 어긋남 InvalidArgument(Error 로그), 같은 열쇠의 항목이
    // 있음 AlreadyExists, 할당 실패).
    Result<void> CheckUnsplitInstance(const PrefabSplitState& state) const noexcept;

private:
    friend struct PrefabSpawnAccess;

    // UnsplitInstance 검사 본체다. partUsages가 있으면 J마다 원형 사용 자리를 넣고(용량은 호출자가
    // 잡는다), retagCount가 있으면 J Actor 수 합을 넣는다.
    Result<void> CheckUnsplit(const PrefabSplitState& state, Array<uint32>* partUsages,
                              usize* retagCount) const noexcept;

    // 원형 하나의 장부 항목이다. live가 0이 되면 지운다(lease 반납).
    struct Usage {
        AssetId asset{};
        AssetLease lease;
        uint32 live = 0;
        bool used = false;
    };

    // 추적 인스턴스 표 자리 하나다(record가 null이면 빈 자리 — generation은 남는다).
    struct InstanceSlot {
        UniquePtr<PrefabInstanceRecord> record;
        uint32 generation = 0;
    };

    static void OnRelease(ObjectHandle actor, uint32 entry, uint32 instance, void* user) noexcept;
    // World 재생성 handle listener다(owner는 이 PrefabWorld — 32.79절 c6b-D2).
    static uint32 OnRegenerationRemap(void* owner, ActorRegenerationRemap remap,
                                      void* user) noexcept;
    // 추적 항목 하나의 handle을 옮기고 잃은 노드의 override를 고아로 남긴다(바꾼 handle 수).
    uint32 RemapInstance(PrefabInstanceRecord& record, ActorRegenerationRemap remap,
                         void* user) noexcept;
    // 잃은 노드(원형 노드 번호, 추가 노드 번호)를 record에 적고 그 노드를 가리키는 override를
    // 고아로 남긴다. incomplete는 부르는 쪽이 번호를 다 모으지 못했다는 뜻이다.
    void KeepLostNodes(PrefabInstanceRecord& record, Span<const uint32> archetypeNodes,
                       Span<const uint32> addedNodes, bool incomplete) noexcept;
    // record의 원형을 사라진 부분을 뺀 fresh로 바꾼다. 실패하면 record는 그대로다.
    Result<void> AdoptRefreshedArchetype(PrefabInstanceRecord& record,
                                         const SharedPtr<const PrefabArchetype>& fresh) noexcept;
    // asset 항목의 자리 번호(장부 칸 = 번호 + 1)를 찾거나 만든다(lease가 있으면 새 항목에 사본).
    Result<uint32> Acquire(AssetId asset, const AssetLease* lease) noexcept;
    // 자리의 계수를 count만큼 내리고 0이면 지운다.
    void Release(uint32 slot, uint32 count) noexcept;
    // key 항목을 넣을 자리를 잡고 번호를 돌려준다(열쇠 색인 포함 — 같은 열쇠면 AlreadyExists).
    // 부르는 쪽이 곧바로 record를 채운다.
    Result<uint32> TakeInstanceSlot(const Guid& key) noexcept;
    // record를 빈 자리에 넣고 자리 번호를 돌려준다(TakeInstanceSlot — 실패하면 record를 잃는다).
    Result<uint32> InsertInstance(UniquePtr<PrefabInstanceRecord> record) noexcept;
    // 추적 자리의 살아 있는 Actor 수를 하나 내리고 0이면 항목을 지운다.
    void ReleaseInstanceActor(uint32 slot) noexcept;
    // 추적 자리의 항목을 지운다(generation 올림, 열쇠 색인에서 뺌).
    void DropInstance(uint32 slot) noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    PrefabArchetypeCache* cache_ = nullptr;
    AssetManager* assets_ = nullptr;
    ClassDefaultsConfiguration configuration_ = ClassDefaultsConfiguration::Cooked;
    Array<Usage> usages_;
    Array<uint32> free_;
    HashMap<Guid, uint32> index_;
    Array<InstanceSlot> instances_;
    Array<uint32> freeInstances_;
    HashMap<Guid, uint32> instanceIndex_;
    // 진행 중인 spawn 깊이다(hook 안 spawn이 겹친다 — 0이 아니면 소멸이 계약 위반).
    uint32 spawning_ = 0;
    uint64 restored_ = 0;
    bool bound_ = false;
    // 재생성이 있어 원형을 다시 볼 차례인지다(RefreshVanishedInstances).
    bool regenerated_ = false;
    // 일부만 만들 때 뒤에도 채우지 못할 참조가 있다고 알린 prefab이다.
    HashSet<Guid> toldUnlinked_;
};

// 원형의 일부만 만드는 spawn이다(SpawnPrefabParams::partial). 서버가 prefab으로 만든 Actor 하나를
// 클라이언트가 같은 prefab에서 만들 때 쓴다(Docs/Design/GameNetworking 6.59절).
//
// 만든 것은 World::SpawnActorDeferred가 만든 상태다. hook이 돌지 않았고 루트의 상대 배치는 원형의
// 값 그대로다. 다른 루트에 붙어 저장된 것도 붙이지 않는다. 그래서 transform과 attachParent를 줄 수
// 없다. 저장 상태 접점에도 알리지 않는다. 저장은 prefab 전체로만 되살린다.
//
// 사용 예(원형의 루트 Actor 2번만, hook을 돌리기 전 상태로):
//   const uint32 root = 2;
//   PrefabPartialSpawn partial;
//   partial.roots = Span<const uint32>(&root, 1);
//   partial.removedRoots = gone;
//   params.partial = &partial;
//   auto spawned = SpawnPrefab(prefabs, lease, params);
//   ... 값을 채운다 ...
//   auto finished = world.FinishSpawning(spawned.Value().actors[0]);
struct PrefabPartialSpawn {
    // 만들 루트 Actor의 번호다(PrefabArchetype::Roots()의 차례). 커지는 순서다. 비면 전부다. 고르지
    // 않은 루트는 지운 것이 아니다. 그것을 가리키는 SoftEntityId는 그 Actor가 뒤에 생기면 찾는 값이
    // 되고, 객체 참조는 null이 된다.
    Span<const uint32> roots;
    // 만들지 않을 component의 배치 번호다(PrefabArchetype::RootComponents). 커지는 순서다. 루트를
    // 하나만 만들 때 줄 수 있다. 클래스가 선언한 component는 뺄 수 없다.
    Span<const uint16> omitted;
    // 인스턴스에서 지운 루트 Actor의 번호다(PrefabInstanceOrigin::removedRoots). 커지는 순서이고
    // roots에 있을 수 없다. 그것을 가리키는 SoftEntityId는 비운다.
    Span<const uint32> removedRoots;
    // 만든 Actor에 instanceGuid에서 유도하지 않은 새 Entity ID를 준다. 함께 만든 Actor를 가리키는
    // SoftEntityId는 새 ID를 따르고, 나머지는 instanceGuid에서 유도한다. 다른 루트의 저장된 참조는
    // 이 Actor를 찾는다(ActorAdoptOptions::standsFor). 레벨 인스턴스인 Level에는 쓸 수 없다. 저장된
    // 값이 그 Level 안의 ID라 새 ID를 적을 수 없다.
    bool ownEntityId = false;
    // 서버에서 복제로 받은 Actor다(ActorAdoptOptions::received).
    bool received = false;
};

// 인스턴스 하나의 spawn 인자다.
struct SpawnPrefabParams {
    // 들어갈 Level이다(이 World의 살아 있는 Level).
    ObjectHandle level;
    // 인스턴스 원점이다(attachParent가 있으면 그 기준 — 추적이면 최상위 root 앵커, 아니면 원형
    // 최상위 root relative에 곱한다, 12.6절·14.6절).
    Transform transform;
    // 원형 최상위 root를 붙일 이 World의 SceneComponent다(없으면 붙이지 않는다).
    ObjectHandle attachParent;
    // 자리가 막혔을 때 할 일이다(Docs/Design/PhysicsModule 5.7절). Default면 최상위 root를 가진
    // Actor의 SpawnCollision을 따른다. 만들지 않기로 하면 인스턴스 전체를 만들지 않고 SpawnPrefab이
    // NotFound로 실패한다. 최상위 root가 여럿이거나 attachParent가 있으면 자리를 그대로 지킨다.
    // 그때 AlwaysSpawn이 아닌 것을 직접 주면 InvalidArgument다. fromLevel이나 partial과 함께 주어도
    // 그렇다. 편집 World에서는 보지 않는다.
    //
    // 사용 예(던진 수류탄이 벽 안에 생기지 않게):
    //   params.spawnCollision = SpawnCollisionMethod::AdjustOrFail;
    SpawnCollisionMethod spawnCollision = SpawnCollisionMethod::Default;
    // 인스턴스의 모든 Actor에 줄 owner·instigator다(없으면 비운다).
    ObjectHandle owner;
    ObjectHandle instigator;
    // 인스턴스 Guid다(비면 새로 발급 — 파생 Entity ID의 입력).
    Guid instanceGuid;
    // 파생 틀이다(PrefabPlacement::entityFrame — 비면 [instanceGuid], Docs/Design/Prefab/
    // 24-Pf7e3OneLevel.ko.md 16.33.2절 O2). 비지 않으면 instanceGuid도 비지 않아야 하고 정규
    // 틀이어야 한다(IsCanonicalPrefabEntityFrame — 아니면 InvalidArgument). spawn이 끝날 때까지
    // 살아 있어야 한다. 추적 항목이 사본을 지닌다.
    Span<const Guid> entityFrame;
    // 구운 레벨 인스턴스 Guid다(PrefabPlacement::levelInstanceGuid —
    // Docs/Design/WorldStreaming 3.8절 9). 비지 않으면 Actor의 저장 Entity ID·펼친 노드끼리의
    // SoftEntityId가 DeriveGuid(World:: LevelInstanceEntityDomain, 이 값, 레벨 지역 값)이고 추적
    // 열쇠가 PrefabInstanceKey(이 값, instanceGuid)다. level에 이미 레벨 인스턴스 Guid가 있으면
    // InvalidArgument다.
    Guid levelInstanceGuid;
    // 추적하는 spawn이다(14.5절 — 인스턴스 항목을 남긴다, PrefabSpawnResult::instance). 같은
    // instanceGuid의 추적 인스턴스가 살아 있으면 AlreadyExists다. 원점은 최상위 root의 앵커다
    // (World::SetComponentAnchor — root relative는 원형 값 그대로, shear 실패 없음, 14.6절).
    // 추적하지 않으면 최상위 root relative에 굽는다(shear면 PrefabTransformShear).
    bool tracked = false;
    // 레벨의 배치를 펼치는 spawn이다(SpawnPrefabPlacement가 켠다). 저장 상태(Docs/Design/
    // SaveGame.ko.md 7절)가 레벨 본문의 Actor처럼 다룬다. 게임 중 생성이면 거짓으로 둔다.
    bool fromLevel = false;
    // override 집합이다(13.6절 — null이면 원형 그대로). 인스턴스마다 다를 수 있고 같은 집합
    // 포인터를 쓰는 인스턴스는 검증·대응을 한 번만 한다. spawn이 끝날 때까지 살아 있어야 한다.
    // PF4d2까지 원형 노드의 값·key 항목과 노드 삭제를 적용한다(added가 있으면 Unsupported).
    const PrefabOverrideSet* overrides = nullptr;
    // 원형의 일부만 만든다(null이면 전부). tracked, fromLevel, overrides, entityFrame과 함께 줄 수
    // 없다(InvalidArgument). spawn이 끝날 때까지 살아 있어야 한다.
    const PrefabPartialSpawn* partial = nullptr;
#if ROCKS_WITH_EDITOR_DATA
    // 추적 항목이 사본을 지닐 편집기 이름과 레벨 폴더다(PrefabPlacement::label·folderId). 추적하지
    // 않으면 쓰지 않는다. label은 spawn이 끝날 때까지 살아 있어야 한다.
    StringView label;
    Guid folderId;
#endif
    // override 진단을 받는다(들어올 때 비우지 않고 끝에 붙인다 — 실패해도 그때까지 붙인 진단이
    // 남는다). null이면 종류·코드마다 Warning 로그 한 줄이다.
    Array<PrefabOverrideIssue>* issues = nullptr;
    // 쿠킹 구성은 맞지 않는 override(IsPrefabCookedRejectedIssue)가 있으면 spawn을 거부한다. 참이면
    // 편집기 구성처럼 그 항목만 빼고 진단을 남기며 만든다. 쿠킹을 지나지 않은 배치를 쿠킹
    // 구성으로 펼치는 Tryout이 쓴다(Docs/Design/Prefab 16.45.16절). 편집기 구성에는 뜻이 없다.
    bool acceptStaleOverrides = false;
    // 참이면 인스턴스 노드가 아닌 Entity를 가리키는 SoftEntityId 값(override 값이 가리키던 노드가
    // 원형에서 지워진 경우)을 빈 Guid로 쓰고 그 값을 담은 노드마다 PrefabReferenceToRemovedNode
    // 본문 진단(Removed 종류)을 남긴다 — 펼치기 끝 검사(Docs/Design/Prefab 15.16절)와 같다.
    // 인스턴스 밖 Entity를 가리킬 수 없는 prefab 에셋 칸(variant overrides)을 여는 편집 열기만
    // 쓴다(15.29.10절 PF6e2b). 거짓이면 그런 값은 그대로다(레벨 배치의 다른 Actor Entity).
    // overrides가 null이면 보지 않는다(원형 본문 값은 저장 검사가 원형 안 Entity로 묶었다).
    bool clearUnmatchedEntities = false;
    // 올린 override 집합을 받는다(선택 —
    // Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.2절 M7). overrides의 옛 스키마 버전
    // 항목을 spawn이 타입 migrate로 올렸으면 spawn이 성공한 뒤 그 집합을 여기에 쓰고
    // PrefabSpawnResult::overridesMigrated가 참이다. 올린 것이 없거나 spawn이 실패하면 건드리지
    // 않는다. 편집기가 저장 기록을 올린 집합으로 바꿀 때 쓴다(M8). overrides와 같은 객체면 안
    // 된다(InvalidArgument).
    PrefabOverrideSet* migratedOverrides = nullptr;
};

// 인스턴스 하나의 spawn 결과다.
struct PrefabSpawnResult {
    explicit PrefabSpawnResult(Allocator& allocator) noexcept : actors(allocator) {
    }

    // 쓴 인스턴스 Guid다(발급했으면 그 값).
    Guid instanceGuid;
    // 추적 인스턴스 id다(tracked가 아니거나 그 인스턴스의 hook 구간이 실패했으면 무효).
    PrefabInstanceId instance;
    // 인스턴스의 Actor handle이다(실효 루트 — 원형 root 순서에서 지운 루트를 빼고 추가 루트를 주소
    // 순으로 더한 것, lease를 쥐지 않는다). 일괄 spawn에서 그 인스턴스의 hook 구간이 실패했으면
    // 비어 있다.
    Array<ObjectHandle> actors;
    // spawn이 overrides를 올린 집합으로 적용했다(16.36.2절 M7 — 추적 기록 overrides도 그
    // 집합이다). migratedOverrides가 있으면 그 집합을 받았다.
    bool overridesMigrated = false;
    // 놓기(PlacePrefabArchetype)가 클래스 기본값으로 둔 형이 바뀐 저장 필드 값 수다
    // (PrefabPlaceOptions::retypedField = SkipAndReport일 때만 — Docs/Design/Prefab 16.41절 H6).
    // 놓기 전용이다: spawn·일괄 spawn은 세지 않아 늘 0이다.
    uint32 retypedFields = 0;
};

// lease(대표 PrefabAsset의 상주 lease — desc.assets의 것)의 원형을 params대로 spawn한다(12.5절).
// 실패하면 아무것도 남기지 않는다(만든 객체는 장부 밖에서 파괴 요청한다). hook 안에서도 된다.
// failure는 들어올 때 비운다.
//
// overrides가 있으면 Stage의 필드 적용 뒤·Required 검사 전에 항목을 적용한다(13.6절 — 고아·검토
// 항목은 issues 진단만 남기고 spawn은 성공한다). spawn은 Required 검사 진단을 늘 받아 실패로
// 바꾼다(Required 값이 null이면 InvalidArgument).
//
// 오류(failure 진단): overrides 검증(ValidatePrefabOverrideSet Caller — 그
// 진단), 선언 subobject 노드 삭제·실효 루트가 0개가 되는 삭제 InvalidArgument·
// PrefabRemoveNotAllowed, 추가 노드 모양 위반(13.6.3절)·소유 목록·Event·Transient·spawn이 정하는
// 단위·key 항목 규칙 위반 InvalidArgument·PrefabOverridePathInvalid, 원형 노드와 추가 노드 수가
// MaxPrefabInstanceNodes를 넘음 CapacityExceeded·PrefabOverrideLimit, 추가 노드의 Required 값이
// null InvalidArgument, 삭제 노드를 Required로 가리키던 값
// InvalidArgument, payload 안 참조 번호가 주소 수 밖 CorruptData, 그 밖의 항목 적용
// 오류(그 오류), transform 무효 InvalidArgument, 편집기 형태
// Unsupported, 대표 에셋이 PrefabAsset 아님 TypeMismatch, lease 회수·다른 AssetManager StaleHandle,
// 원형 조회의 오류(GetPrefabArchetypeById — 그 진단), 원형 구성이 PrefabWorld와 다름
// InvalidArgument, 같은 instanceGuid로 이미 spawn함·같은 instanceGuid의 추적 인스턴스가 살아 있음
// AlreadyExists, World 종료 이후 ShuttingDown, Game 스레드 밖 WrongThread, 본문 해석·Commit의 오류,
// 원형 안 SoftEntityId 다시 매기기의 오류, 추적하지 않는 spawn의 Transform 구움(중첩 경로 frame
// 포함 — Docs/Design/Prefab 15.27절 PF6d2)이 shear Unsupported·PrefabTransformShear(추적 spawn은
// 앵커 frame이라 shear여도 실패하지 않는다), 편입의 오류(Level·owner· attachParent
// StaleHandle·Destroyed·InvalidArgument), 인스턴스 hook 구간 실패 InvalidArgument(원인은 hook
// 로그), 막힌 자리라 만들지 않음 NotFound(SpawnPrefabParams::spawnCollision), 할당 실패.
ROCKS_PREFAB_API Result<PrefabSpawnResult> SpawnPrefab(PrefabWorld& prefabs,
                                                       const AssetLease& lease,
                                                       const SpawnPrefabParams& params,
                                                       AssetDiagnostic* failure = nullptr) noexcept;

// lease(대표 PrefabAsset의 상주 lease)의 해석된 원형을 PrefabWorld 캐시에서 얻는다(SpawnPrefab과
// 같은 조회와 구성 검사 — spawn 전에 원형 revision을 보거나 배치 원형을 공급할 때,
// Docs/Design/Prefab/ 11-Pf5Placement.ko.md 14.7절 PF5e3). failure는 들어올 때 비운다. Game 스레드.
//
// 사용 예:
//   auto archetype = GetLeasedPrefabArchetype(prefabs, lease);
//   if (archetype) { const ContentHash revision = archetype.Value()->ResolvedRevision(); }
//
// 오류(failure 진단): 편집기 형태(AssetManager 없음) Unsupported, 대표 에셋이 PrefabAsset 아님
// TypeMismatch, lease 회수·다른 AssetManager StaleHandle, 원형 조회의 오류(GetPrefabArchetypeById —
// 그 진단), 원형 구성이 PrefabWorld와 다름 InvalidArgument.
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
GetLeasedPrefabArchetype(PrefabWorld& prefabs, const AssetLease& lease,
                         AssetDiagnostic* failure = nullptr) noexcept;

// set(override 집합)을 archetype에 맞춰 올린 사본을 만든다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.2절 M1–M7 — spawn이 계획 앞에서 하는 변환과 같다).
//
// 옛 스키마 버전(typeVersions 행이 지금 타입 버전보다 낮음)의 값·key 항목을 노드 타입의 migrate
// (RuntimeTypeOps::migrate)로 주소마다 올린다. 타입 단위로 전부 아니면 무다. 낮은 버전 추가 노드
// Record도 노드마다 올린다. 올리지 못한 타입·노드는 로그를 남기고 그대로 둔다(spawn이 검토
// 진단을 낸다). cooked면 EditorOnly 경로 항목은 빼고 그대로 둔다.
//
// 반환: 올린 것이 있으면 true이고 out(들어올 때 비운다 — out의 allocator로 채운다)이 올린
// 집합이다. 없으면 false이고 out은 그대로다. allocator는 임시 메모리다. types를 쓰는 스레드면
// 어디서나 부른다(set·archetype은 읽기만 한다).
//
// 사용 예(편집기 variant 저장 집합을 Merge 앞에서 올린다):
//   PrefabOverrideSet migrated(allocator);
//   auto done = MigratePrefabOverrideSet(allocator, archetype, types, stored, false, migrated);
//   if (!done) { return Result<void>::Failure(done.Error()); }
//   const PrefabOverrideSet& current = done.Value() ? migrated : stored;
//
// 오류: set과 out이 같은 객체 InvalidArgument, 집합 검증(ValidatePrefabOverrideSet Caller),
// 계획(삭제·추가 노드 모양 위반 InvalidArgument — 로그를 남긴다, NestedInstance 추가 노드
// Unsupported), 타입 조회의 NotFound 밖 오류, 할당 실패.
ROCKS_PREFAB_API Result<bool> MigratePrefabOverrideSet(Allocator& allocator,
                                                       const PrefabArchetype& archetype,
                                                       TypeRegistry& types,
                                                       const PrefabOverrideSet& set, bool cooked,
                                                       PrefabOverrideSet& out) noexcept;

// 같은 원형의 인스턴스 여럿을 spawn한다(12.5절). 노드 합이 MaxPrefabInstanceNodes를 넘지 않게
// 묶음을 나눠 묶음마다 Commit 한 번이다. out은 비운 뒤 인스턴스 순서로 채운다. 인자 검사는 모든
// 인스턴스를 먼저 본다(instanceGuid 중복 InvalidArgument). 한 묶음이 실패하면 앞 묶음의 결과를
// out에 둔 채 그 오류를 돌려준다(부분 성공 — out 크기로 안다). 인스턴스 hook 구간 실패는 오류가
// 아니라 그 결과의 빈 actors다. params가 비면 성공·빈 out. 오류는 SpawnPrefab과 같다.
ROCKS_PREFAB_API Result<void> SpawnPrefabBatch(PrefabWorld& prefabs, const AssetLease& lease,
                                               Span<const SpawnPrefabParams> params,
                                               Array<PrefabSpawnResult>& out,
                                               AssetDiagnostic* failure = nullptr) noexcept;

// lease 없이 해석된 원형으로 spawn한다(편집 World로 열기·시험 — 12.5·12.7절). 장부 항목은 원형
// AssetId로 같은 규칙이고 lease를 쥐지 않는다. nodes를 주면(길이 = 원형 노드 수) 노드 번호마다 만든
// handle을 쓴다(편집 세션의 노드 대응표 — override로 지운 노드와 그 Outer 자손의 자리는 null).
// added를 주면 들어올 때 비우고 성공하면 override 추가 노드마다 {handle, NodeGuid}를 set.added
// 순서로 채운다(만들지 않은 노드는 null handle — 13.6.3절). 오류: 원형 없음·nodes 길이 다름
// InvalidArgument, 그 밖은 SpawnPrefab과 같다(lease 오류 없음).
ROCKS_PREFAB_API Result<PrefabSpawnResult>
SpawnPrefabArchetype(PrefabWorld& prefabs, const SharedPtr<const PrefabArchetype>& archetype,
                     const SpawnPrefabParams& params, Span<ObjectHandle> nodes = {},
                     Array<PrefabSpawnedNode>* added = nullptr,
                     AssetDiagnostic* failure = nullptr) noexcept;

// 편집 열기의 본문 → 중첩 참조 행 채우기 입력이다(Docs/Design/Prefab 15.29.10절 —
// OpenPrefabAssetForEditing이 쓴다). 행 대상은 이미 spawn한 중첩 인스턴스의 객체다.
struct PrefabPlaceReferences {
    // 실효 노드 번호 기준 행이다(모양 검사를 지난 PrefabAsset::crossReferences와 Apply 교차 고침 행
    // — referrer가 원형 노드 수 미만이면 원형 노드, 원형 노드 수 + k면 overrides->added[k]).
    Span<const PrefabCrossReference> rows{};
    // 행 대상 주소의 객체다. null handle은 지운 노드(PrefabReferenceToRemovedNode 진단)이고 오류는
    // 놓기 실패다.
    Result<ObjectHandle> (*resolve)(const PrefabNodeAddress& target, void* user) noexcept = nullptr;
    // resolve에 그대로 넘긴다.
    void* user = nullptr;
    // 행 진단(종류 CrossReference, entry = 행 번호, node = 참조를 담은 노드의 NodeGuid, path 0)을
    // 끝에 붙인다(null이면 종류·코드마다 Warning 로그). 놓기가 실패해도 그때까지 붙인 진단은
    // 남는다.
    Array<PrefabOverrideIssue>* issues = nullptr;
};

// 편집 열기 놓기의 선택 입력이다(Docs/Design/Prefab 16.29.12절 PF7c2a). 모든 포인터는
// PlacePrefabArchetype이 돌아올 때까지 살아 있어야 한다.
struct PrefabPlaceOptions {
    // 놓을 본문에 적용할 집합이다(원형 주소 체계 — Apply의 본문 층 집합). null이면 원형 그대로다.
    // NestedInstance 추가 항목은 받지 않는다(새 중첩 배치는 열기가 따로 spawn한다).
    const PrefabOverrideSet* overrides = nullptr;
    // override 진단을 끝에 붙인다(SpawnPrefabParams::issues와 같다 — null이면 Warning 로그).
    Array<PrefabOverrideIssue>* issues = nullptr;
    // 주면 들어올 때 비우고 성공하면 overrides 추가 노드마다 {handle, NodeGuid}를 set.added 순서로
    // 채운다(만들지 않은 노드는 null handle — SpawnPrefabArchetype과 같다).
    Array<PrefabSpawnedNode>* added = nullptr;
    // 행 채우기 입력이다(null이면 행 없음).
    const PrefabPlaceReferences* references = nullptr;
    // 본문의 형이 바뀐 저장 필드 정책이다(Docs/Design/Prefab 16.41절 H1·H6). Reject(기본)면 그런
    // 필드가 있으면 놓기가 TypeMismatch로 실패한다. SkipAndReport면 그 값을 클래스 기본값으로 두고
    // 수를 PrefabSpawnResult::retypedFields에 센다 — 사용자 편집 열기만 쓰고, 호출자가 그 세션의
    // 저장을 막아야 한다(PrefabEditor 읽기 전용·PrefabSaveInput::retypedFields). 형식이 등록되지
    // 않은 InstancedStruct·PropertyBag 값도 같은 정책으로 비우고 함께 센다.
    RetypedFieldPolicy retypedField = RetypedFieldPolicy::Reject;
};

// 편집 World로 열기 길이다(12.7절 — PrefabEditor OpenPrefabForEditing이 쓴다). archetype을 level에
// SpawnPrefabArchetype과 같이 펼치되 Placed 목록(영속 actors — 저장되는 편집 대상)에 넣고,
// Transform·부착·owner 없이, Entity ID = 저장 값 entityGuid(= Actor NodeGuid)로 편입한다. 원형 안
// SoftEntityId는 다시 매기지 않고(이미 맞다) 복제 제외 필드도 저장 값으로 되살린다(열기는 로드다).
// 결과 instanceGuid는 비었다. 편집 World는 게임 hook을 부르지 않는다. nodes를 주면(길이 = 원형 노드
// 수) 노드 번호마다 만든 handle을 쓴다(편입 성공 뒤에만 — overrides가 지운 노드와 그 Outer 자손은
// null).
//
// 사용 예:
//   Array<ObjectHandle> nodes(allocator);  // 원형 노드는 MaxPrefabInstanceNodes까지다
//   if (auto sized = nodes.TryResize(archetype->NodeCount()); !sized) { return sized; }
//   auto placed = PlacePrefabArchetype(prefabs, archetype, level, nodes.View());
//
// options->overrides가 있으면 spawn과 같은 적용 부품으로 Stage 안에서 적용한다(16.29.12절 PF7c2a):
// 추가 Actor Entity ID·entityGuid는 NodeGuid(빈 경로 주소 Entity)이고, 집합이 지운 노드·만들지 않은
// 추가 노드를 가리키던 SoftEntityId는 비우고 진단한다(spawn과 같은 지우기 대응 — 나머지 값은
// 그대로). 원형 root가 없어도(본문 없는 prefab) 집합이 최상위 추가 Actor를 더하면 놓는다.
//
// options->references가 있으면 행마다 대상을 찾아 그 자리를 채운다(15.29.10절): 강한 자리는 Stage
// 뒤·Commit 전 staged 쓰기(대상은 살아 있는 중첩 객체), weak 자리는 Commit 뒤·편입 전 복원 쓰기다.
// 집합이 지운 노드·만들지 않은 추가 노드가 referrer인 행은 대상을 찾지 않고 건너뛴다(원인 진단은
// 삭제 선택·적용 부품의 고아 진단 — 수는 Debug 로그). 지운 대상은 null과
// PrefabReferenceToRemovedNode, 없는 필드는 PrefabOverrideOrphaned, 모양·대상 타입 다름은
// PrefabOverrideTypeMismatch 진단이고 놓기는 성공한다. 행은 집합 적용 뒤에 쓰므로 집합 값이 덮는
// 자리의 옛 행은 호출자가 빼고 넘긴다.
//
// options->retypedField가 SkipAndReport면 본문의 형이 바뀐 저장 필드 값을 클래스 기본값으로 두고
// 결과 retypedFields에 센다(Docs/Design/Prefab 16.41절 H6 — 기본 Reject는 TypeMismatch).
//
// 함수를 못 찾은 이벤트 바인딩은 버리지 않고 남긴다(다시 저장해도 잃지 않는다). 편집 World 하나에
// 프리팹 하나를 연다는 전제다(Entity ID가 원형 NodeGuid라 같은 원형·NodeGuid를 복사한 원형을 함께
// 열 수 없다).
//
// 오류: 원형 없음·nodes 길이 다름 InvalidArgument, 편집 World가 아니거나 PrefabWorld 구성이
// Editor가 아님 Unsupported(해석 전), 펼친 원형(경로 행이 둘 이상 — 중첩이 있음)
// Unsupported와 Error 로그(구성 prefab은 OpenPrefabAssetForEditing이 연다 — Docs/Design/Prefab
// 15.29.3절), 원형 구성이 PrefabWorld와 다름 InvalidArgument, 실효 root가 없음 CorruptData, 같은
// Entity ID(Actor NodeGuid)가 이미 World에 있음 AlreadyExists, 집합 검사·계획 오류(NestedInstance
// 추가 항목 Unsupported·PrefabOverridePathInvalid 등 — SpawnPrefabArchetype과 같다), 행 계약
// 위반(행이 있는데 resolve null·referrer가 실효 노드 수 밖·경로 단계 수 0 또는
// MaxPropertyPathSteps 초과 — Error 로그) InvalidArgument, resolve의 오류, 행 쓰기 오류(원소 index
// 범위 밖 CorruptData 등), 그 밖은 SpawnPrefabArchetype과 같다.
ROCKS_PREFAB_API Result<PrefabSpawnResult>
PlacePrefabArchetype(PrefabWorld& prefabs, const SharedPtr<const PrefabArchetype>& archetype,
                     ObjectHandle level, Span<ObjectHandle> nodes = {},
                     AssetDiagnostic* failure = nullptr,
                     const PrefabPlaceOptions* options = nullptr) noexcept;

} // namespace rocks
