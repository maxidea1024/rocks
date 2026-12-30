#pragma once

#include <Base/Compiler.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

// 편집 통지 시험 대상이다(Docs/Design/ChangeNotification.ko.md CN-D16–CN-D19·CN-D27·CN-D28 —
// CN3a·CN3b).
//   level   — Notify·setter·Apply(SyncLevel이 shownLevel을 맞추고 센다)
//   title   — Notify 문자열, getter(shownTitle — 메모리와 다른 출처), setter·Apply 없음
//   locked  — ReadOnly(Interactive 취소의 되쓰기는 ReadOnly를 허용한다), 참이면 CanEdit이 모든
//             항목을 거부한다
//   partner — 강한 참조(Interactive 시작 값을 상자에 담을 수 없다 — Unsupported)
//   lockSourcedEdits — native, 참이면 CanEdit이 User·Tool 출처만 거부한다(Propagation은 받는다)
// hook(BeforeEdit·AfterEdit·CanEdit·AfterUndo)은 private이다: 생성 EditHooks는
// GeneratedType<EditTarget>(friend) 안에서 부르고, 파생(EditTargetChild)의 생성 코드는 기반 private
// hook을 부를 수 없어 칸이 비므로 등록이 기반 레코드에서 물려받는다. log가 있으면 hook마다
// 기록한다(hook 때의 level 메모리 값 포함). 다른 모듈에서 부르므로 클래스를 export한다.
namespace rocks::reflection_fixture {

enum class EditHookName : uint8 {
    Before,
    After,
    CanEdit,
    Undo
};

// hook 호출 하나의 기록이다.
struct EditHookCall {
    EditHookName hook = EditHookName::Before;
    ObjectHandle object{};
    Guid memberField{};
    uint32 pathIndex = 0;
    EditChangeKind kind = EditChangeKind::General;
    EditOrigin origin = EditOrigin::User;
    uint32 objectIndex = 0;
    uint32 batchSize = 0;
    EditWriteState write = EditWriteState::NotWritten;
    bool changed = false;
    bool cancelled = false;
    ErrorCode result = ErrorCode::None;
    // hook 때의 level 메모리 값이다(Before는 쓰기 전, After는 쓰기 뒤).
    int32 levelSeen = 0;
    // hook 때의 shownLevel이다(Undo — Apply가 AfterUndo보다 먼저인지).
    int32 shownSeen = 0;
    // Undo의 되쓴 필드 수와 previous 상자 수다.
    uint32 undoFields = 0;
    uint32 undoPrevious = 0;
};

inline constexpr usize EditHookCapacity = 64;

// 여러 객체가 함께 쓰는 hook 기록이다(호출 순서 그대로 — 넘치면 overflow).
struct EditHookLog {
    EditHookCall calls[EditHookCapacity] = {};
    usize count = 0;
    bool overflow = false;

    void Push(const EditHookCall& call) noexcept {
        if (count == EditHookCapacity) {
            overflow = true;
            return;
        }

        calls[count++] = call;
    }

    // hook 이름이 hook인 기록 수다.
    usize Count(EditHookName hook) const noexcept {
        usize found = 0;
        for (usize index = 0; index < count; ++index) {
            found += calls[index].hook == hook ? 1 : 0;
        }

        return found;
    }

    void Clear() noexcept {
        count = 0;
        overflow = false;
    }
};

ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API EditTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EditTarget(Allocator& allocator) noexcept : title(allocator), shownTitle(allocator) {
    }

    ROCKS_PROPERTY(Notify, Apply = "SyncLevel") int32 level = 0;
    ROCKS_PROPERTY(Notify, Getter = "ShownTitle") String title;
    ROCKS_PROPERTY(ReadOnly) bool locked = false;
    ROCKS_PROPERTY() ObjectRef<Object> partner;

    ROCKS_SETTER(SetLevel, level)

    ROCKS_NATIVE() EditHookLog* log = nullptr;
    // BeforeEdit가 항목 rejectAt에서 이 오류로 실패한다(None이면 실패하지 않는다).
    ROCKS_NATIVE() ErrorCode rejectBefore = ErrorCode::None;
    ROCKS_NATIVE() uint32 rejectAt = 0;
    ROCKS_NATIVE() int32 shownLevel = 0;
    ROCKS_NATIVE() uint32 syncs = 0;
    ROCKS_NATIVE() String shownTitle;
    // SyncLevel이 peerLevel(다른 객체의 level 자리)을 peerSeen에 적는다(undo의 Apply가 모든 대상
    // 교환 뒤인지 — CN-D28).
    ROCKS_NATIVE() const int32* peerLevel = nullptr;
    ROCKS_NATIVE() int32 peerSeen = 0;
    // 참이면 CanEdit이 사용자·도구 출처 편집만 거부하고 그 밖의 출처(Propagation)는 받는다(지형
    // region처럼 — EditQuery::origin, Docs/Design/RocksStrata 40.11절).
    ROCKS_NATIVE() bool lockSourcedEdits = false;

    const String& ShownTitle() const noexcept {
        return shownTitle;
    }

private:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> BeforeEdit(const EditChange& change) noexcept {
        Record(EditHookName::Before, change);
        if (rejectBefore != ErrorCode::None && change.pathIndex == rejectAt) {
            return Result<void>::Failure(rejectBefore);
        }

        return Result<void>::Success();
    }

    void AfterEdit(const EditChange& change) noexcept {
        Record(EditHookName::After, change);
    }

    void AfterUndo(const UndoEvent& event) noexcept {
        if (!log) {
            return;
        }

        EditHookCall call;
        call.hook = EditHookName::Undo;
        call.object = event.object;
        call.memberField = event.fields.IsEmpty() ? Guid{} : event.fields[0];
        call.origin = EditOrigin::Undo;
        call.levelSeen = level;
        call.shownSeen = shownLevel;
        call.undoFields = static_cast<uint32>(event.fields.Size());
        call.undoPrevious = static_cast<uint32>(event.previous.Size());
        log->Push(call);
    }

    bool CanEdit(const EditQuery& query) const noexcept {
        if (log) {
            EditHookCall call;
            call.hook = EditHookName::CanEdit;
            call.memberField = query.memberField;
            call.origin = query.origin;
            call.levelSeen = level;
            log->Push(call);
        }

        if (lockSourcedEdits &&
            (query.origin == EditOrigin::User || query.origin == EditOrigin::Tool)) {
            return false;
        }

        return !locked;
    }

    void Record(EditHookName hook, const EditChange& change) const noexcept {
        if (!log) {
            return;
        }

        EditHookCall call;
        call.hook = hook;
        call.object = change.object;
        call.memberField = change.memberField;
        call.pathIndex = change.pathIndex;
        call.kind = change.kind;
        call.origin = change.origin;
        call.objectIndex = change.objectIndex;
        call.batchSize = change.batchSize;
        call.write = change.write;
        call.changed = change.changed;
        call.cancelled = change.cancelled;
        call.result = change.result;
        call.levelSeen = level;
        log->Push(call);
    }
#endif

    void SyncLevel() noexcept {
        shownLevel = level;
        peerSeen = peerLevel ? *peerLevel : 0;
        ++syncs;
    }
};

// 파생이다: 생성 코드가 기반의 private hook을 부를 수 없어 칸이 비고 등록이 물려받는다(level의
// setter·Apply도 물려받는다).
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API EditTargetChild : public EditTarget {
    ROCKS_GENERATED_BODY()

public:
    explicit EditTargetChild(Allocator& allocator) noexcept : EditTarget(allocator) {
    }

    ROCKS_PROPERTY() int32 extra = 0;
};

// 같은 이름의 다른 매개변수 함수가 기반 hook 이름을 가린다: 매개변수가 편집 형식이 아니므로 hook이
// 아니고(오류 없음 — 게임 코드의 흔한 이름), 칸은 기반 레코드에서 물려받는다.
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API EditHider : public EditTarget {
    ROCKS_GENERATED_BODY()

public:
    explicit EditHider(Allocator& allocator) noexcept : EditTarget(allocator) {
    }

    Result<void> BeforeEdit(int32 value) noexcept {
        hidden += value;
        return Result<void>::Success();
    }

    bool CanEdit(int32 value) const noexcept {
        return value != 0;
    }

    ROCKS_NATIVE() int32 hidden = 0;
};

} // namespace rocks::reflection_fixture
