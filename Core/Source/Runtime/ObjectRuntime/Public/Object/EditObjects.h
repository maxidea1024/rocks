#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Object/DetachedPath.h>
#include <Object/EditChange.h>
#include <Object/ObjectAccessContext.h>
#include <Object/PropertyPath.h>

// 편집 쓰기 진입점과 편집 관찰자다(Docs/Design/ChangeNotification.ko.md CN-D17–CN-D19·CN-D27 —
// CN3a). 에디터 데이터 빌드(ROCKS_WITH_EDITOR_DATA — CN-D26)만 있다: Inspector·도구의 편집이 타입
// hook(BeforeEdit·AfterEdit·CanEdit)과 Registry 범위 관찰자(Transaction 기록·dirty 표시·override
// 기록)를 UE 다중 선택 순서로 지난다.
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
// OnAfterEdit에서만 objects와 같은 순서다. kind는 General이면 항목마다의 종류이고, 아니면 이번
// 발행의 종류다(Interactive 갱신·Commit). 모든 view는 콜백 동안만 유효하다.
struct EditBatch {
    Span<const ObjectHandle> objects{};
    Span<const EditItem> items{};
    EditOrigin origin = EditOrigin::User;
    EditChangeKind kind = EditChangeKind::General;
    Span<const EditObjectResult> results{};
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
    // undo·redo 적용 뒤다(CN3b가 부른다 — 기본은 아무것도 하지 않는다).
    virtual void OnUndoApplied(const EditBatch& batch) noexcept;

protected:
    ~EditObserver() = default;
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

private:
    friend struct EditDispatch;

    struct Entry {
        EditObserver* observer = nullptr;
        // 등록 일련번호다(Before를 받은 관찰자만 After를 받게 가른다).
        uint64 serial = 0;
    };

    Array<Entry> entries_;
    uint64 nextSerial_ = 1;
    uint32 dispatching_ = 0;
    bool removed_ = false;
};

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

// 객체 하나의 쓰기 콜백이다(경로 쓰기·대입 묶음 게시·되돌리기 — 무엇이든).
using EditWriteFunction = EditWrite (*)(void* user, ObjectHandle object,
                                        uint32 objectIndex) noexcept;
// 객체 하나가 편집으로 바뀌는지다(거짓이면 그 객체를 편집에서 뺀다 — UE도 값이 다른 객체만
// Pre·Post를 부른다). 판정할 수 없으면 참이다.
using EditDiffersFunction = bool (*)(void* user, ObjectHandle object, uint32 objectIndex) noexcept;

// 다중 선택 편집 하나를 한다(Docs/Design/ChangeNotification.ko.md CN-D19 순서): (0) differs가
// 거짓인 객체를 뺀다(남은 객체가 없으면 아무것도 하지 않고 Success); (1) 객체·항목마다 CanEdit —
// 하나라도 거짓이면 Unsupported(아무것도 하지 않음); (2) 관찰자 OnBeforeEdit → 객체·항목마다
// BeforeEdit — 실패하면 이미 Before를 받은 객체에 AfterEdit(cancelled)·관찰자 OnEditCancelled를
// 보내고 그 오류(쓰지 않았다); (3) 객체마다 write — 실패는 그 객체만 건너뛴다; (4) 모든 객체·항목에
// AfterEdit(write·changed·result) → 관찰자 OnAfterEdit(객체별 결과). 성공한 BeforeEdit마다
// AfterEdit가 하나다. 오류(Failure): 빈 객체·항목·항목 경로, 접근(WrongThread·WrongContext),
// 종료 ShuttingDown, 묶음 게시·처리 구간 안이나 진행 중인 InteractiveEdit가 있으면 Busy, 타입
// 조회 오류(StaleHandle 등), CanEdit 거부 Unsupported, BeforeEdit의 오류. 그 밖은 Success이고
// 부분 실패는 outcome이 알린다.
//
// 사용 예(대입 묶음을 도구 편집으로 — asset-set):
//   const EditItem items[] = {{labelPath, EditChangeKind::Committed}};
//   const ObjectHandle objects[] = {texture};
//   auto edited = EditObjects(registry, access, {objects, items, EditOrigin::Tool},
//                             &PublishAssignments, &state);
ROCKS_OBJECTRUNTIME_API Result<EditOutcome>
EditObjects(ObjectRegistry& registry, const ObjectAccessContext& access, const EditRequest& request,
            EditWriteFunction write, void* user, EditDiffersFunction differs = nullptr) noexcept;

// 항목 하나(path)를 value로 쓰는 편집이다(PathWrite — setter 경유, CN-D14). 지금 값(경로 읽기 —
// getter 값)이 value와 같은 객체는 뺀다. 오류·결과는 EditObjects와 같다.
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
// 최상위 필드의 시작 값(메모리 값)을 둔다, Update가 kind Interactive로 BeforeEdit → (3)·(4),
// Commit이 Committed로 같은 갱신을 하고 끝낸다, Cancel은 시작 값을 setter 없이 되쓰고(Apply·통지)
// AfterEdit (cancelled)·OnEditCancelled다. 끝내지 않고 소멸하면 Cancel이다(실패는 오류 로그).
// Begin의 BeforeEdit는 열린 짝이다: 다음 갱신(Update·Commit)이 그 객체의 BeforeEdit를 생략하고 그
// 갱신의 AfterEdit가 닫는다, Cancel은 열린 짝을 닫고 닫힌 짝은 BeforeEdit를 다시 연다(성공한
// 항목에만 AfterEdit — 되쓰기는 결과와 무관). Begin 시작부터 Commit·Cancel 끝까지 그 Registry의
// 다른 편집은 hook·관찰자 안이어도 Busy다. 이동만 된다. access는 복사해 두고, Registry·request의
// view는 끝날 때까지 살아야 한다.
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

    // 오류는 EditObjects의 (0)–(2)와 같고, 강한 참조를 담은 항목 필드는 시작 값을 둘 수 없어
    // Unsupported다. 편집할 객체가 없으면(모두 같은 값) InvalidArgument다.
    static Result<InteractiveEdit>
    Begin(ObjectRegistry& registry, const ObjectAccessContext& access, const EditRequest& request,
          EditDiffersFunction differs = nullptr, void* user = nullptr) noexcept;

    // 드래그 중의 값을 쓴다(kind Interactive). 끝난 편집이면 InvalidArgument. BeforeEdit가 실패한
    // 객체는 이번 갱신에서 쓰지 않는다(그 객체에 AfterEdit(cancelled)).
    Result<EditOutcome> Update(EditWriteFunction write, void* user) noexcept;

    // 마지막 값을 Committed로 쓰고 끝낸다.
    Result<EditOutcome> Commit(EditWriteFunction write, void* user) noexcept;

    // 시작 값으로 되돌리고 끝낸다(할당하지 않는다). 되쓰기에 실패한 객체는 쓰인 채로(앞 필드를
    // 되돌렸으면 Partial) OnAfterEdit(Committed)로 알리고 첫 오류를 돌려준다. Discard된 객체는
    // 건너뛴다(cancelled — result StaleHandle·Destroyed).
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

} // namespace rocks

#endif
