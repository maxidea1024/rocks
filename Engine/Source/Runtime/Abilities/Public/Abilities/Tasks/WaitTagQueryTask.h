#pragma once

#include <Abilities/AbilityWatchHandle.h>
#include <Abilities/Tasks/AbilityConditionTask.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>
#include <Tags/TagQuery.h>

namespace rocks {

// 가진 태그가 질의에 맞거나 어긋나기를 기다린다(UE UAbilityTask_WaitGameplayTagQuery —
// Docs/Design/Abilities 7.2절). 이미 그러면 Start 안에서 부른다.
//
// 사용 예(기절도 속박도 아니면 움직인다. mobile은 ROCKS_PROPERTY로 둔 tags::TagQuery다):
//   (void)WaitTagQueryTask::Start(*this, mobile, {}, [this]() noexcept { StartMoving(); });
class ROCKS_ABILITIES_API WaitTagQueryTask final : public AbilityConditionTask {
public:
    enum class Until : uint8 {
        Matches,
        Fails,
    };

    struct Options {
        Until until = Until::Matches;
        // 태그를 가진 Actor나 AbilitySystemComponent다. null이면 능력을 가진 쪽이다.
        ObjectHandle target{};
        // 거짓이면 능력이 끝날 때까지 그렇게 될 때마다 부른다.
        bool once = true;
    };

    // query는 베낀다. 오류: 비었거나 깨졌거나 사전에 없는 태그가 있는 query면 InvalidArgument,
    // 능력 체계가 없는 target이면 NotFound, 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitTagQueryTask>> Start(Ability& ability, const tags::TagQuery& query,
                                                     const Options& options,
                                                     Call&& function) noexcept {
        return StartNew<WaitTagQueryTask>(ability, Forward<Call>(function), query, options);
    }

    // Start만 부른다. query는 Prepare까지만 읽는다.
    WaitTagQueryTask(Allocator& allocator, Callback&& function, const tags::TagQuery& query,
                     const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitTagQueryTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    bool Holds() const noexcept override;
    Result<void> CopyQuery() noexcept;

    // Prepare가 베끼면 null이다.
    const tags::TagQuery* source_;
    tags::TagQuery query_;
    // query_의 태그다.
    Array<tags::TagId> tags_;
    Options options_;
    // 태그를 가진 컴포넌트다.
    ObjectHandle system_{};
    AbilityWatchHandle watch_;
};

} // namespace rocks
