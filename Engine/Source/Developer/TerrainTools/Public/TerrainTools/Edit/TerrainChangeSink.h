#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Edit/TerrainActorSpawn.h>
#include <TerrainTools/Edit/TerrainChangeRecord.h>
#include <TerrainTools/Edit/TerrainComponentAdd.h>
#include <TerrainTools/Edit/TerrainComponentPrepare.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>
#include <TerrainTools/Edit/TerrainSpawnPrepare.h>

namespace rocks {

class World;
struct SpawnParams;
#if ROCKS_WITH_EDITOR_DATA
struct TerrainWeightPlaneRecord;
#endif

// TerrainEditData 쓰기의 변경 기록 받는 쪽이다(Docs/Design/Terrain 5.5절, TND10). 에디터는
// Transaction에 사각형 차이 단계를 쌓는 sink(TerrainEditor — 5.7절)를, commandlet·쿠커는
// TerrainDiscardChangeSink를 넘긴다. 그래서 TerrainTools가 Editor 모듈에 의존하지 않는다.
//
// 사용 예:
//   class StrokeSink final : public TerrainChangeSink {
//       Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override;
//       Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override;
//   };
//
// 구조 함수 여섯(CreateSubobject·DestroySubobjects — 5.5절 TN2d2a3, SpawnActors — 8.5절 TN2d3,
// DestroyActors — 5.7절 TN2d4d, AddComponents·DestroyComponents — 7.9.3절)은 기록하지 않는 기본
// 구현이 있다. 실행 취소가 있는 sink만 바꾼다. 뒤의 넷은 목록을 받고, 에디터 sink는 호출 한 번을
// 구조 단계 하나로 기록한다. 단계마다 undo가 전체 GC를 하므로, 도구는 많은 대상을 한 번에
// 넘긴다(9.8.3절).
//
// 수명: TerrainEditData가 사는 동안 빌린다. 같은 스레드에서만 불린다.
class ROCKS_TERRAINTOOLS_API TerrainChangeSink {
public:
    virtual ~TerrainChangeSink() = default;

    // 쓰기가 component 하나의 평면을 바꾸기 전에 부른다. 실패를 돌려주면 쓰기는 그 오류로 끝나고
    // 아무 평면도 바꾸지 않는다(에디터 sink는 열린 Transaction이 없으면 NotFound,
    // change.component가 null이면 InvalidArgument — 조용히 기록 없이 쓰지 않는다). change의 span은
    // 이 호출 동안만 유효하다.
    virtual Result<void> RecordChange(const TerrainChangeRecord& change) noexcept = 0;

    // edit layer 조작이 component의 layer 항목을 넣거나 빼기 전에 부른다(5.5절 TN2d2). 실패를
    // 돌려주면 조작은 그 오류로 끝나고 아무 component도 바꾸지 않는다. entry.removed와
    // entry.added는 이 호출 동안만 유효하다(sink가 복사한다).
    virtual Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept = 0;

#if ROCKS_WITH_EDITOR_DATA
    // 칠 layer 조작이 component의 weight 평면 하나를 통째로 옮기거나 빼기 전에 부른다(8.10.4절).
    // 실패를 돌려주면 조작은 그 오류로 끝나고 아무 평면도 바꾸지 않는다. record.removed는 이 호출
    // 동안만 유효하다. 기본 구현은 Unsupported다 — 이 기록을 모르는 sink로 칠 layer를 바꾸면 되돌릴
    // 수 없는 변경이 되므로 거부한다.
    virtual Result<void> RecordWeightPlane(const TerrainWeightPlaneRecord& record) noexcept {
        (void)record;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
#endif

    // 한 조작이 남길 수 있는 기록 byte 예산이다(5.5절 TN2d2b1 — 큰 Clear·Delete가 넘으면
    // Warning). 에디터 sink는 TransactionLimits::maxSnapshotBytes를 돌려준다(그 Transaction은
    // 다음 Begin 때 기록부에서 버려져 되돌릴 수 없게 된다). 기본값은 한없음이다(기록하지 않는
    // sink).
    virtual usize SnapshotBudgetBytes() const noexcept {
        return NumericLimits<usize>::Max();
    }

    // edit layer Create가 layer 객체를 만든다(5.5절 TN2d2a3 — 구조 함수). outer(지형 주인) 아래
    // name으로 type 객체를 만들어 handle을 돌려준다. 기본 구현은 기록하지 않고 World Registry
    // 생성(ConstructionContext — 형이 선언한 subobject도 함께)으로 만든다. 에디터 sink(TN2d4)는
    // Strata NewSubobjectRecorded로 만들어 undo가 객체를 없애고 redo가 같은 handle로 되살리게
    // 한다. 실패는 그 오류이고(생성의 AlreadyExists·Busy 등) 조작이 원인을 적은 Error를 남긴다.
    // 돌려준 handle은 강한 참조로 쥐지 않으므로(World Registry에서 Outer는 Inner를 살리지 않는다)
    // 조작이 같은 게임 스레드 안에서 바로 주인 목록(editLayers)에 잇거나 없앤다(그 사이 GC가 돌지
    // 않는다). 예:
    //   auto made = sink.CreateSubobject(world, terrain, ObjectTypeIdOf<TerrainStandardLayer>(),
    //                                    "TerrainStandardLayer_0");
    virtual Result<ObjectHandle> CreateSubobject(World& world, ObjectHandle outer, TypeId type,
                                                 StringView name) noexcept;

    // edit layer Create 되돌림·Delete가 layer 객체를 없앤다(5.5절 TN2d2a3 — 구조 함수). 기본
    // 구현은 기록하지 않고 객체마다 ObjectRegistry::Discard다(이름이 바로 풀리고 CollectInners·
    // 이름 찾기에서 빠진다). 에디터 sink는 Strata DestroySubobjectsRecorded로 없애 undo가 같은
    // handle로 되살리게 한다. 실패는 처음 실패한 객체의 오류이고(Busy 등 — 앞 객체는 이미 없앴을
    // 수 있다) 조작이 원인을 적은 Error를 남긴다. 예:
    //   const ObjectHandle doomed[] = {layer};
    //   auto destroyed = sink.DestroySubobjects(world, Span<const ObjectHandle>(doomed));
    virtual Result<void> DestroySubobjects(World& world, Span<const ObjectHandle> objects) noexcept;

    // 새 지형 만들기가 Actor를 만든다(8.5절 TN2d3 — 구조 함수). type Actor를 params로 지연 생성하고
    // prepare.Prepare(world, actor)로 채운 뒤 FinishSpawning한다. 기본 구현은 기록하지 않는다.
    // 에디터 sink(TN2d4)는 Strata SpawnActorRecorded(준비 단계 — TNR22)로 만들어 undo가 Actor를
    // 없애고 redo가 같은 handle·부분 트리(prepare가 만든 component·하위 객체 포함)로 되살리게 한다.
    // 실패: SpawnActorDeferred의 오류(등록되지 않은 형 TypeMismatch, 없는 Level·파괴 대기 Level 등
    // — World.h), prepare나 FinishSpawning의 오류 — 둘 다 Actor를 파괴 요청한 뒤 돌려준다(World에
    // 남는 것이 없다. 파괴 요청이 실패하면 Error를 남긴다). 조작이 원인을 적은 Error를 남긴다.
    // prepare는 이 호출 동안만 쓴다. 예:
    //   auto spawned = sink.SpawnActor(world, ObjectTypeIdOf<Terrain>(), params, prepare);
    Result<ObjectHandle> SpawnActor(World& world, TypeId type, const SpawnParams& params,
                                    TerrainSpawnPrepare& prepare) noexcept;

    // SpawnActor를 spawns의 차례로 하고 handle을 spawned의 같은 자리에 둔다. spawned의 크기는
    // spawns와 같다. 하나라도 실패하면 앞에 만든 것도 모두 없애고 그 오류이며 spawned는 모두
    // null이다. 에디터 sink는 Strata SpawnActorsRecorded로 단계 하나를 남긴다. 빈 목록과 크기가
    // 다른 spawned는 InvalidArgument다. 예:
    //   auto made = sink.SpawnActors(world, spawns.View(), regions.View());
    virtual Result<void> SpawnActors(World& world, Span<const TerrainActorSpawn> spawns,
                                     Span<ObjectHandle> spawned) noexcept;

    // 새 지형 만들기가 등록되지 못한 Actor를 없앤다(8.5절 TN2d3 "실패", 5.7절 TN2d4d — SpawnActor가
    // 성공한 뒤의 정리). 기본 구현은 기록하지 않고 World::DestroyActor다(파괴 요청 — 이미 정리
    // 대기면 성공). 에디터 sink는 Strata DestroyActorsRecorded로 없애 undo가 같은 handle로 되살리게
    // 한다(기록된 생성 단계의 Actor를 기록 밖에서 없애지 않는다). 오류는 그 함수의 오류다(조작이
    // 원인을 적은 Error를 남긴다). 예:
    //   auto destroyed = sink.DestroyActor(world, terrain);
    Result<void> DestroyActor(World& world, ObjectHandle actor) noexcept;

    // actors를 모두 없앤다. 기본 구현은 먼저 모두 이 World의 Actor인지 보고, 아니면 아무것도 없애지
    // 않는다. 에디터 sink는 DestroyActorsRecorded로 단계 하나를 남긴다. 빈 목록은
    // InvalidArgument다.
    virtual Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept;

    // component 더하기가 actor에 component 하나를 만든다(7.9.3절 — 구조 함수). type component를
    // 미뤄 추가하고 prepare.Prepare(world, component)로 채운 뒤 등록한다. 기본 구현은 기록하지
    // 않는다. 에디터 sink는 Strata AddComponentRecorded(준비 단계 — TNR24)로 만들어 undo가
    // component를 없애고 redo가 같은 handle로 되살리게 한다. 실패: AddComponentDeferred,
    // prepare, FinishAddingComponent의 오류이고 만든 component는 파괴 요청한다. 조작이 원인을 적은
    // Error를 남긴다. prepare는 이 호출 동안만 쓴다. 예:
    //   auto added = sink.AddComponent(world, terrain, ObjectTypeIdOf<TerrainComponent>(), tile);
    Result<ObjectHandle> AddComponent(World& world, ObjectHandle actor, TypeId type,
                                      TerrainComponentPrepare& prepare) noexcept;

    // AddComponent를 adds의 차례로 하고 handle을 added의 같은 자리에 둔다. added의 크기는 adds와
    // 같다. Actor는 서로 달라도 되고 모두 루트가 있어야 한다. 하나라도 실패하면 앞에 더한 것도 모두
    // 없애고 그 오류이며 added는 모두 null이다. 에디터 sink는 Strata AddComponentsRecorded로 단계
    // 하나를 남긴다. 빈 목록과 크기가 다른 added는 InvalidArgument다. 예:
    //   auto made = sink.AddComponents(world, adds.View(), handles.View());
    virtual Result<void> AddComponents(World& world, Span<const TerrainComponentAdd> adds,
                                       Span<ObjectHandle> added) noexcept;

    // component 지우기가 component들을 없앤다(7.9.3절 — 구조 함수). 성공하면 색인에서도 빠져 있다.
    // 기본 구현은 기록하지 않고, 정리할 수 있는지 먼저 본 뒤(World::CheckSettle의 오류면 아무것도
    // 바꾸지 않는다) DestroyComponent와 World::Settle을 부른다. 에디터 sink는 Strata
    // DestroyComponentsRecorded로 없애 undo가 같은 handle로 되살리게 한다. 실패는 처음 실패한
    // 일의 오류이고 앞의 component는 이미 없앴을 수 있다. 예:
    //   auto destroyed = sink.DestroyComponents(world, doomed.View());
    virtual Result<void> DestroyComponents(World& world,
                                           Span<const ObjectHandle> components) noexcept;
};

} // namespace rocks
