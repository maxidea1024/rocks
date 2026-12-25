#pragma once

#include <Ai/Eqs/EnvQueryRecord.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EnvQueryManager;
class EnvQueryTemplate;
class World;

namespace detail {

// EQS 항목이다(Docs/Design/AiRuntime 15.7절, UE FGameplayDebuggerCategory_EQS). 대상과 그
// Controller가 돌린 질의의 마지막 결과를 보인다.
class EqsDebuggerCategory final : public GameplayDebuggerCategory {
public:
    explicit EqsDebuggerCategory(Allocator& allocator) noexcept;

    static Span<const GameplayDebuggerKey> Keys() noexcept;

    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override;
    void OnKey(const GameplayDebuggerContext& context, usize key) noexcept override;
    void OnTargetChanged() noexcept override;

private:
    // 대상의 기록을 records_에 이름 차례로 담는다. 오류: 할당 실패.
    Result<void> Gather(World& world, const EnvQueryManager& manager, ObjectHandle target) noexcept;
    // 보고 있는 질의의 자리다. records_가 비지 않았을 때 부른다.
    usize PickShown() noexcept;
    bool IsShown(const EnvQueryRecord& record) const noexcept;
    void Show(const EnvQueryRecord& record) noexcept;

    // item을 그리고 시점이 보고 있는 item을 고른다.
    static Optional<usize> DrawItems(const GameplayDebuggerContext& context,
                                     const EnvQueryRecord& record,
                                     GameplayDebuggerReport& out) noexcept;
    static void AddLookedAt(World& world, const EnvQueryRecord& record, usize item,
                            GameplayDebuggerReport& out) noexcept;
    static void AddTable(World& world, const EnvQueryRecord& record, Optional<usize> lookedAt,
                         GameplayDebuggerReport& out) noexcept;

    // 매 프레임 다시 채운다. Collect가 끝나면 비워서 질의를 쥐지 않는다.
    Array<SharedPtr<const EnvQueryRecord>> records_;
    // 보고 있는 질의다. template은 견주기만 한다.
    ObjectHandle shownOwner_;
    const EnvQueryTemplate* shownQuery_ = nullptr;
    // 다음 Collect에서 넘어갈 수다.
    usize steps_ = 0;
    bool showsDetails_ = true;
};

} // namespace detail
} // namespace rocks
