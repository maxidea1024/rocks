#pragma once

#include <AnimationGraph/AnimationTransitionQueue.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

struct AnimationTransitionRequestOptions;

// 상태 기계 하나에 온 전이 요청이다(Docs/Design/AnimationGraph 17.2절). 자리는 Create에서 모두
// 잡고 그 뒤에는 할당하지 않는다.
//
// 조건을 계산하는 동안 읽은 요청을 적어 두었다가, 그 전이가 일어나면 쓴 것으로 친다.
//   requests.BeginTransition(transition);
//   if (context.IsTrue(condition, requests)) { asked = requests.Asked(); ... }
//   requests.Use(asked, transition);     // 전이가 일어났다. 지나온 전이마다 부른다
//   requests.RemoveUsed();
class AnimationTransitionRequests {
public:
    explicit AnimationTransitionRequests(Allocator& allocator) noexcept
        : requests_(allocator), usedBy_(allocator) {
    }

    // 요청 capacity개(AnimationMaxTransitionRequests까지)를 받는다. 0이면 모두 무시한다. 오류:
    // 할당 실패.
    Result<void> Create(uint32 capacity, uint32 transitionCount) noexcept;

    // 만든 때로 되돌린다.
    void Clear() noexcept;
    // 상태 기계를 되돌렸다. 지금까지 온 요청은 다음 갱신의 BeginUpdate가 버린다.
    void Restart() noexcept {
        restarted_ = true;
    }

    // 갱신을 시작한다. 되돌린 상태 기계면 요청을 버리되 keepsRequests면 남긴다. 유지 시간이
    // worldSeconds까지 끝난 것도 지운다.
    void BeginUpdate(double worldSeconds, bool keepsRequests) noexcept;

    // 요청을 더한다. 덮어쓰는 방식은 같은 이름 가운데 유지 시간이 남은 것을 먼저 본다. 자리가
    // 없으면 유지 시간이 끝난 것을, 없으면 가장 오래된 것을 버린다.
    void Add(Name name, const AnimationTransitionRequestOptions& options,
             double worldSeconds) noexcept;
    // 그 이름의 요청을 모두 지운다. 빈 이름이면 전부다.
    void Remove(Name name) noexcept;

    // 자리가 모자라 유지 시간이 남은 것을 버린 적이 있는지다. Clear가 지운다.
    bool HasDropped() const noexcept {
        return dropped_;
    }

    // --- 조건 ---

    // 이제부터 묻는 것은 transition의 조건이다. 읽은 기록을 비운다.
    void BeginTransition(uint32 transition) noexcept {
        transition_ = transition;
        asked_ = 0;
    }

    // 지금 전이가 쓸 수 있는 요청이 있는지다. 가장 새것을 읽은 것으로 적는다.
    bool Ask(Name name) noexcept;

    // BeginTransition 뒤로 읽은 요청의 묶음이다. 요청을 더하거나 지우면 뜻이 없어진다.
    uint64 Asked() const noexcept {
        return asked_;
    }

    // asked의 요청을 transition이 썼다고 적는다.
    void Use(uint64 asked, uint32 transition) noexcept;
    // 쓴 것 가운데 더 쓸 수 없는 것을 지운다.
    void RemoveUsed() noexcept;

private:
    struct Request {
        Name name;
        double expires = 0.0;
        AnimationTransitionQueue queue = AnimationTransitionQueue::Shared;
        bool used = false;
    };

    bool IsUsedBy(uint32 request, uint32 transition) const noexcept;
    // 유지 시간이 worldSeconds까지 끝난 것을 지운다.
    void RemoveExpired(double worldSeconds) noexcept;
    // 같은 이름의 가장 새것이다. onlyLive면 유지 시간이 worldSeconds 뒤까지 남은 것만 본다. 없으면
    // 요청의 수다.
    uint32 FindNewest(Name name, double worldSeconds, bool onlyLive) const noexcept;
    template <typename Predicate>
    void RemoveWhere(const Predicate& removes) noexcept;

    // 온 순서다.
    Array<Request> requests_;
    // 요청마다 words_개다. 쓴 전이의 bit가 1이다.
    Array<uint64> usedBy_;
    uint32 words_ = 0;
    uint32 capacity_ = 0;
    uint32 transition_ = 0;
    uint64 asked_ = 0;
    bool dropped_ = false;
    bool restarted_ = false;
};

} // namespace rocks
