#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <GameplayTasks/GameplayTaskResourceId.h>
#include <Meta/Annotations.h>

namespace rocks {

// gameplay task 자원 집합이다(UE FGameplayResourceSet — Docs/Design/AiRuntime 7.2절). 자원 번호마다
// bit 하나(uint16)다. task의 필요 자원(required — 막히면 Pause)과 주장 자원(claimed — 뒤 task를
// 막는다), component가 지금 주장한 자원에 쓴다. 범위 밖 번호(16 이상)는 계약 위반 Error 로그 뒤
// 무시한다.
//
// 사용 예:
//   GameplayResourceSet claimed;
//   claimed.AddId(AiResourceMovement);
//   if (claimed.HasAnyId(other)) { ... }
ROCKS_STRUCT()
struct ROCKS_GAMEPLAYTASKS_API GameplayResourceSet {
    ROCKS_GENERATED_BODY()

    // 모든 자원이다(UE AllResources).
    static GameplayResourceSet All() noexcept;
    // 번호 하나의 집합이다.
    static GameplayResourceSet Of(GameplayTaskResourceId id) noexcept;

    GameplayResourceSet& AddId(GameplayTaskResourceId id) noexcept;
    GameplayResourceSet& RemoveId(GameplayTaskResourceId id) noexcept;
    bool HasId(GameplayTaskResourceId id) const noexcept;

    GameplayResourceSet& AddSet(GameplayResourceSet other) noexcept {
        flags |= other.flags;
        return *this;
    }

    GameplayResourceSet& RemoveSet(GameplayResourceSet other) noexcept {
        flags &= static_cast<uint16>(~other.flags);
        return *this;
    }

    void Clear() noexcept {
        flags = 0;
    }

    // 둘 다 가진 자원이다(UE GetOverlap).
    GameplayResourceSet Overlap(GameplayResourceSet other) const noexcept {
        GameplayResourceSet result;
        result.flags = static_cast<uint16>(flags & other.flags);
        return result;
    }

    // 어느 쪽이든 가진 자원이다(UE GetUnion).
    GameplayResourceSet Union(GameplayResourceSet other) const noexcept {
        GameplayResourceSet result;
        result.flags = static_cast<uint16>(flags | other.flags);
        return result;
    }

    // 이 집합에서 other를 뺀 자원이다(UE GetDifference).
    GameplayResourceSet Difference(GameplayResourceSet other) const noexcept {
        GameplayResourceSet result;
        result.flags = static_cast<uint16>(flags & ~other.flags);
        return result;
    }

    bool HasAllIds(GameplayResourceSet other) const noexcept {
        return (flags & other.flags) == other.flags;
    }

    bool HasAnyId(GameplayResourceSet other) const noexcept {
        return (flags & other.flags) != 0;
    }

    bool IsEmpty() const noexcept {
        return flags == 0;
    }

    bool operator==(const GameplayResourceSet& other) const noexcept {
        return flags == other.flags;
    }

    // 켜진 번호를 "0,1"처럼 쉼표로 잇고 비면 "-"다(UE GetDebugDescription — 이름 표가 없어 번호).
    // 오류: 덧붙이기 실패는 그 오류다(out은 앞부분까지 남을 수 있다).
    Result<void> DescribeTo(String& out) const noexcept;

    // 번호 i의 bit가 1 << i다.
    ROCKS_PROPERTY() uint16 flags = 0;
};

} // namespace rocks
