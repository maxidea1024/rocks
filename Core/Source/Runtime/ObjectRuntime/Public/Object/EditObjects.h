#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/DetachedPath.h>
#include <Object/EditChange.h>
#include <Object/ObjectAccessContext.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>

// 편집 쓰기 진입점과 편집 관찰자다(Docs/Design/ChangeNotification.ko.md CN-D17–CN-D19·CN-D27·CN-D28
// — CN3a·CN3b). 에디터 데이터 빌드(ROCKS_WITH_EDITOR_DATA — CN-D26)만 있다: Inspector·도구의 편집이
// 타입 hook(BeforeEdit·AfterEdit·CanEdit)과 Registry 범위 관찰자(Transaction 기록·dirty
// 표시·override 기록)를 UE 다중 선택 순서로 지나고, Transaction(CU4)은 undo
// 기록(CaptureUndoValue)과 적용 (ApplyUndo — AfterUndo·OnUndoApplied)을 쓴다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class ObjectRegistry;

// 편집 요청이다: 다중 선택 객체, 편집 항목(경로·종류 — 여럿), 출처. 모든 view는 편집 호출 동안
// 유효해야 한다.
struct EditRequest {
    Span<const ObjectHandle> objects{};
    Span<const EditItem> items{};
    EditOrigin origin = EditOrigin::User;
};

// 객체 하나의 쓰기 결과다(EditObjects의 쓰기 콜백이 돌려준다).
struct EditWrite {
    EditWriteState state = EditWriteState::NotWritten;
    // 값이 바뀌었는지다.
    bool changed = false;
    // 실패면 그 오류다(state가 Partial이면 일부를 쓴 뒤의 실패다).
    ErrorCode error = ErrorCode::None;
};

// 관찰자가 받는 객체 하나의 결과다(OnAfterEdit — 객체 순서).
struct EditObjectResult {
    ObjectHandle object{};
    EditWriteState write = EditWriteState::NotWritten;
    bool changed = false;
    bool cancelled = false;
    ErrorCode result = ErrorCode::None;
};

// 관찰자가 받는 편집 하나다. objects는 편집에 들어간 객체(같은 값으로 빠진 객체 제외), results는
// OnAfterEdit·OnEditCancelled·OnUndoApplied에서 objects와 같은 순서다. kind는 General이면
// 항목마다의 종류이고, 아니면 이번 발행의 종류다(Interactive 갱신·Commit). undo는
// OnUndoApplied에서만 objects와 같은 순서의 되쓴 필드다(items는 비어 있다 — 객체마다 필드가
// 다르다). serial은 편집 진입점 호출 하나의 번호다(Registry마다 1부터 늘어난다 — EditObjects·
// EditField 호출마다, Interactive는 Begin부터 Commit·Cancel까지 같은 번호, ApplyUndo 호출마다):
// 관찰자가 Before·After·Cancelled를 짝짓고 콜백 안의 재진입 편집과 가른다(Transaction 기록 —
// Docs/Design/RocksStrata/15-Transactions.ko.md 15.4절, SP-RF7). companions는 형 hook이 알린 편집
// 동반 필드다(CN-D31 — objectIndex 순, 객체 안은 처음 알린 순, 편집 항목의 최상위 필드는 없다):
// 그 편집의 Before·After·Cancelled가 같은 목록이고(Interactive는 Begin부터 Commit·Cancel까지)
// OnUndoApplied는 비어 있다. 모든 view는 콜백 동안만 유효하다.
struct EditBatch {
    Span<const ObjectHandle> objects{};
    Span<const EditItem> items{};
    EditOrigin origin = EditOrigin::User;
    EditChangeKind kind = EditChangeKind::General;
    Span<const EditObjectResult> results{};
    Span<const UndoEvent> undo{};
    uint64 serial = 0;
    Span<const EditCompanion> companions{};
};

// 편집 관찰자다(UE OnObjectPropertyChanged 계열 — CN-D18). 소유 스레드에서 불린다. 콜백 안의 다른
// 편집(재진입)은 막지 않는다.
class EditObserver {
public:
    // 쓰기 전이다(Interactive는 Begin에서 한 번).
    virtual void OnBeforeEdit(const EditBatch& batch) noexcept = 0;
    // 쓰기 뒤다(객체별 결과 — Interactive는 갱신·Commit마다).
    virtual void OnAfterEdit(const EditBatch& batch) noexcept = 0;
    // Before 뒤 쓰기 없이 끝났다(BeforeEdit 실패·Interactive Cancel — Cancel이면 되돌린 뒤).
    virtual void OnEditCancelled(const EditBatch& batch) noexcept = 0;
    // undo·redo 적용 뒤다(ApplyUndo — origin Undo, batch.undo에 객체마다 되쓴 필드. 기본은 아무것도
    // 하지 않는다). undo에는 Before가 없으므로 그때 걸린 관찰자가 받는다. 인라인 기본
    // 구현이다(클래스를 export하지 않아 모듈 밖 파생 클래스 — 시험 — 가 기본 구현을 링크할 수
    // 있게).
    virtual void OnUndoApplied(const EditBatch& batch) noexcept {
        (void)batch;
    }

protected:
    ~EditObserver() = default;
};

// 타입이 아니라 편집기가 정하는 거부다(예: 레벨에 놓은 prefab의 Actor는 아직 고칠 수 없다). 타입의
// canEdit hook과 같은 자리에서 hook보다 먼저 묻고, 거부의 결과도 같다: EditObjects·EditField와
// InteractiveEdit의 시작은 Unsupported이고 CanEditTargets는 그 대상의 색인이다. 출처가
// Propagation이나 Undo인 편집에는 묻지 않는다. 사용자가 새로 고치는 것이 아니기 때문이다. 소유
// 스레드에서 불린다.
class EditGuard {
public:
    // object의 query 자리를 고쳐도 되는지다. 아무것도 바꾸지 않는다.
    virtual bool AllowsEdit(ObjectHandle object, const EditQuery& query) const noexcept = 0;

    // 쓴 값도 볼지다(AcceptsResult). 참이면 쓰기 전에 그 객체의 편집 필드를 떠 두므로 비용이 든다.
    // 막을 값을 담을 수 있는 필드에만 참을 돌려준다.
    virtual bool ChecksResult(ObjectHandle object, Span<const EditItem> items) const noexcept {
        (void)object;
        (void)items;
        return false;
    }

    // items를 쓴 뒤의 object를 받을지다. 객체는 살아 있고 새 값을 담고 있다. 거짓이면 그 객체의
    // 편집 필드와 동반 필드를 쓰기 전 값으로 되돌리고 결과는 쓰지 않음(NotWritten)과 Unsupported다.
    // Interactive 편집은 갱신마다 묻고, 거부하면 바로 앞 갱신의 값으로 돌아간다. 아무것도 바꾸지
    // 않는다.
    virtual bool AcceptsResult(ObjectHandle object, Span<const EditItem> items) const noexcept {
        (void)object;
        (void)items;
        return true;
    }

protected:
    ~EditGuard() = default;
};

// Registry 범위 관찰자 목록이다(ObjectRegistry::SetEditObservers로 건다 — 목록이 Registry보다 오래
// 살거나 먼저 떼어야 한다). 소유 스레드에서만 쓴다. 발행 중 추가는 이번 발행에 들어가지 않고 제거는
// 즉시다(CN-D7·CN-D18). After·Cancelled는 그 편집의 Before를 받았고 아직 등록된 관찰자에게만 간다.
//
// 사용 예(패키지 dirty 표시):
//   class DirtyMarker final : public EditObserver { ... };
//   EditObservers observers(allocator);
//   DirtyMarker dirty;
//   if (auto added = observers.Add(dirty); !added) { ... }
//   registry.SetEditObservers(&observers);
class ROCKS_OBJECTRUNTIME_API EditObservers {
public:
    explicit EditObservers(Allocator& allocator) noexcept;
    EditObservers(const EditObservers&) = delete;
    EditObservers& operator=(const EditObservers&) = delete;

    // observer를 더한다(이미 있으면 InvalidArgument, 할당 실패 OutOfMemory). observer는 Remove까지
    // 살아야 한다.
    Result<void> Add(EditObserver& observer) noexcept;

    // observer를 뗀다(없으면 아무것도 하지 않는다). 발행 중이면 그 뒤 콜백을 받지 않는다.
    void Remove(EditObserver& observer) noexcept;

    usize Count() const noexcept;

    // 문지기를 건다. 하나뿐이며 null이면 뗀다. guard는 뗄 때까지 살아야 한다.
    void SetGuard(const EditGuard* guard) noexcept {
        guard_ = guard;
    }

    const EditGuard* Guard() const noexcept {
        return guard_;
    }

private:
    friend struct EditDispatch;

    struct Entry {
        EditObserver* observer = nullptr;
        // 등록 일련번호다(Before를 받은 관찰자만 After를 받게 가른다).
        uint64 serial = 0;
    };

    Array<Entry> entries_;
    const EditGuard* guard_ = nullptr;
    uint64 nextSerial_ = 1;
    uint32 dispatching_ = 0;
    bool removed_ = false;
};

// 대상 색인이 없다는 표지다(CanEditTargets — 모두 받음).
inline constexpr uint32 NoTargetIndex = NumericLimits<uint32>::Max();

// 편집 결과다(EditObjects — 부분 실패는 여기서 알린다).
struct EditOutcome {
    // 쓰인 객체(Written)·일부 쓰인 객체(Partial)·쓰기 실패 객체(NotWritten + 오류)·같은 값으로 빠진
    // 객체 수다.
    uint32 written = 0;
    uint32 partial = 0;
    uint32 failed = 0;
    uint32 unchanged = 0;
    // 첫 쓰기 실패의 오류다(None이면 실패 없음).
    ErrorCode firstError = ErrorCode::None;
};

// 객체 하나의 쓰기 콜백이다(경로 쓰기·대입 묶음 게시·되돌리기 — 무엇이든). objectIndex는 요청
// objects의 색인이다(같은 값으로 빠진 객체가 있어도 EditDiffersFunction과 같은 색인 — Interactive는
// Begin 요청의 색인).
using EditWriteFunction = EditWrite (*)(void* user, ObjectHandle object,
                                        uint32 objectIndex) noexcept;
// 객체 하나가 편집으로 바뀌는지다(거짓이면 그 객체를 편집에서 뺀다 — UE도 값이 다른 객체만
// Pre·Post를 부른다). 판정할 수 없으면 참이다. objectIndex는 요청 objects의 색인이다.
using EditDiffersFunction = bool (*)(void* user, ObjectHandle object, uint32 objectIndex) noexcept;

// 다중 선택 편집 하나를 한다(Docs/Design/ChangeNotification.ko.md CN-D19 순서): (0) differs가
// 거짓인 객체를 뺀다(남은 객체가 없으면 아무것도 하지 않고 Success); (1) 객체·항목마다 CanEdit(요청
// origin으로 묻는다 — EditQuery::origin) —
// 하나라도 거짓이면 Unsupported(아무것도 하지 않음); (1b) 객체·항목마다 동반 필드 hook
// CollectEditCompanions(CN-D31) — 형의 최상위 필드가 아니면 InvalidArgument, hook 오류는 그 오류(둘
// 다 원인 Error 로그, 아무것도 하지 않음); (2) 관찰자 OnBeforeEdit → 객체·항목마다 BeforeEdit —
// 실패하면 이미 Before를 받은 객체에 AfterEdit(cancelled)·관찰자 OnEditCancelled를 보내고 그
// 오류(쓰지 않았다); (3) 객체마다 write — 실패는 그 객체만 건너뛴다; (4) 모든 객체·항목에
// AfterEdit(write·changed·result) → 관찰자 OnAfterEdit(객체별 결과). 성공한 BeforeEdit마다
// AfterEdit가 하나다. 오류(Failure): 빈 객체·항목·항목 경로, 접근(WrongThread·WrongContext),
// 종료 ShuttingDown, 묶음 게시·처리 구간 안이나 진행 중인 InteractiveEdit가 있으면 Busy, 타입
// 조회 오류(StaleHandle 등), CanEdit 거부 Unsupported, 동반 필드 오류, BeforeEdit의 오류. 그 밖은
// Success이고 부분 실패는 outcome이 알린다.
//
// 사용 예(대입 묶음을 도구 편집으로 — asset-set):
//   const EditItem items[] = {{labelPath, EditChangeKind::Committed}};
//   const ObjectHandle objects[] = {texture};
//   auto edited = EditObjects(registry, access, {objects, items, EditOrigin::Tool},
//                             &PublishAssignments, &state);
ROCKS_OBJECTRUNTIME_API Result<EditOutcome>
EditObjects(ObjectRegistry& registry, const ObjectAccessContext& access, const EditRequest& request,
            EditWriteFunction write, void* user, EditDiffersFunction differs = nullptr) noexcept;

// EditObjects의 (1)단계(타입 hook canEdit — UE CanEditChange)만 한다(Docs/Design/RocksStrata/
// 18-SelectionAndCommands/ 18.7절 — 명령 계층의 쓰기 전 검증). 아무것도 쓰지 않고 관찰자에게
// 알리지 않는다. 처음 거부한 대상의 objects 색인을 내고, 모두 받으면 NoTargetIndex다. origin은
// 질문 출처다(EditQuery::origin — Inspector 행 잠금은 User, 명령 검증은 그 명령의 출처). kind는
// 하려는 변경의 종류다. 쓴 뒤에만 아는 거부(EditGuard::AcceptsResult)는 묻지 않는다. 오류: 빈
// objects·path InvalidArgument, 타입 조회·Resolve 오류(StaleHandle·WrongThread 등).
//
// 사용 예:
//   auto refused = CanEditTargets(registry, access, selected, path.View());
//   if (refused && refused.Value() != NoTargetIndex) { /* NotEditable — selected[refused] */ }
ROCKS_OBJECTRUNTIME_API Result<uint32>
CanEditTargets(ObjectRegistry& registry, const ObjectAccessContext& access,
               Span<const ObjectHandle> objects, PropertyPath path,
               EditOrigin origin = EditOrigin::User,
               EditChangeKind kind = EditChangeKind::Committed) noexcept;

// 항목 하나(path)를 value로 쓰는 편집이다(PathWrite — setter 경유, CN-D14). 지금 값이 value와 같은
// 객체는 뺀다(EditValueDiffers — getter 필드는 getter 값과 메모리 값 둘 다). 오류·결과는
// EditObjects와 같다.
//
// 사용 예(Inspector가 선택한 액터들의 health를 바꾼다):
//   auto edited = EditField(registry, access, selected, healthPath, value,
//                           EditChangeKind::Committed, EditOrigin::User);
//   if (edited && edited.Value().failed != 0) { /* 일부 객체가 거부했다 */ }
ROCKS_OBJECTRUNTIME_API Result<EditOutcome>
EditField(ObjectRegistry& registry, const ObjectAccessContext& access,
          Span<const ObjectHandle> objects, PropertyPath path, const FieldValue& value,
          EditChangeKind kind, EditOrigin origin) noexcept;

// 드래그 같은 Interactive 편집이다(CN-D19·CN-D27): Begin이 (0)–(2)를 한 번 하고 객체마다 항목
// 최상위 필드와 그 객체의 동반 필드(CN-D31 — Begin에서 한 번 모은다)의 시작 값(메모리 값)을 둔다,
// Update가 kind Interactive로 BeforeEdit → (3)·(4), Commit이 Committed로 같은 갱신을 하고 끝낸다,
// Cancel은 시작 값을 setter 없이 되쓰고(Apply·통지) AfterEdit (cancelled)·OnEditCancelled다. 끝내지
// 않고 소멸하면 Cancel이다(실패는 오류 로그). Begin의 BeforeEdit는 열린 짝이다: 다음
// 갱신(Update·Commit)이 그 객체의 BeforeEdit를 생략하고 그 갱신의 AfterEdit가 닫는다, Cancel은 열린
// 짝을 닫고 닫힌 짝은 BeforeEdit를 다시 연다(성공한 항목에만 AfterEdit — 되쓰기는 결과와 무관).
// Begin 시작부터 Commit·Cancel 끝까지 그 Registry의 다른 편집은 hook·관찰자 안이어도 Busy다. 이동만
// 된다. access는 복사해 두고, Registry·request의 view는 끝날 때까지 살아야 한다.
//
// 사용 예(슬라이더 드래그):
//   auto edit = InteractiveEdit::Begin(registry, access, {selected, items, EditOrigin::User});
//   if (!edit) { return; }
//   (void)edit.Value().Update(&WriteSlider, &state);   // 드래그마다
//   auto done = edit.Value().Commit(&WriteSlider, &state);
class ROCKS_OBJECTRUNTIME_API InteractiveEdit {
public:
    InteractiveEdit() noexcept = default;
    InteractiveEdit(InteractiveEdit&& other) noexcept;
    InteractiveEdit& operator=(InteractiveEdit&& other) noexcept;
    InteractiveEdit(const InteractiveEdit&) = delete;
    InteractiveEdit& operator=(const InteractiveEdit&) = delete;
    ~InteractiveEdit();

    // 오류는 EditObjects의 (0)–(2)와 같고, 시작 값을 값 상자(CaptureUndoValue)로도 참조
    // 기록(CaptureUndoReferences)으로도 둘 수 없는 항목·동반 필드(예: weak 참조와 강한 참조를 함께
    // 담은 struct)는 Unsupported다. 편집할 객체가 없으면(모두 같은 값) InvalidArgument다.
    static Result<InteractiveEdit>
    Begin(ObjectRegistry& registry, const ObjectAccessContext& access, const EditRequest& request,
          EditDiffersFunction differs = nullptr, void* user = nullptr) noexcept;

    // 드래그 중의 값을 쓴다(kind Interactive). 끝난 편집이면 InvalidArgument. 같은 편집의 Update가
    // 부른 hook·관찰자 안에서 다시 부르면 Busy다. Commit·Cancel 안이면 이미 끝난 편집이라
    // InvalidArgument다(어느 쪽이든 그 안에서 이 객체를 부수면 안 된다). BeforeEdit가 실패한 객체는
    // 이번 갱신에서 쓰지 않는다(그 객체에 AfterEdit(cancelled)).
    Result<EditOutcome> Update(EditWriteFunction write, void* user) noexcept;

    // 마지막 값을 Committed로 쓰고 끝낸다.
    Result<EditOutcome> Commit(EditWriteFunction write, void* user) noexcept;

    // 시작 값으로 되돌리고 끝낸다(강한 참조 필드가 없으면 할당하지 않는다). Update 안에서 부르면
    // Busy, Commit·Cancel 안이면 끝난 편집이라 InvalidArgument다. 객체 하나의 되쓰기는
    // 원자다(ApplyUndo와 같은 되쓰기 — 모든 필드를 준비한 뒤 한 묶음 게시). 되쓰기에 실패한 객체는
    // 쓰인 채로 OnAfterEdit(Committed)로 알리고 첫 오류를 돌려준다. Discard된 객체는
    // 건너뛴다(cancelled — result StaleHandle·Destroyed). 강한 참조의 시작 대상은 이 편집이 살려
    // 두지 않는다: 끄는 동안 다른 대상으로 바꾼 사이 회수됐으면 그 객체는 되쓰기 실패다.
    Result<void> Cancel() noexcept;

    bool IsActive() const noexcept;

    // 진행 상태다(구현 전용 — 정의는 EditObjects.cpp).
    struct State;

private:
    explicit InteractiveEdit(State* state) noexcept;

    // Update·Commit의 갱신 하나다(kind Interactive·Committed).
    Result<EditOutcome> Step(EditChangeKind kind, EditWriteFunction write, void* user) noexcept;

    // 진행 중이면 Cancel하고 상태를 놓는다(소멸자·이동 대입).
    void Reset() noexcept;

    State* state_ = nullptr;
};

// 객체의 path 값이 value와 다른지다(편집의 같은 값 판정 — EditField·클래스 기본값 되돌리기,
// Docs/Design/ChangeNotification.ko.md CN-D19 (0)): 경로 읽기 값(getter 필드면 getter 값)과
// SameFieldValue로 비교하고, 최상위 필드에 getter가 있으면 메모리 값도 같아야 같다(CN-D25 —
// setter의 같은 값과 같은 기준). 읽기 실패는 다름이다(판정할 수 없으면 쓴다).
ROCKS_OBJECTRUNTIME_API bool EditValueDiffers(ObjectRegistry& registry,
                                              const ObjectAccessContext& access,
                                              ObjectHandle object, PropertyPath path,
                                              const FieldValue& value) noexcept;

namespace detail {

struct ReferenceStageOps;
struct StructElementOps;
struct UndoReferenceAccess;

} // namespace detail

// 강한 참조 최상위 필드의 모양이다(CaptureUndoReferences가 받는 것).
enum class UndoReferenceShape : uint8 {
    // 비어 있다.
    None,
    // ObjectRef<T> — handle 하나.
    Single,
    // ObjectRefArray<T> — 원소 순서의 handle 목록(null 포함).
    Array,
    // ObjectRefMap<K, T> — 항목 순서의 키·handle 사본.
    Map,
    // StructRefArray<S> — 원소 순서의 struct 사본(값 멤버와 handle — 17.11절 ST4c3a2).
    StructArray,
    // 강한 참조를 담은 struct 값 하나 — 멤버마다의 사본(값 멤버와 handle — 17.11절 ST4c3a3).
    Struct
};

// 강한 참조 필드 하나의 undo 기록이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절
// ST4c3a — 값 상자 DetachedValue는 강한 참조를 담지 못한다, NotCopyable). handle 내용만 담고
// 참조를 소유하지 않는다: GC root도 간선도 아니어서 기록 뒤 대상이 죽으면 적용이 그 객체의
// 실패로 알린다(조용히 null로 바꾸지 않는다). 지금 내용에 그대로 남는 대상(단일 참조가 지금 값과
// 같음·컨테이너에 남는 원소)은 재확인하지 않으므로 죽어 있어도 실패가 아니다. ApplyUndo가 객체
// 내용과 맞바꾸므로 적용 뒤에는 적용 전 내용을 담는다(같은 기록을 다시 적용하면 redo). 필드
// 스키마의 lease를 쥐어 Map 사본의 해제 함수가 사는 타입 등록을 지킨다. 복사·이동 금지(UndoTarget이
// 주소를 쥔다), 소유 스레드 전용이다. Registry보다 먼저 비우거나 부순다(Map 사본은 Registry
// allocator에 있다).
//
// 사용 예:
//   UndoReferenceValue record(registry.ObjectAllocator());
//   if (auto captured = CaptureUndoReferences(registry, access, holder, targetsField, record);
//       !captured) { ... }
class ROCKS_OBJECTRUNTIME_API UndoReferenceValue {
public:
    explicit UndoReferenceValue(Allocator& allocator) noexcept
        : allocator_(&allocator), elements_(allocator), blocks_(allocator) {
    }

    ~UndoReferenceValue() {
        Reset();
    }

    UndoReferenceValue(const UndoReferenceValue&) = delete;
    UndoReferenceValue& operator=(const UndoReferenceValue&) = delete;
    UndoReferenceValue(UndoReferenceValue&&) = delete;
    UndoReferenceValue& operator=(UndoReferenceValue&&) = delete;

    bool IsEmpty() const noexcept {
        return shape_ == UndoReferenceShape::None;
    }

    UndoReferenceShape Shape() const noexcept {
        return shape_;
    }

    // 담은 필드의 ID다(빈 기록은 0 Guid).
    Guid FieldId() const noexcept {
        return field_;
    }

    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    // 담은 handle이다(Single은 하나, Array는 원소 순서 — Map·StructArray·Struct는 빈 view: handle이
    // 키나 다른 멤버와 함께 담겨 있고 값 목록을 따로 두지 않는다. AppendHandles를 쓴다).
    Span<const ObjectHandle> Handles() const noexcept {
        if (shape_ == UndoReferenceShape::Single) {
            return Span<const ObjectHandle>(&single_, 1);
        }

        return shape_ == UndoReferenceShape::Array ? elements_.View() : Span<const ObjectHandle>();
    }

    // 담은 handle을 모양과 관계없이 out 끝에 붙인다(Map은 항목 순서의 값, StructArray·Struct는
    // 원소·멤버 순서 — null 포함, 빈 기록은 무동작). 기록부가 반대쪽 handle을 고정할 때
    // 쓴다(17.11절 ST4c3b). 오류: 할당 실패(그때 out 끝에 일부가 붙어 있을 수 있다).
    //
    // 사용 예:
    //   Array<ObjectHandle> handles(allocator);
    //   if (auto appended = record.AppendHandles(handles); !appended) { ... }
    Result<void> AppendHandles(Array<ObjectHandle>& out) const noexcept;

    // 담은 non-null handle마다 replace(user, handle)가 돌려준 handle로 바꾸고 바뀐 수를 낸다(Map은
    // 키를 두고 값만 — 순서·길이는 그대로, null을 돌려주면 끊기). 강제 참조 끊기(17.11절 ST4c3c)와
    // 참조 교체(ScriptRuntime 30장 32.32절 — ReplaceReferences)가 쓴다: 기록을 찍은 뒤 바꿀
    // handle만 바꾼 기록을 ApplyUndo로 적용하면 객체는 바뀐 내용이 되고 기록은 바뀌기 전 내용을
    // 담는다. 빈 기록은 0이다.
    //
    // 사용 예(doomed를 끊는다):
    //   const usize cut = record.ReplaceTargets(
    //       +[](void* user, ObjectHandle handle) noexcept {
    //           return handle == *static_cast<const ObjectHandle*>(user) ? ObjectHandle{} : handle;
    //       },
    //       &doomed);
    usize ReplaceTargets(ObjectHandle (*replace)(void* user, ObjectHandle handle) noexcept,
                         void* user) noexcept;

    // 내용과 lease를 반환한다(빈 기록은 무동작 — Map 사본의 해제 콜백이 이 안에서 돈다).
    void Reset() noexcept;

private:
    friend struct detail::UndoReferenceAccess;

    Allocator* allocator_;
    UndoReferenceShape shape_ = UndoReferenceShape::None;
    Guid field_{};
    TypeLease lease_;
    ObjectHandle single_{};
    // Array 원소(이 기록의 allocator)다.
    Array<ObjectHandle> elements_;
    // Map 사본(OrderedMap<K, ObjectHandle> — 컨테이너 allocator)과 그 형식의 연산 표다.
    void* clone_ = nullptr;
    // 기록한 컨테이너의 allocator다(적용할 컨테이너와 다르면 사본을 게시할 수 없다).
    Allocator* containerAllocator_ = nullptr;
    const detail::ReferenceStageOps* ops_ = nullptr;
    // StructArray 원소 블록(containerAllocator_로 할당)과 그 연산 표·원소 struct 등록이다. Struct는
    // 사본 하나를 여기에 두고 struct 등록은 lease_의 필드에서 읽는다(element_·elementType_은 빈
    // 값).
    Array<void*> blocks_;
    const detail::StructElementOps* element_ = nullptr;
    TypeLease elementType_;
};

// undo 기록 하나다(객체 하나 — Docs/Design/ChangeNotification.ko.md CN-D28). fields는 최상위
// FieldId 목록(한 대상 안에서 서로 달라야 한다), values는 fields와 같은 순서·길이의 상자
// 주소(CaptureUndoValue로 분리한 기록 값 — 상자는 이동할 수 없으므로 기록이 필드를 늘려도 주소는
// 그대로다)다. ApplyUndo가 객체 값과 상자를 맞바꾸므로 적용 뒤 상자는 적용 전 객체 값을 담는다 —
// 같은 기록을 다시 적용하면 redo다. 빈 상자(기록 실패분)는 그 대상의 실패(준비 오류)다.
// referenceFields·references는 강한 참조 필드의 기록(CaptureUndoReferences — 같은 규칙, fields와
// 겹치지 않는다)이다. 두 목록 중 하나는 비어 있지 않아야 한다.
struct UndoTarget {
    ObjectHandle object{};
    Span<const Guid> fields{};
    Span<DetachedValue* const> values{};
    Span<const Guid> referenceFields{};
    Span<UndoReferenceValue* const> references{};
};

// 객체의 최상위 필드 field의 메모리 값(getter를 거치지 않는다)을 out에 분리한다(undo 기록 —
// CN-D28, Interactive 시작 값과 같은 기능). out의 allocator는 registry.ObjectAllocator()여야 한다
// (적용의 교환이 값을 그 allocator째 객체로 옮긴다 — 객체 필드 값은 Registry가 주입한 그
// allocator로 만든다). out은 되쓰기 상자가 된다(ApplyUndo의 붙이기 전용 — 대입 묶음 같은 다른
// 붙이기에 넘기지 않는다). 편집 진입점이 아니라 읽기라 진행 중 Interactive·편집 hook·관찰자
// 안에서도 된다. 오류: out이 비어 있지 않거나(앞 기록 — 그대로 둔다) allocator가 다르면
// InvalidArgument, 접근 (WrongThread·WrongContext), StaleHandle·Destroyed, 타입에 없는 필드(경로
// 실행기의 오류), 강한 참조를 담은 필드 Unsupported, 할당 실패 OutOfMemory. 실패하면 out은 빈
// 상자다.
//
// 사용 예(Transaction 관찰자가 편집 전 값을 기록한다):
//   void OnBeforeEdit(const EditBatch& batch) noexcept override {
//       DetachedValue box(registry.ObjectAllocator());
//       if (auto captured = CaptureUndoValue(registry, access, object, field, box); !captured) {
//           Log::Error(...);   // 기록할 수 없는 편집 — 조용히 넘기지 않는다
//       }
//   }
ROCKS_OBJECTRUNTIME_API Result<void> CaptureUndoValue(ObjectRegistry& registry,
                                                      const ObjectAccessContext& access,
                                                      ObjectHandle object, Guid field,
                                                      DetachedValue& out) noexcept;

// 객체의 강한 참조 최상위 필드 field의 지금 내용을 out에 기록한다(undo 참조 기록 —
// Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3a). 받는 모양은
// ObjectRef·ObjectRefArray·ObjectRefMap·StructRefArray 필드와 강한 참조를 담은 struct 필드다
// (UndoReferenceShape — StructRefArray와 struct는 값 멤버도 함께 담는다. NATIVE 멤버는 담지
// 않으므로 되살린 배열 원소에서는 기본값이고, struct 필드에서는 적용해도 객체의 지금 값이 남는다).
// 읽기라 진행 중 Interactive·편집 hook·관찰자 안에서도 된다. out의 allocator는
// registry.ObjectAllocator()여야 한다. 오류: out이 비어 있지 않거나 allocator가 다르면
// InvalidArgument, 접근(WrongThread· WrongContext), StaleHandle·Destroyed, 타입에 없는 필드
// NotFound, 다른 모양(값 필드· 정적 배열·복사할 수 없는 멤버나 weak 참조나 Registry 컨테이너를 담은
// struct와 StructRefArray 원소·객체 밖 필드) Unsupported, 할당 실패 OutOfMemory. 실패하면 out은 빈
// 기록이다.
//
// 사용 예(값 상자가 강한 참조라 거부되면 참조 기록으로):
//   auto captured = CaptureUndoValue(registry, access, object, field, box);
//   if (!captured && captured.Error() == ErrorCode::Unsupported) {
//       captured = CaptureUndoReferences(registry, access, object, field, record);
//   }
ROCKS_OBJECTRUNTIME_API Result<void> CaptureUndoReferences(ObjectRegistry& registry,
                                                           const ObjectAccessContext& access,
                                                           ObjectHandle object, Guid field,
                                                           UndoReferenceValue& out) noexcept;

// 값 기록 상자 box를 object의 지금 형(새 revision)에서 같은 FieldId 필드에 다시 묶는다
// (Docs/Design/ChangeNotification.ko.md CN-D32 — Sparks reload 뒤 기록부가 옛 revision에서 잡은
// 기록을 새 객체·새 revision에 잇는다, Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절). 모양
// 대조(종류·값·원소·키 형식·원소 상한)에 더해, 그 필드를 지금 분리하면 상자가 쥘 값 형
// 레코드(값 연산 표·경로 진입 함수·enum·키 enum·struct)가 box가 쥔 것과 같아야 한다 — 같은
// TypeId라도 새 revision struct·enum은 배치가 다를 수 있으므로 묶지 않는다. 값 연산 표와 진입
// 함수는 다른 모듈이 만든 것이면 C++ 형식 이름·크기·정렬로 견준다(CN-D32 "모듈 사이의 같은 형식").
// 확인을 위해 지금 값을 한 번 분리한다(편집 동작용 — 값 크기에 비례). 묶으면 box는 새 필드
// 스키마·유효 플래그와 그 형의 lease를 쥐고 옛 revision lease를 놓는다. 값은 바꾸지 않고 객체에도
// 쓰지 않는다. 이미 지금 필드에 묶였으면 무동작 성공이다.
//
// 오류: 빈 상자 InvalidArgument, 접근(WrongThread·WrongContext)·object 조회(StaleHandle·Destroyed),
// 지금 형에 그 필드가 없음 NotFound, 모양이나 값 형 레코드가 다름 TypeMismatch,
// 분리(CaptureUndoValue) 의 오류. 실패하면 box는 그대로다.
//
// 사용 예(reload 뒤 새 객체에 기록을 잇는다 — 버릴 필드는 호출자가 센다):
//   if (auto rebound = RebindUndoValue(registry, access, fresh, box); !rebound) {
//       if (rebound.Error() == ErrorCode::NotFound ||
//           rebound.Error() == ErrorCode::TypeMismatch) { ... 그 필드 기록을 버린다 ... }
//   }
ROCKS_OBJECTRUNTIME_API Result<void> RebindUndoValue(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle object,
                                                     DetachedValue& box) noexcept;

// 참조 기록 record를 object의 지금 형에서 같은 FieldId 필드에 다시 묶는다(CN-D32). 같은
// 모양(Single·Array·Map)이어야 하고, Map이면 지금 필드의 컨테이너 형식·키 enum의 등록·컨테이너
// allocator도 같아야 한다(확인을 위해 지금 Map을 한 번 사본으로 읽는다). 묶으면 record는 그 형의
// lease를 쥐고 옛 revision lease를 놓는다. handle은 바꾸지 않는다
// (UndoReferenceValue::ReplaceTargets). 이미 지금 revision이면 무동작 성공이다.
//
// 오류: 빈 기록 InvalidArgument, 접근·object 조회 오류, 필드가 없음 NotFound, 모양·Map 형이 다름
// TypeMismatch, Map 사본 읽기(CaptureUndoReferences)의 오류. 실패하면 record는 그대로다.
//
// 사용 예:
//   if (auto rebound = RebindUndoReferences(registry, access, fresh, record); !rebound) { ... }
ROCKS_OBJECTRUNTIME_API Result<void> RebindUndoReferences(ObjectRegistry& registry,
                                                          const ObjectAccessContext& access,
                                                          ObjectHandle object,
                                                          UndoReferenceValue& record) noexcept;

// 값 기록 상자 box 안의 weak 참조(최상위·배열 원소·Map 값·struct 멤버·InstancedStruct 내용 —
// ReplaceReferences의 weak 순회와 같은 자리)마다 replace(user, handle)가 돌려준 handle로 바꾸고
// 바꾼 수를 돌려준다(CN-D32 — reload 뒤 기록 안의 옛 객체 weak를 새 객체로, 끝난 객체는 null로).
// replace가 같은 handle을 돌려주면 그대로 둔다. null weak는 보지 않는다. 상자의 형은 그대로다. 빈
// 상자·weak를 담을 수 없는 필드는 0이다.
//
// 오류: replace가 null InvalidArgument, 경로 연산의 오류(새 handle이 그 자리의 기대 타입이 아니면
// TypeMismatch, 살아 있지 않으면 그 오류) — 그때 앞서 바꾼 자리는 바뀐 채 남는다(호출자가 기록을
// 버린다).
//
// 사용 예:
//   auto replaced = ReplaceUndoValueHandles(
//       registry, access, box,
//       +[](void* user, ObjectHandle handle) noexcept {
//           return static_cast<const RemapTable*>(user)->Map(handle);
//       },
//       &table);
ROCKS_OBJECTRUNTIME_API Result<usize> ReplaceUndoValueHandles(
    ObjectRegistry& registry, const ObjectAccessContext& access, DetachedValue& box,
    ObjectHandle (*replace)(void* user, ObjectHandle handle) noexcept, void* user) noexcept;

// 강한 참조자 찾기의 필드 하나다(CollectStrongReferrers의 결과). field·shape는 대상을 가리키는
// 최상위 참조 필드와 그 모양이고, edgeCount는 그 필드 안에서 대상 집합을 가리키는 handle 수다.
// shape가 None이면 field는 0 Guid이고 edgeCount는 그 owner의 Trace 간선 중 최상위 참조 필드로
// 설명되지 않은 수다(정적 배열·기록할 수 없는 struct와 StructRefArray·수동 Trace 간선).
// required는 필드(StructArray·Struct면 대상을 가리키는 멤버도)가 Required(값·원소마다 non-null —
// 저장이 null을 거부한다)인지다.
struct StrongReferenceField {
    ObjectHandle owner{};
    Guid field{};
    UndoReferenceShape shape = UndoReferenceShape::None;
    uint32 edgeCount = 0;
    bool required = false;
};

// targets를 강한 간선으로 가리키는 owner의 참조 필드를 out 끝에 붙인다(Docs/Design/RocksStrata/
// 17-StructuralChanges.ko.md 17.11절 ST4c3c — 삭제 전 참조 끊기의 찾기 단계, UE
// FReferenceFinder로 속성까지 찾는 것에 대응). ObjectRegistry::FindStrongReferrers의 owner마다
// 스키마 순서로 최상위 참조 필드(CaptureUndoReferences가 받는 모양 — StructRefArray 포함 —
// CaptureUndoReferences와
// 같은 읽기)를 읽어 대상 handle이 든 필드마다 항목 하나를 내고, 필드로 설명되지 않은 간선이
// 남으면 그 수로 모양 None 항목 하나를 더 낸다(owner 순서는 슬롯 순서). 읽기라 진행 중
// Interactive·편집 hook 안에서도 된다. 대상 자신의 참조도 결과에 든다(거르기는 호출자 몫).
//
// 오류: FindStrongReferrers의 오류, 필드 읽기 오류, 할당 실패. 실패하면 out은 호출 전 길이로
// 돌아간다. 계약 위반(필드가 Trace보다 많은 대상 간선을 담음 — 생성 Trace 불일치)은 Fatal이다.
//
// 사용 예:
//   Array<StrongReferenceField> found(allocator);
//   const ObjectHandle doomed[] = {actor};
//   if (auto collected = CollectStrongReferrers(registry, access, doomed, found); !collected) {
//       return collected;
//   }
//   for (const StrongReferenceField& entry : found) {
//       if (entry.shape == UndoReferenceShape::None) { ... 끊을 수 없다 — Unsupported ... }
//   }
ROCKS_OBJECTRUNTIME_API Result<void>
CollectStrongReferrers(ObjectRegistry& registry, const ObjectAccessContext& access,
                       Span<const ObjectHandle> targets, Array<StrongReferenceField>& out) noexcept;

// 참조 교체 한 쌍이다(ReplaceReferences — from을 가리키던 참조를 to로 바꾼다).
struct ObjectReplacement {
    ObjectHandle from{};
    ObjectHandle to{};
};

// ReplaceReferences의 결과다. owners·fields·handles는 쓴 owner·필드 수와 바꾼 handle 수(강한·weak
// 합), weakHandles는 그중 weak 수, externalFields는 바꾸지 않은 객체 밖 강한 참조 필드 항목 수(host
// 교체 몫 — Sparks는 VM), unreverted는 실패 뒤 되돌리지 못한 owner 수다.
struct ReferenceReplaceOutcome {
    uint32 owners = 0;
    uint32 fields = 0;
    uint32 handles = 0;
    uint32 weakHandles = 0;
    uint32 externalFields = 0;
    uint32 unreverted = 0;
};

// 참조 교체가 owner의 field를 바꿀지 고르는 콜백이다(거짓이면 그 필드를 두고 지나간다).
using ReferenceFieldFilter = bool (*)(void* user, ObjectHandle owner, Guid field) noexcept;

// 쓸 값을 준비한 최상위 필드 하나다(CollectWeakEdits). box는 객체의 값을 떼어 고친 것이고
// ApplyUndo가 객체 값과 맞바꾼다. count는 상자에서 고친 자리 수다.
struct FieldValueEdit {
    ObjectHandle owner{};
    Guid field{};
    UniquePtr<DetachedValue> box;
    uint32 count = 0;
};

// table(from 오름차순, from이 겹치지 않음)의 from을 가리키는 weak 참조를 살아 있는 모든 객체에서
// 찾아, 그 최상위 필드의 값을 떼어 to로 바꾼 상자를 out 뒤에 더한다(객체 슬롯 차례, 객체마다
// 연속). 객체에는 쓰지 않는다. 쓰기는 ApplyUndo로 한다. from 객체 자신, filter가 거른 필드, 이벤트
// 필드, 객체 밖 필드는 보지 않는다. ReplaceReferences가 이 함수를 쓴다. 쓰면서 기록도 해야 하는
// 편집기가 따로 부른다.
//
// 떼어 낼 수 없는 필드(강한 참조를 함께 담은 struct)가 from을 가리키면 Warning을 남기고
// unsupported를 참으로 둔다(거짓으로 만들지는 않는다).
//
// 사용 예:
//   Array<FieldValueEdit> edits(allocator);
//   bool unsupported = false;
//   auto collected = CollectWeakEdits(registry, access, table, nullptr, nullptr, edits,
//                                     unsupported);
//
// 오류: 객체 모으기, 타입 조회, 값 떼기, 경로 연산의 오류(to가 그 자리의 형이 아니면
// TypeMismatch), 할당 실패. 실패하면 out은 부르기 전 길이다.
ROCKS_OBJECTRUNTIME_API Result<void>
CollectWeakEdits(ObjectRegistry& registry, const ObjectAccessContext& access,
                 Span<const ObjectReplacement> table, ReferenceFieldFilter filter, void* user,
                 Array<FieldValueEdit>& out, bool& unsupported) noexcept;

// replacements의 from을 강한 참조로 가리키는 살아 있는 객체의 최상위 참조 필드(ObjectRef·
// ObjectRefArray·ObjectRefMap 값)와 weak 참조(WeakObjectRef — 최상위·배열 원소·Map 값·struct 멤버,
// 32.36절 c2c)를 to로 바꾼다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.32절 c2-D4 — 클래스
// 재생성의 참조 교체, UE FArchiveReplaceObjectRef·FindAndReplaceReferences 대응). 강한 참조는
// CollectStrongReferrers로 찾고, weak는 GC 간선이 아니므로 살아 있는 객체를 모두
// 돌며(ObjectRegistry::CollectObjects) weak를 담을 수 있는 최상위 필드를 값
// 상자(CaptureUndoValue)로 분리해 경로 연산으로 찾아 바꾼다(비용은 살아 있는 객체 수에 비례 — 편집
// 동작용). from 집합 자신인 owner(곧 사라진다)와 filter(nullptr이면 모두 받는다)가 거른 필드는
// 두고, 객체 밖 강한 참조 필드는 바꾸지 않고 outcome.externalFields로 센다(host 교체 몫 — 객체 밖
// 필드의 weak는 보지 않는다). owner마다 강한 참조 기록(ReplaceTargets로 바꾼 것)과 weak 값 기록을
// 한 대상으로 묶어 ApplyUndo 한 번으로 강제 되쓴다(ReadOnly·Required 포함 — 필드 통지와 관찰자
// OnUndoApplied(origin Undo)가 나간다, c2-D5). 그동안 from·to 객체를 고정한다.
//
// 오류: 빈 replacements·null handle·from 중복·from = to·to가 from 집합에 있음 InvalidArgument,
// 필드로 설명되지 않은 강한 간선(struct 멤버·정적 배열·수동 Trace — 모양 None)이나
// 기록할 수 없는 필드(강한 참조를 담은 struct) 안의 weak가 from을 가리키면 Unsupported(owner를
// Warning 로그로 남기고 아무것도 쓰지 않는다), weak 자리의 기대 타입이 아닌 to는
// TypeMismatch(아무것도 쓰지 않는다), CollectStrongReferrers·CollectObjects(생성 트랜잭션 진행 중
// Busy)·CaptureUndoReferences·CaptureUndoValue·경로 연산·ApplyUndo의 오류(쓰기 전 실패는 아무것도
// 쓰지 않는다). 대상별 쓰기
// 실패(예: to가 그 필드의 기대 타입이 아님 — TypeMismatch)는 쓴 owner를 같은 기록으로 되돌리고 첫
// 오류다(되돌리지 못한 owner는 Error 로그와 outcome.unreverted). outcome은 호출마다 처음부터
// 채운다(실패면 unreverted만 — 나머지는 0).
//
// 사용 예(옛 Actor·component를 새것으로):
//   const ObjectReplacement pairs[] = {{oldActor, newActor}, {oldRoot, newRoot}};
//   ReferenceReplaceOutcome outcome;
//   if (auto replaced = ReplaceReferences(registry, access, pairs, nullptr, nullptr, outcome);
//       !replaced) {
//       return replaced;
//   }
ROCKS_OBJECTRUNTIME_API Result<void> ReplaceReferences(ObjectRegistry& registry,
                                                       const ObjectAccessContext& access,
                                                       Span<const ObjectReplacement> replacements,
                                                       ReferenceFieldFilter filter, void* user,
                                                       ReferenceReplaceOutcome& outcome) noexcept;

// undo·redo를 적용한다(CN-D19 undo·CN-D28 — UE FTransaction::Apply): 한 통지 묶음 안에서 (1) 대상
// 순서대로 객체마다 원자 교환(모든 필드를 setter 없이 준비 — ReadOnly 허용·검증 hook 없음 — 한 뒤
// 묶음 게시 하나에서 맞바꾼다, CanEdit·BeforeEdit도 없다. 참조 필드는 간선 변경과 새 대상
// 재확인을 같은 묶음에 선언한다 — 새 대상이 죽었거나 기대 타입이 아니면 그 대상 전체가 준비
// 실패다), (2) 교환된 대상의 필드마다(값 필드 뒤 참조 필드) Apply, (3) 교환된 대상마다
// AfterUndo(UndoEvent — previous는 교환 뒤 상자), (4) 관찰자 OnUndoApplied(origin Undo), (5) 묶음이
// 닫힐 때 필드 통지(묶음을 열 수 없으면 원인 로그를 남기고 Apply 직후에 나간다). 적용 동안
// registry.IsApplyingUndo()가 참이다. 오류(Failure — 아무것도 쓰지 않는다): 빈 targets·필드가 없는
// 대상·길이 다름·한 대상 안의 같은 필드(값·참조 목록을 합쳐)·같은 객체가 두 대상 InvalidArgument,
// 접근(WrongThread·WrongContext), 종료 ShuttingDown, 처리·묶음 게시 구간·진행 중 Interactive·적용
// 중인 다른 ApplyUndo Busy, 할당 실패 OutOfMemory. 그 밖은 Success이고 대상별 실패 (준비 실패 —
// Discard된 객체 StaleHandle·Destroyed, reload 뒤 TypeMismatch 등)는 그 대상을 쓰지 않고 (상자는
// 기록 값 그대로) outcome이 알린다(written·failed·firstError — partial은 없다).
//
// 사용 예(Transaction의 undo — 같은 기록을 다시 넘기면 redo):
//   auto applied = ApplyUndo(registry, access, record.Targets());
//   if (applied && applied.Value().failed != 0) { /* 일부 객체가 되돌려지지 않았다 */ }
//
// results(선택 — 비었거나 targets와 같은 길이, 다르면 InvalidArgument)는 대상마다 결과다(쓴 대상
// None, 준비 실패는 그 오류 — 관찰자 없이 어느 대상이 쓰였는지 알아야 하는 호출자용, 30장 32.32절
// c2-D3). Failure면 건드리지 않는다.
ROCKS_OBJECTRUNTIME_API Result<EditOutcome> ApplyUndo(ObjectRegistry& registry,
                                                      const ObjectAccessContext& access,
                                                      Span<const UndoTarget> targets,
                                                      Span<ErrorCode> results = {}) noexcept;

// 분리한 값(CaptureUndoValue·CaptureUndoReferences — 다른 객체에서 잡은 것도 된다)을
// target.object에 쓴다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.52절 c5b-D4 — 재생성이 옛
// 객체의 엔진 필드를 새 객체로 옮긴다, UE CopyPropertiesForUnrelatedObjects의 되읽기 대응).
// 준비·원자 교환은 ApplyUndo와 같고(ReadOnly 허용·검증 hook 없음, 참조 필드는 간선 변경과 새 대상
// 재확인을 같은 묶음에) 교환 뒤 필드마다 Apply만 부른다 — undo가 아니므로 필드
// 통지·AfterUndo·관찰자 OnUndoApplied는 없고 IsApplyingUndo도 켜지 않는다. 다른 타입 객체에서 잡은
// 값 상자(새 revision 타입 — 타입마다 필드 레코드가 따로다)는 target.object 타입의 같은
// FieldId·같은 모양(종류·값·원소·키 형식·원소 상한) 필드에 다시 묶는다(C++ 형식은 붙이기가 대조한다
// — 다르면 TypeMismatch). 성공하면 상자·참조 기록은 바꾸기 전 객체 값을 담는다(호출자가 버린다).
//
// 쓰기는 대상 타입의 적용 hook(편집 효과 — Apply)을 부른다(대상이 아직 등록 전이어도 — 재생성).
//
// 오류(아무것도 쓰지 않는다 — 다시 묶은 상자도 처음 필드로 되돌린다): 필드가 없음·길이 다름·같은
// 필드·빈 상자 InvalidArgument, 대상 타입에 없는 값 필드 NotFound, 모양이 다른 값 필드
// TypeMismatch, 접근 (WrongThread·WrongContext), 종료 ShuttingDown, 처리·묶음 게시 구간·진행 중
// Interactive·적용 중인 ApplyUndo Busy, 할당 실패 OutOfMemory, 준비 실패(죽은 객체
// StaleHandle·Destroyed, 상자의 필드가 대상 필드와 다름 TypeMismatch, 참조 기록의 새 대상이
// 죽었거나 기대 타입이 아님 등)는 그 오류다.
//
// 사용 예(옛 객체 old의 tags를 새 객체 fresh로 옮긴다):
//   DetachedValue box(registry.ObjectAllocator());
//   if (auto captured = CaptureUndoValue(registry, access, old, tagsField, box); !captured) {...}
//   DetachedValue* const boxes[] = {&box};
//   const UndoTarget target{fresh, Span<const Guid>(&tagsField, 1), boxes, {}, {}};
//   if (auto assigned = AssignDetachedValues(registry, access, target); !assigned) {...}
ROCKS_OBJECTRUNTIME_API Result<void> AssignDetachedValues(ObjectRegistry& registry,
                                                          const ObjectAccessContext& access,
                                                          const UndoTarget& target) noexcept;

} // namespace rocks

#endif
