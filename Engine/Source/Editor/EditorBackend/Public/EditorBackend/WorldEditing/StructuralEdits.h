#pragma once

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor {

// 기록되는 World 구조 변경 진입점이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.9절·
// 17.11절 ST4c3c — UE는 Modify된 Actor를 Transaction이 객체째 쥔다, Rocks는 같은 handle로 되살리는
// 스냅샷 기록이다). 열린 Transaction에 구조 단계를 더해 undo·redo가 Actor·Component·일반 하위
// 객체(40장 40.13절)를 없애고 같은 handle로 되살리거나 부착을 바꾸게 한다(c3).
//
// 공통 규칙:
// - history는 world의 Registry(world.Objects())를 기록해야 하고(아니면 InvalidArgument), world는
//   편집 World여야 한다(아니면 Unsupported — Game·Tryout은 기록하지 않는다). World Tick·hook
//   안이면 Busy다(World::CheckSettle — 구조 기록은 정리를 부른다).
// - 열린 Transaction이 없으면 기록 없이 연산하고 Warning을 남긴다(15.4절 — 명령 계층은 늘 연다).
//   적용 중·열린 편집·진행 중 InteractiveEdit는 Busy다(TransactionHistory::CheckStructuralEntry).
// - 기록은 world를 가리킨다. 기록부(RegistryEditing)는 world보다 먼저 부순다.
// - 되살린 객체에는 변경 통지 구독이 없다. TransactionEvent::revived로 다시 구독한다.

// Actor를 Spawn하고 생성을 기록한다(undo는 없애고 redo는 같은 handle로 되살린다). 오류: 공통
// 규칙의 오류, 기록 자리 확보 실패(Spawn 전 — TransactionHistory::ReserveStructural), Spawn
// 오류(World::SpawnActor), 기록 할당 실패·Spawn 사이 hook이 Transaction을 닫음(RecordStructural의
// 오류 — 그때 Actor는 파괴 요청된다).
//
// 사용 예:
//   TransactionScope scope(editing.History(), "Add Lamp");
//   auto lamp = SpawnActorRecorded(editing.History(), world, LampTypeId);
ROCKS_EDITORBACKEND_API Result<ObjectHandle>
SpawnActorRecorded(TransactionHistory& history, World& world, TypeId type,
                   const SpawnParams& params = {}) noexcept;

template <class T>
Result<ObjectHandle> SpawnActorRecorded(TransactionHistory& history, World& world,
                                        const SpawnParams& params = {}) noexcept {
    return SpawnActorRecorded(history, world, ObjectTypeIdOf<T>(), params);
}

// 기록 Spawn의 준비 단계다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.15절 — UE
// SpawnActorDeferred 뒤 FinishSpawning 전의 설정). function은 Constructed Actor(OnAwake 전 —
// hook·Tick 없음)에 Component를 더하고(World::AddComponent), Actor를 Outer로 둔 일반 하위 객체를
// 만들고(NewObject), 필드와 부가 데이터(40.6절)를 직접 쓴다. 그 안의 기록 진입점·명령·Transaction
// 열기는 Busy로 돌아오고, 값 편집(EditObjects·EditField)은 기록되지 않고 Spawn을 Busy로 실패시킨다
// (TransactionHistory::BeginSpawnPrepare). user는 function에 그대로 넘긴다. 실패를 돌려주면 Spawn이
// 그 오류로 실패한다.
struct SpawnPrepare {
    Result<void> (*function)(World& world, ObjectHandle actor, void* user) noexcept = nullptr;
    void* user = nullptr;
};

// 준비 단계가 있는 기록 Spawn이다(40.15절 — UE 새 지형 만들기처럼 FinishSpawning 전에 채워야 하는
// Actor). 순서: 공통 검사 → 기록 자리 확보 → World::SpawnActorDeferred → 준비 구간에서 prepare →
// FinishSpawning → 생성 기록 하나. 생성 기록은 FinishSpawning 뒤의 부분 트리 노드 목록(prepare가
// 만든 Component와 Actor 아래 일반 하위 객체 포함)만 둔다. 값 byte와 부가 byte(native 편집
// 데이터)는 undo가 그 부분 트리를 없애기 직전에 찍으므로, 같은 Transaction에서 생성 뒤 바뀐 값도
// 들어간다 — undo는 그 부분 트리째 없애고 redo는 같은 handle·이름·Outer·값·부가 byte로
// 되살린다(prepare를 다시 부르지 않는다, 기록은 prepare를 쥐지 않는다). 열린 Transaction이 없으면
// 같은 순서로 기록 없이 만들고 Warning이다.
//
// 오류: prepare.function null InvalidArgument(아무것도 바꾸지 않는다), 공통 규칙의 오류, 기록 자리
// 확보 실패(Spawn 전), SpawnActorDeferred의 오류, prepare의 오류, 준비 구간 값 편집 Busy,
// FinishSpawning의 오류, 기록 할당 실패·hook이 Transaction을 닫음(prepare 없는 오버로드와 같다).
// prepare·준비 구간·FinishSpawning이 실패하면 Actor를 파괴 요청하고(Component·일반 하위 객체가
// 함께 끝난다) 기록 없이 바뀐 것으로 알린다(NoteUnrecorded — prepare가 바깥을 바꿨을 수 있다).
//
// 사용 예:
//   Result<void> FillTerrain(World& world, ObjectHandle actor, void* user) noexcept;
//   TransactionScope scope(editing.History(), "New Terrain");
//   auto terrain = SpawnActorRecorded<Terrain>(editing.History(), world, {},
//                                              SpawnPrepare{&FillTerrain, &desc});
ROCKS_EDITORBACKEND_API Result<ObjectHandle>
SpawnActorRecorded(TransactionHistory& history, World& world, TypeId type,
                   const SpawnParams& params, const SpawnPrepare& prepare) noexcept;

template <class T>
Result<ObjectHandle> SpawnActorRecorded(TransactionHistory& history, World& world,
                                        const SpawnParams& params,
                                        const SpawnPrepare& prepare) noexcept {
    return SpawnActorRecorded(history, world, ObjectTypeIdOf<T>(), params, prepare);
}

// SpawnActorsRecorded의 Actor 하나다. params는 호출 동안 산다.
struct ActorSpawn {
    TypeId type{};
    const SpawnParams* params = nullptr;
    SpawnPrepare prepare{};
};

// 준비 단계가 있는 기록 Spawn 여럿을 구조 단계 하나로 한다(Docs/Design/RocksStrata/
// 40-PeerRequests.ko.md 40.15절 8). 단계마다 undo가 전체 GC를 한 번 하므로, 한 조작이 Actor를 많이
// 만들면 이 함수를 쓴다. spawns의 차례로 하나씩 만들고(Spawn → prepare → FinishSpawning), 모두
// 끝나면 기록한다. spawned는 spawns와 크기가 같고 같은 자리에 handle을 받는다.
//
// 오류: 빈 목록·크기 다름·params나 prepare.function이 null이면 InvalidArgument(아무것도 바꾸지
// 않는다), 그 밖은 준비 단계가 있는 SpawnActorRecorded와 같다. 하나라도 실패하면 앞에 만든 Actor도
// 모두 파괴 요청하고, spawned는 모두 null이다.
//
// 사용 예:
//   Array<ActorSpawn> spawns(allocator);      // region마다 하나
//   Array<ObjectHandle> regions(allocator);   // spawns와 같은 크기
//   auto done = SpawnActorsRecorded(editing.History(), world, spawns.View(), regions.View());
ROCKS_EDITORBACKEND_API Result<void> SpawnActorsRecorded(TransactionHistory& history, World& world,
                                                         Span<const ActorSpawn> spawns,
                                                         Span<ObjectHandle> spawned) noexcept;

// Actor들을 지우고 기록한다(17.3절 생명 주기 — undo는 같은 handle·이름·Level 순서로 되살린다).
// 순서: 바깥에서 부분 트리를 가리키는 강한 참조와 서로 다른 삭제 루트 사이의 강한 참조를 null로
// 끊어 기록하고(TransactionHistory::CutStrongReferences — World 장부 간선과 같은 루트 안 참조는
// 그대로), 모두 스냅샷을 찍은 뒤 모두 파괴하고, 정리(Settle)·회수(Collect)로 슬롯을 붙잡는다.
//
// 부착(17.11절 c3 — UE UWorld::DestroyActor): 파괴 전에 기록하며 뗀다(KeepWorld). 삭제 노드가
// 같은 루트 밖 부모(바깥 또는 다른 삭제 루트)에 붙어 있으면 떼고, 삭제 집합 밖 자식을 뗀다. undo는
// 되살린 뒤 원래 부모·socket·상대 Transform으로 다시 붙인다.
//
// 레벨에 놓은 prefab 인스턴스의 Actor는 인스턴스 전체를 지운다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절). 목록에 인스턴스가 있으면 하나라도 지우지 못했을 때 모두
// 되살린다. 읽기 전용 레벨의 인스턴스와 추적하지 않는 인스턴스의 Actor는 Unsupported다.
//
// 오류: 공통 규칙의 오류, 빈 목록·중복·파괴 대기 Actor InvalidArgument, 회수할 수 없는 때(Borrow·
// 생성 트랜잭션 중 — ObjectRegistry::CheckCollectSafepoint) Busy, 이 World의 Actor가
// 아님(GetActorState의 오류), 떼기 오류(SceneComponent::Detach — 끊기·떼기를 되돌린다), 끊기
// 오류(끊을 수 없는 참조 모양·Required 필드 Unsupported 등 — 아무것도 바꾸지 않는다), 기록 자리
// 확보·스냅샷 오류(아무것도 지우지 않고 끊기를 되돌린다 — TransactionHistory::RevertCut), 파괴 요청
// 실패(그 Actor만 남고 나머지는 지워져 기록된다 — 남은 Actor로 가는 참조는 끊긴 채 기록에 남고
// Error 로그, undo가 되돌린다), 삭제 사이 hook이 Transaction을 닫음(RecordStructural의 오류 — 지운
// 것을 되살리고 끊기를 되돌린다, Error 로그). 증분 GC cycle이 진행 중이면 회수 전에 닫는다(Marking
// 취소·Sweeping 끝냄).
//
// 사용 예:
//   TransactionScope scope(editing.History(), "Delete Actors");
//   if (auto deleted = DestroyActorsRecorded(editing.History(), world, selection); !deleted) {
//       ...   // 명령 계층은 scope를 Cancel한다
//   }
ROCKS_EDITORBACKEND_API Result<void>
DestroyActorsRecorded(TransactionHistory& history, World& world,
                      Span<const ObjectHandle> actors) noexcept;

// level의 레벨 스크립트를 scriptClass로 바꾸고 기록한다(Docs/Design/LevelScript 11.10절 —
// World::SetLevelScript의 기록하는 짝). 있던 것은 DestroyActorsRecorded의 순서로 지우고, 새것은
// SpawnActorRecorded처럼 기록한다. undo는 옛것을 같은 handle·이름·값으로 되살린다. scriptClass가
// 비면 지우기만 하고 null을 돌려준다(없었으면 아무것도 하지 않는다). 같은 클래스를 다시 줘도 새로
// 만든다(값이 기본값으로 돌아간다).
//
// 오류: 공통 규칙의 오류, World::CheckSetLevelScript의 오류(여기까지는 아무것도 바꾸지 않는다),
// 옛것을 지우는 DestroyActorsRecorded의 오류, 새것을 만드는 World::SetLevelScript의 오류(옛것을
// 지운 기록은 남는다 — 호출자가 Transaction을 취소해 되돌린다), 기록 오류.
//
// 사용 예:
//   TransactionScope scope(editing.History(), "Remove Level Script");
//   if (auto removed = SetLevelScriptRecorded(editing.History(), world, level, {}); !removed) {
//       ...   // 명령 계층은 scope를 Cancel한다
//   }
ROCKS_EDITORBACKEND_API Result<ObjectHandle>
SetLevelScriptRecorded(TransactionHistory& history, World& world, ObjectHandle level,
                       const ClassRef<LevelScript>& scriptClass) noexcept;

// actor에 type Component를 더하고 생성을 기록한다(World::AddComponent — undo는 없애고 redo는 같은
// handle·이름·Components 위치로 되살린다). 오류: 공통 규칙의 오류, 기록 자리 확보 실패(추가 전),
// AddComponent의 오류, 기록 할당 실패·추가 사이 hook이 Transaction을 닫음(그때 Component는 파괴
// 요청된다).
//
// 사용 예:
//   TransactionScope scope(editing.History(), "Add Light");
//   auto light = AddComponentRecorded<PointLightComponent>(editing.History(), world, actor);
ROCKS_EDITORBACKEND_API Result<ObjectHandle> AddComponentRecorded(TransactionHistory& history,
                                                                  World& world, ObjectHandle actor,
                                                                  TypeId type) noexcept;

// 이름과 공개 전 채우기를 정해 더하고 기록한다(World::AddComponent의 같은 인수). 기록은 options를
// 쥐지 않는다. undo가 없애기 직전에 값을 찍으므로 redo는 prepare를 다시 부르지 않고 그 값으로
// 되살린다. 오류: 위의 오류, 쓰이는 이름 AlreadyExists, prepare의 오류(아무것도 더하지 않는다).
//
// 사용 예:
//   ComponentCreateOptions options;
//   options.name = "MeshBatch_7f3a";
//   auto made = AddComponentRecorded(editing.History(), world, actor, type, options);
ROCKS_EDITORBACKEND_API Result<ObjectHandle>
AddComponentRecorded(TransactionHistory& history, World& world, ObjectHandle actor, TypeId type,
                     const ComponentCreateOptions& options) noexcept;

template <class T>
Result<ObjectHandle> AddComponentRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle actor) noexcept {
    return AddComponentRecorded(history, world, actor, ObjectTypeIdOf<T>());
}

// 기록 Component 추가의 준비 단계다(Docs/Design/Terrain 7.9.3절 TNR24 — UE NewObject 뒤
// RegisterComponent 전의 설정). function은 아직 등록하지 않은 Component의 필드와 부가 데이터를 직접
// 쓴다. 그 안에서 할 수 없는 일은 SpawnPrepare와 같다. user는 function에 그대로 넘긴다.
struct ComponentPrepare {
    Result<void> (*function)(World& world, ObjectHandle component, void* user) noexcept = nullptr;
    void* user = nullptr;
};

// 준비 단계가 있는 기록 Component 추가다. 등록(OnRegister)이 필드 값을 읽는 Component를 더할 때
// 쓴다. 순서: 공통 검사 → 기록 자리 확보 → World::AddComponentDeferred → 준비 구간에서 prepare →
// FinishAddingComponent → 생성 기록. undo와 redo는 준비 단계 없는 추가와 같고 redo는 prepare를 다시
// 부르지 않는다. 열린 Transaction이 없으면 같은 순서로 기록 없이 더하고 Warning이다.
//
// 오류: prepare.function null InvalidArgument(아무것도 바꾸지 않는다), 준비 단계 없는 추가의 오류,
// prepare의 오류, 준비 구간 값 편집 Busy, FinishAddingComponent의 오류. prepare나 등록이 실패하면
// Component를 파괴 요청하고 기록 없이 바뀐 것으로 알린다(NoteUnrecorded).
//
// 사용 예:
//   Result<void> FillTile(World& world, ObjectHandle component, void* user) noexcept;
//   TransactionScope scope(editing.History(), "Add Terrain Components");
//   auto tile = AddComponentRecorded<TerrainComponent>(editing.History(), world, terrain,
//                                                      ComponentPrepare{&FillTile, &desc});
ROCKS_EDITORBACKEND_API Result<ObjectHandle>
AddComponentRecorded(TransactionHistory& history, World& world, ObjectHandle actor, TypeId type,
                     const ComponentPrepare& prepare) noexcept;

template <class T>
Result<ObjectHandle> AddComponentRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle actor,
                                          const ComponentPrepare& prepare) noexcept {
    return AddComponentRecorded(history, world, actor, ObjectTypeIdOf<T>(), prepare);
}

// AddComponentsRecorded의 Component 하나다.
struct ComponentAdd {
    ObjectHandle actor{};
    TypeId type{};
    ComponentPrepare prepare{};
};

// 준비 단계가 있는 기록 Component 추가 여럿을 구조 단계 하나로 한다(40.15절 8 — 까닭은
// SpawnActorsRecorded와 같다). adds의 차례로 하나씩 더하고 등록한다. Actor는 서로 달라도 된다.
// added는 adds와 크기가 같고 같은 자리에 handle을 받는다.
//
// 오류: 빈 목록·크기 다름·prepare.function null·루트가 없는 Actor는 InvalidArgument(아무것도 바꾸지
// 않는다 — 루트가 없으면 AddComponentRecorded로 루트부터 더한다), 그 밖은 준비 단계가 있는
// AddComponentRecorded와 같다. 하나라도 실패하면 앞에 더한 것도 모두 파괴 요청하고, added는 모두
// null이다.
//
// 사용 예:
//   const ComponentAdd adds[] = {{terrain, tileType, {&FillTile, &tile}},
//                                {terrain, collisionType, {&FillCollision, &tile}}};
//   ObjectHandle added[2];
//   auto done = AddComponentsRecorded(editing.History(), world, adds, added);
ROCKS_EDITORBACKEND_API Result<void> AddComponentsRecorded(TransactionHistory& history,
                                                           World& world,
                                                           Span<const ComponentAdd> adds,
                                                           Span<ObjectHandle> added) noexcept;

// Component들을 지우고 기록한다(17.11절 c3 — UE 서브오브젝트 편집기의 삭제). 목록 순서대로
// SceneComponent면 UE USceneComponent::DestroyComponent(true)의 비루트 경로를 기록하며 한다: 자신을
// 부모에서 떼고(KeepWorld), EditorOnly 아닌 첫 자식(없으면 첫 자식)을 그 부모의 자신이 있던 자리에
// 붙이고, 나머지 자식을 승격한 자식 아래에 붙인다(KeepWorld, socket 없음). 부모가 없으면 승격하지
// 않고 모든 자식을 뗀다(UE와 같다). 그 뒤 순서는 DestroyActorsRecorded와 같다(끊기·스냅샷·파괴·
// 정리·회수). undo는 같은 handle·이름·Components 위치로 되살리고 원래 계층·자식 순서로 되붙인다.
//
// 오류: 공통 규칙의 오류, 빈 목록·중복·파괴 대기(소유 Actor 포함) InvalidArgument, 루트
// Component·선언 subobject(ObjectOrigin::ClassSubobject) Unsupported(UE도 Instance Component만
// 지운다 — Warning), 이 World의 Component가 아님(GetComponentState의 오류), 그 밖은
// DestroyActorsRecorded와 같다.
//
// 사용 예:
//   TransactionScope scope(editing.History(), "Delete Components");
//   (void)DestroyComponentsRecorded(editing.History(), world, selectedComponents);
ROCKS_EDITORBACKEND_API Result<void>
DestroyComponentsRecorded(TransactionHistory& history, World& world,
                          Span<const ObjectHandle> components) noexcept;

// outer 아래 name으로 type 일반 하위 객체를 만들고 생성을 기록한다(Docs/Design/RocksStrata/
// 40-PeerRequests.ko.md 40.13절 SO1 — UE ALandscape::CreateLayer의 NewObject(this, …,
// RF_Transactional)). undo는 없애고(Discard — 이름이 풀리고 레벨 저장에 없다) redo는 같은 handle·
// 이름·Outer로 되살린다. 일반 하위 객체는 World 장부 밖 Inner다(Actor·Component·Level이 아닌 형).
// 형이 선언한 subobject도 같은 생성에서 만든다(ConstructionContext::CreateDeclaredSubobjects — UE
// 생성자의 CreateDefaultSubobject).
//
// 수명: World Registry에서 Outer는 Inner를 살리지 않는다. 기록은 "있음" 동안 객체를 쥐므로 같은
// Transaction에서 주인 필드(예: ObjectRefArray 목록)에 넣기 전 회수에도 산다. 열린 Transaction이
// 없으면 쥐는 것이 없다 — 호출자가 곧바로 강한 참조로 잇는다. 이름은 호출자가 정한다(UE
// MakeUniqueObjectName도 호출자 몫).
//
// outer는 이 World Registry의 살아 있는 객체이고 Outer 사슬(자신 포함)이 파괴 대기 아닌 이 World
// Actor에 닿아야 한다(Actor 자신·그 Component·다른 하위 객체).
//
// 오류: 공통 규칙의 오류, 빈 name InvalidArgument, type이 Actor·Component·Level(또는 파생)이면
// Unsupported(Warning — SpawnActorRecorded·AddComponentRecorded를 쓴다), 등록되지 않은 type은 그
// 조회 오류, outer 조회 오류(StaleHandle 등)·Actor에 닿지 않는 outer InvalidArgument, 기록 자리
// 확보 실패(만들기 전), 생성 오류(이미 쓰는 이름 AlreadyExists, 선언 subobject 만들기 오류 등 —
// 생성 트랜잭션이 되돌린다), 기록 할당 실패·있음 고정 실패·만들기 사이 hook이 Transaction을
// 닫음(그때 객체는 Discard된다). 실패하면 Registry는 그대로다.
//
// 사용 예:
//   TransactionScope scope(editing.History(), "Create Layer");
//   auto layer = NewSubobjectRecorded<TerrainEditLayer>(editing.History(), world, terrain,
//                                                       "Layer_1");
//   // 같은 Transaction에서 주인 목록에 넣는다(PathInsertElement 등).
ROCKS_EDITORBACKEND_API Result<ObjectHandle> NewSubobjectRecorded(TransactionHistory& history,
                                                                  World& world, ObjectHandle outer,
                                                                  TypeId type,
                                                                  StringView name) noexcept;

template <class T>
Result<ObjectHandle> NewSubobjectRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle outer, StringView name) noexcept {
    return NewSubobjectRecorded(history, world, outer, ObjectTypeIdOf<T>(), name);
}

// 일반 하위 객체들을 지우고 기록한다(40.13절 — UE ALandscape::DeleteLayer, 객체는 저장되지 않는다).
// 순서는 DestroyActorsRecorded와 같다(끊기 → 모두 스냅샷 → 모두 Discard → 회수)이고 부착 단계가
// 없다. undo는 같은 handle·이름·Outer로 되살리고 리플렉션 밖 데이터(부가 byte — 40.6절)를 되읽는다.
// 주인 필드의 참조는 먼저 값 편집으로 빼는 것을 권한다 — 남은 강한 참조는 끊기가 null로 기록한다
// (ObjectRefArray 원소는 빠지지 않고 null로 남는다).
//
// 오류: 공통 규칙의 오류, 빈 목록·중복·한 객체가 다른 객체의 부분 트리 안 InvalidArgument, 회수할
// 수 없는 때 Busy(ObjectRegistry::CheckCollectSafepoint), 객체 조회 오류(StaleHandle 등), 부분
// 트리에 Actor·Component·Level 노드가 있거나 선언 subobject(ObjectOrigin::ClassSubobject — 형
// 생성자가 만든 것)면 Unsupported(Warning), Actor에 닿지 않는 Outer InvalidArgument, 그 밖은
// DestroyActorsRecorded와 같다. 열린 Transaction이 없으면 끊기를 기록할 수 없으므로 부분 트리
// 밖에서 그 안을 강한 참조로 가리키는 객체가 있으면 Unsupported(Warning)다. 검사 실패면 아무것도
// 바꾸지 않는다.
//
// 사용 예:
//   TransactionScope scope(editing.History(), "Delete Layer");
//   // 주인 목록에서 먼저 뺀다(PathRemoveElement 등).
//   (void)DestroySubobjectsRecorded(editing.History(), world, layers);
ROCKS_EDITORBACKEND_API Result<void>
DestroySubobjectsRecorded(TransactionHistory& history, World& world,
                          Span<const ObjectHandle> objects) noexcept;

// child를 parent의 socket에 rules로 붙이고 기록한다(UE 편집 부착 — 기본 KeepWorldTransform).
// undo·redo는 부모·socket·상대 Transform·부모 자식 목록 안 자리를 기록한 값으로 되쓴다
// (SceneComponent::RestoreAttachment — 값 기록을 남기지 않는다). child나 기록한 부모가 그 사이 기록
// 밖에서 없어졌으면 Warning 뒤 건너뛴다. 이미 그 상태면 기록 없이 성공이다. 오류: 공통 규칙의 오류,
// child·parent가 이 World의 파괴 대기 아닌 SceneComponent가 아님(GetComponentState의 오류·파괴 대기
// InvalidArgument·TypeMismatch), SceneComponent::AttachTo의 오류(바뀌지 않는다), 기록
// 실패(되돌린다).
//
// parent가 자식 Actor(ChildActorComponent가 만든 Actor)의 것이면 그 자식을 만든 컴포넌트에 socket
// 없이 붙인다. child가 자식 Actor의 것이면 Unsupported다(떼기도 같다).
//
// 사용 예:
//   TransactionScope scope(editing.History(), "Attach");
//   (void)AttachRecorded(editing.History(), world, lampRoot, tableRoot);
ROCKS_EDITORBACKEND_API Result<void>
AttachRecorded(TransactionHistory& history, World& world, ObjectHandle child, ObjectHandle parent,
               const AttachmentRules& rules = AttachmentRules::KeepWorldTransform(),
               StringView socket = {}) noexcept;

// child를 부모에서 rule로 떼고 기록한다(UE 편집 떼기 — 기본 KeepWorld). 부모가 없으면 기록 없이
// 성공이다. 오류는 AttachRecorded와 같다(SceneComponent::Detach의 오류).
ROCKS_EDITORBACKEND_API Result<void>
DetachRecorded(TransactionHistory& history, World& world, ObjectHandle child,
               AttachmentRule rule = AttachmentRule::KeepWorld) noexcept;

} // namespace rocks::editor
