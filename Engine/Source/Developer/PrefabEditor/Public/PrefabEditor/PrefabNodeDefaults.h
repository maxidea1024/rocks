#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectHandle.h>

// 편집 World에 놓은 prefab 인스턴스 노드의 기본값(원형의 값)과 견주고 되돌린다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 "기본값으로 되돌리기").
namespace rocks {

namespace prefab_editor_detail {

class PrefabRevertPlanner;

} // namespace prefab_editor_detail

class PrefabExplicitOverrides;
struct PrefabInstanceRecord;
struct PrefabNodeAddress;
class PrefabWorld;

// 인스턴스의 원형 노드 하나다. 만들 때 원형과 그 객체의 지금 값을 읽으므로, 값을 바꾼 뒤에는 새로
// 만든다. 경로는 선택자 없는 필드 단계(최상위 필드, struct 멤버)다.
//
// 사용 예(인스펙터의 되돌리기 화살표):
//   auto defaults = PrefabNodeDefaults::Create(allocator, prefabs, *record, node);
//   if (!defaults) { ... }
//   auto differs = defaults.Value()->Differs(path, marks);
//
// 수명: prefabs의 그 인스턴스가 바뀌기 전까지 쓴다. World 소유 스레드 전용이다.
class ROCKS_PREFABEDITOR_API PrefabNodeDefaults {
public:
    // record의 원형 노드 node를 읽는다. 오류: node가 원형 노드가 아님 NotFound, 없앤 노드
    // StaleHandle, 원형이나 객체의 값을 읽는 오류, 할당 실패.
    static Result<UniquePtr<PrefabNodeDefaults>> Create(Allocator& allocator, PrefabWorld& prefabs,
                                                        const PrefabInstanceRecord& record,
                                                        ObjectHandle node) noexcept;

    // UniquePtr::TryMake가 쓴다(Create로 만든다).
    PrefabNodeDefaults(Allocator& allocator, PrefabWorld& prefabs,
                       const PrefabInstanceRecord& record, uint32 index) noexcept;
    ~PrefabNodeDefaults();
    PrefabNodeDefaults(const PrefabNodeDefaults&) = delete;
    PrefabNodeDefaults& operator=(const PrefabNodeDefaults&) = delete;

    // path의 값이 원형과 다르거나 path나 그 아래에 명시 표지가 있는지다. marks는 그 인스턴스의
    // 표지다(null이면 값만 본다). 되돌릴 수 없는 자리(spawn이 정하는 필드, 이벤트)는 거짓이다.
    // 오류: 손상된 값 CorruptData, 할당 실패.
    Result<bool> Differs(PropertyPath path, const PrefabExplicitOverrides* marks) noexcept;

    // path를 원형 값으로 되돌릴 계획을 세운다. 앞의 계획은 버린다. 아무것도 쓰지 않는다. 오류:
    // RevertPrefabOverride가 쓰기 전에 내는 오류(선택자 있는 단계 InvalidArgument, 되돌릴 수 없는
    // 자리 InvalidArgument나 Unsupported).
    Result<void> Plan(PropertyPath path) noexcept;

    // 세운 계획을 쓴다. applied는 쓴 최상위 필드 수다. 오류: RevertPrefabOverride의 쓰기 오류.
    Result<void> Write(usize& applied) noexcept;

private:
    Result<void> Begin() noexcept;
    Result<bool> UnitDiffers(Span<const Guid> unit) noexcept;

    struct State;
    UniquePtr<State> state_;
    Allocator& allocator_;
    PrefabWorld& prefabs_;
    const PrefabInstanceRecord& record_;
    uint32 index_ = 0;
};

} // namespace rocks
