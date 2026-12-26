#pragma once

#include <Abilities/AbilityEvent.h>
#include <Abilities/Tasks/AbilityWatchTask.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>
#include <Tags/TagQuery.h>

namespace rocks {

// 능력이 시작하거나 비용을 내거나 끝나기를 기다린다(UE UAbilityTask_WaitAbilityActivate,
// …WaitAbilityCommit — Docs/Design/Abilities 7.2절). 기다리는 능력 자신이 비용을 내는 것과, 같은
// 능력이 또 시작하는 것도 듣는다.
//
// 사용 예(다음 공격 하나를 강하게 하고 끝난다):
//   (void)WaitAbilityTask::Start(
//       *this, {.when = WaitAbilityTask::When::Ended, .with = attack.Id()},
//       [this](const AbilityEvent&) noexcept { (void)End(); });
class ROCKS_ABILITIES_API WaitAbilityTask final : public AbilityWatchTask<AbilityEvent> {
public:
    enum class When : uint8 {
        // 시작한다. 그 능력의 OnActivate보다 먼저 부른다.
        Started,
        // Commit으로 비용을 냈다.
        Committed,
        Ended,
    };

    // with, without, query 가운데 정한 것이 모두 맞는 능력만 듣는다. 능력의 태그와 부여할 때 더한
    // 태그에 묻는다.
    struct Options {
        When when = When::Started;
        // 이 태그나 하위 태그를 가진 능력이다.
        tags::TagId with{};
        // 이 태그도 하위 태그도 없는 능력이다.
        tags::TagId without{};
        // Start 안에서 베낀다.
        const tags::TagQuery* query = nullptr;
        // 이벤트나 태그로 시작한 능력도 듣는다. Started에만 쓴다.
        bool includeTriggered = false;
        // 능력을 가진 Actor나 AbilitySystemComponent다. null이면 이 능력을 가진 쪽이다.
        ObjectHandle target{};
        // 참이면 한 번 듣고 끝난다.
        bool once = true;
    };

    // 오류: 사전에 없는 태그이거나 빈 질의이거나 Started가 아닌데 includeTriggered를 켰으면
    // InvalidArgument, 능력 체계가 없는 target이면 NotFound, 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitAbilityTask>> Start(Ability& ability, const Options& options,
                                                    Call&& function) noexcept {
        return StartNew<WaitAbilityTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitAbilityTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitAbilityTask";
    }

private:
    Result<void> Prepare() noexcept override;
    Result<void> CheckFilter() noexcept;
    bool Listens(const AbilityEvent& event) const noexcept;
    bool MatchesTags(const AbilityEvent& event) const noexcept;

    // query는 Prepare까지만 쓴다.
    Options options_;
    tags::TagQuery query_;
};

} // namespace rocks
