#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>

namespace rocks {

class World;
class TerrainRectChangeStep;

namespace editor {
class TransactionHistory;
} // namespace editor

// 에디터의 지형 변경 기록 sink다(Docs/Design/Terrain 5.7절 TN2d4a2). TerrainTools 쓰기·edit layer
// 조작의 기록을 열린 Transaction의 TerrainRectChangeStep에 모아 undo·redo가 되돌리게 한다. 구조
// 함수(CreateSubobject·DestroySubobjects·SpawnActor·DestroyActor·AddComponent·DestroyComponents)는
// Strata의 기록 진입점(NewSubobjectRecorded·DestroySubobjectsRecorded·SpawnActorRecorded·
// DestroyActorsRecorded·AddComponentRecorded·DestroyComponentsRecorded)으로 만들고 없앤다.
//
// 조작 범위: BeginOperation이 열린 Transaction id를 묶고 EndOperation이 푼다. 획 하나(도구
// Transaction 하나)나 edit layer 조작 하나가 범위 하나다. 범위 밖 기록·구조 함수는
// InvalidArgument, 열린 Transaction이 묶은 id와 다르거나 없으면 NotFound다(둘 다 Error 로그 —
// 조용히 기록 없이 쓰지 않는다). 구조 함수의 world가 sink의 World가 아니면 InvalidArgument다.
//
// 단계 고르기: 기록마다 이 sink가 마지막으로 넣은 단계가 아직 그 Transaction의 마지막 단계
// (TransactionHistory::LastOpenStep)이고 그 기록 component의 소유 Actor가 그 단계 기준과 같으면
// 그 단계에 붙인다. 아니면 새 단계를 만들어 ReserveStructural → RecordStructural로 넣는다. 그래서
// 사이에 다른 값·구조 단계가 끼면 새 단계가 되어 Transaction 안 순서가 조작 순서와 같고, 다른
// 패키지(TerrainRegion)의 기록은 늘 새 단계라 패키지 기록·dirty가 빠지지 않는다.
//
// 사용 예:
//   TransactionScope scope(history, "Sculpt");
//   TerrainEditorChangeSink sink(history, world);
//   if (auto begun = sink.BeginOperation(); !begun) { return begun; }
//   auto edit = TerrainWorldEdit::Open(world, terrainGuid, sink);
//   ... 쓰기 ...
//   sink.EndOperation();
//
// 수명: history·world를 빌리고 둘보다 먼저 부순다. 만든 단계는 Transaction이 소유한다. 게임
// 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorChangeSink final : public TerrainChangeSink {
public:
    TerrainEditorChangeSink(editor::TransactionHistory& history, World& world) noexcept;
    ~TerrainEditorChangeSink() override;

    TerrainEditorChangeSink(const TerrainEditorChangeSink&) = delete;
    TerrainEditorChangeSink& operator=(const TerrainEditorChangeSink&) = delete;

    // 조작 범위를 연다(열린 Transaction id를 묶는다). 오류: 열린 Transaction이 없으면 NotFound,
    // 이미 범위 안이면 InvalidArgument(둘 다 Error 로그, 그대로다).
    Result<void> BeginOperation() noexcept;

    // 조작 범위를 닫는다(범위 밖이면 아무것도 하지 않는다). 다음 범위는 새 단계부터 쓴다.
    void EndOperation() noexcept;

    bool InOperation() const noexcept {
        return operating_;
    }

    // 이 범위에서 마지막으로 기록을 넣은 단계다(없으면 null — Transaction이 소유하고 그 Transaction
    // 동안만 유효하다. 비교·확인에만 쓴다).
    const TerrainRectChangeStep* CurrentStep() const noexcept {
        return current_;
    }

    // 사각형 기록을 단계에 넣는다(클래스 주석의 고르기). 오류: 범위 검사(InvalidArgument·
    // NotFound), component가 null이면 InvalidArgument, component·소유 proxy 읽기 오류, proxy가
    // 레벨에 놓은 prefab 인스턴스의 것이면 Unsupported, 값 길이가 사각형과 다르면 InvalidArgument,
    // 할당 실패 OutOfMemory, ReserveStructural·RecordStructural의 오류(모두 Error 로그 — 아무것도
    // 기록하지 않는다).
    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override;

    // layer 항목 기록을 단계에 넣는다. 오류는 RecordChange와 같다(Removed인데 removed가 null이면
    // InvalidArgument).
    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override;

    // weight 평면 기록을 단계에 넣는다. 오류는 RecordChange와 같다(뺀 기록인데 removed가 null이면
    // InvalidArgument).
    Result<void> RecordWeightPlane(const TerrainWeightPlaneRecord& plane) noexcept override;

    // 기록부 예산 TransactionLimits::maxSnapshotBytes다.
    usize SnapshotBudgetBytes() const noexcept override;

    // 범위·World 검사 뒤 editor::NewSubobjectRecorded다(undo가 없애고 redo가 같은 handle로
    // 되살린다). 오류: 범위 검사, world가 sink의 World가 아니면 InvalidArgument(Error 로그),
    // NewSubobjectRecorded의 오류.
    Result<ObjectHandle> CreateSubobject(World& world, ObjectHandle outer, TypeId type,
                                         StringView name) noexcept override;

    // 범위·World 검사 뒤 editor::DestroySubobjectsRecorded다(undo가 같은 handle로 되살린다).
    // 오류는 CreateSubobject와 같고 마지막은 DestroySubobjectsRecorded의 오류다.
    Result<void> DestroySubobjects(World& world,
                                   Span<const ObjectHandle> objects) noexcept override;

    // 범위·World 검사 뒤 editor::SpawnActorsRecorded(준비 단계 SpawnPrepare가 prepare.Prepare를
    // 부른다 — 5.7절 TN2d4d)다. 생성 단계 하나가 기록되어 undo가 Actor·component·하위 객체를 없애고
    // redo가 같은 handle로 되살린다. 그 뒤의 기록은 새 단계에 든다. 오류는 CreateSubobject와 같고
    // 마지막은 SpawnActorsRecorded의 오류다(prepare·FinishSpawning 실패면 Actor를 남기지 않고
    // 기록하지 않는다). prepare는 이 호출 동안만 쓴다.
    Result<void> SpawnActors(World& world, Span<const TerrainActorSpawn> spawns,
                             Span<ObjectHandle> spawned) noexcept override;

    // 범위·World 검사 뒤 editor::DestroyActorsRecorded다(undo가 같은 handle로 되살린다). 오류는
    // CreateSubobject와 같고 마지막은 DestroyActorsRecorded의 오류다.
    Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept override;

    // 범위·World 검사 뒤 editor::AddComponentsRecorded(준비 단계 ComponentPrepare가
    // prepare.Prepare를 부른다 — 7.9.3절)다. undo가 component를 없애고 redo가 같은 handle로
    // 되살린다(prepare를 다시 부르지 않는다). 오류는 CreateSubobject와 같고 마지막은
    // AddComponentsRecorded의 오류다. prepare는 이 호출 동안만 쓴다.
    Result<void> AddComponents(World& world, Span<const TerrainComponentAdd> adds,
                               Span<ObjectHandle> added) noexcept override;

    // 범위·World 검사 뒤 editor::DestroyComponentsRecorded다(undo가 편집 소스까지 같은 handle로
    // 되살린다). 오류는 CreateSubobject와 같고 마지막은 DestroyComponentsRecorded의 오류다.
    Result<void> DestroyComponents(World& world,
                                   Span<const ObjectHandle> components) noexcept override;

private:
    // 범위와 열린 Transaction을 본다(what은 로그에 쓰는 기록 이름).
    Result<void> CheckRecording(const char* what) const noexcept;
    // 범위 검사 뒤 구조 함수의 world가 sink의 World인지 본다.
    Result<void> CheckStructural(const World& world, const char* what) const noexcept;
    // 넣을 기록이다. 하나만 null이 아니다.
    struct Pending {
        const TerrainChangeRecord* change = nullptr;
        const TerrainLayerEntryRecord* entry = nullptr;
        const TerrainWeightPlaneRecord* plane = nullptr;
    };

    static Result<void> AddTo(TerrainRectChangeStep& step, const Pending& record) noexcept;
    // record를 고른 단계에 넣는다.
    Result<void> Append(ObjectHandle component, const Pending& record) noexcept;

    editor::TransactionHistory& history_;
    World& world_;
    // 이 sink가 마지막으로 넣은 단계다(Transaction이 소유한다). 범위의 Transaction이 열린 동안은
    // 기록부가 구조 단계를 버리지 않으므로(닫힘·Cancel은 OpenId가 바뀌어 CheckRecording이 막는다)
    // LastOpenStep과 같으면 살아 있는 이 단계다.
    TerrainRectChangeStep* current_ = nullptr;
    uint64 operationId_ = 0;
    bool operating_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
