#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Error.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

// 편집 동반 필드 시험 대상이다(Docs/Design/ChangeNotification.ko.md CN-D31 — RocksStrata 40.9절
// EF1). 지형의 덮어쓰기 표지처럼 AfterEdit가 편집 항목 말고 다른 최상위 필드를 쓴다:
//   value   — 사용자가 바꾸는 필드
//   marker  — AfterEdit가 함께 쓰는 필드(watched를 User·Tool이 쓰면 하나 올린다)
//   partner — 강한 참조(동반 필드로 알리면 Interactive 시작 값을 둘 수 없다 — Unsupported)
// 시험이 native 칸으로 동작을 정한다: watched(이 필드를 바꾸는 편집에 반응), companion(알릴 필드 —
// 두 번 알려 중복 빼기를 본다, 형의 필드가 아닌 ID면 편집이 InvalidArgument), fail(None이 아니면
// hook이 이 오류로 실패). hook은 private이라 파생(EditCompanionChild)은 등록이 기반 레코드에서
// 물려받는다. 다른 모듈에서 부르므로 클래스를 export한다.
namespace rocks::reflection_fixture {

ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API EditCompanionTarget : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EditCompanionTarget(Allocator&) noexcept {
    }

    ROCKS_PROPERTY() int32 value = 0;
    ROCKS_PROPERTY() int32 marker = 0;
    ROCKS_PROPERTY() ObjectRef<Object> partner;

    ROCKS_NATIVE() Guid watched = Guid();
    ROCKS_NATIVE() Guid companion = Guid();
    ROCKS_NATIVE() ErrorCode fail = ErrorCode::None;
    // hook이 불린 수다(const hook이 세므로 시험이 가진 칸을 가리킨다).
    ROCKS_NATIVE() uint32* collects = nullptr;

private:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> CollectEditCompanions(EditCompanions& out) const noexcept {
        if (collects) {
            ++*collects;
        }

        if (fail != ErrorCode::None) {
            return Result<void>::Failure(fail);
        }

        const EditChange& change = out.Change();
        if (!Marks(change)) {
            return Result<void>::Success();
        }

        if (auto added = out.Add(companion); !added) {
            return added;
        }

        return out.Add(companion);
    }

    void AfterEdit(const EditChange& change) noexcept {
        if (change.write != EditWriteState::NotWritten && Marks(change)) {
            ++marker;
        }
    }

    bool Marks(const EditChange& change) const noexcept {
        return change.memberField == watched &&
               (change.origin == EditOrigin::User || change.origin == EditOrigin::Tool);
    }
#endif
};

// 파생이다: 생성 코드가 기반의 private hook을 부를 수 없어 칸이 비고 등록이 물려받는다.
ROCKS_CLASS()
class ROCKS_REFLECTIONTESTFIXTURES_API EditCompanionChild : public EditCompanionTarget {
    ROCKS_GENERATED_BODY()

public:
    explicit EditCompanionChild(Allocator& allocator) noexcept : EditCompanionTarget(allocator) {
    }

    ROCKS_PROPERTY() int32 extra = 0;
};

} // namespace rocks::reflection_fixture
