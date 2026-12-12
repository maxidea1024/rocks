#pragma once

#include <Ai/Blackboard/BlackboardKeyFilter.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

class BlackboardLayout;
class TypeRegistry;

// 노드 속성에서 blackboard key 하나를 고르는 값이다(UE FBlackboardKeySelector — Docs/Design/
// AiRuntime 2.7절). 저장하는 것은 이름과 None 허용뿐이고, 허용 종류와 찾은 번호는 실행 값이다.
//
// 사용 예:
//   BlackboardKeySelector target(allocator);
//   (void)target.AddObjectFilter(TypeIdOf<Actor>());
//   target.selectedKeyName = targetName;
//   target.ResolveSelectedKey(*layout, types);
//   if (target.IsSet()) { auto actor = blackboard.GetValueAsObject(target.SelectedKeyId()); }
//
// 스레드: 노드를 가진 쪽 스레드 전용이다.
ROCKS_STRUCT()
struct ROCKS_AI_API BlackboardKeySelector {
    ROCKS_GENERATED_BODY()

    explicit BlackboardKeySelector(Allocator& allocator) noexcept : allowedTypes(allocator) {
    }

    // other를 복사한다(허용 종류·찾은 번호 포함). 실패(OutOfMemory)면 이것은 그대로다.
    Result<void> TryCopyFrom(const BlackboardKeySelector& other) noexcept;

    // 허용 종류를 더한다(UE AddObjectFilter 계열). 오류: 할당 실패.
    Result<void> AddObjectFilter(const Guid& baseClass) noexcept;
    Result<void> AddClassFilter(const Guid& baseClass) noexcept;
    Result<void> AddEnumFilter(const Guid& enumType) noexcept;
    Result<void> AddIntFilter() noexcept;
    Result<void> AddFloatFilter() noexcept;
    Result<void> AddBoolFilter() noexcept;
    Result<void> AddVectorFilter() noexcept;
    Result<void> AddRotatorFilter() noexcept;
    Result<void> AddStringFilter() noexcept;
    Result<void> AddNameFilter() noexcept;
    // structType 형식의 Struct key만 받는다(UE AddStructFilter — 2.11.1절).
    Result<void> AddStructFilter(const Guid& structType) noexcept;

    // 이름으로 번호·종류를 찾는다(UE ResolveSelectedKey). 이름이 None이고 None이 허용되지 않으면
    // 먼저 허용 종류(목록이 비면 모두)에 맞는 key 이름을 고른다(UE InitSelection — 사슬을 자식부터
    // 돌며 에셋마다 맞는 첫 key를 고르고, 부모 쪽 것이 앞의 것을 덮는다). 못 찾으면 Warning 로그 뒤
    // 무효 번호다. 허용 종류 검사는 하지 않는다(UE와 같다 — 편집기 몫). types는 baseClass 파생
    // 판단에 쓴다. 번호를 찾았거나 None이 허용되면 참이다.
    bool ResolveSelectedKey(const BlackboardLayout& layout, TypeRegistry& types) noexcept;

    BlackboardKey SelectedKeyId() const noexcept {
        return selectedKeyId;
    }

    // 찾은 key 종류다(번호가 없으면 의미 없다 — IsSet으로 먼저 본다).
    BlackboardKeyKind SelectedKeyKind() const noexcept {
        return selectedKeyKind;
    }

    bool IsSet() const noexcept {
        return selectedKeyId != InvalidBlackboardKey;
    }

    // None이 허용되고 번호가 없는지다(UE IsNone).
    bool IsNone() const noexcept {
        return noneIsAllowedValue && selectedKeyId == InvalidBlackboardKey;
    }

    // 번호가 없고 이름이 있는지다(UE NeedsResolving).
    bool NeedsResolving() const noexcept {
        return selectedKeyId == InvalidBlackboardKey && !selectedKeyName.IsNone();
    }

    void InvalidateResolvedKey() noexcept {
        selectedKeyId = InvalidBlackboardKey;
    }

    void AllowNoneAsValue(bool allow) noexcept {
        noneIsAllowedValue = allow;
    }

    // 고른 key 이름이다(UE SelectedKeyName).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") Name selectedKeyName;
    // None을 값으로 허용하는지다(UE bNoneIsAllowedValue).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") bool noneIsAllowedValue = false;

    // 허용 key 종류다(비면 모두 — UE AllowedTypes, 실행 값).
    ROCKS_NATIVE() Array<BlackboardKeyFilter> allowedTypes;
    // 찾은 key 번호·종류다(UE SelectedKeyID·SelectedKeyType, 실행 값).
    ROCKS_NATIVE() BlackboardKey selectedKeyId = InvalidBlackboardKey;
    ROCKS_NATIVE() BlackboardKeyKind selectedKeyKind = BlackboardKeyKind::Bool;

private:
    Result<void> AddFilter(BlackboardKeyKind kind, const Guid& baseClass,
                           const Guid& enumType) noexcept;
};

} // namespace rocks
