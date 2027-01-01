#pragma once

#include "../../Extract/ExtractGameLane.h"
#include "BakeCandidateDesc.h"
#include "BakeCandidateScene.h"

#include <Core/CancelToken.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>

namespace rocks::bake_session {

// 고친 장면을 뒤 스레드에서 다시 추출한다(Docs/Design/Ignis 14.20.9절 IG-V6b). 추출이 World를 읽는
// 일은 게임 스레드가 Serve로 조금씩 한다. 한 번에 하나만 돌고, 끝난 뒤 다시 쓸 수 있다.
//
// 스레드: 게임 스레드에서만 부른다.
//
// 예:
//   candidate.Start(world, packages, Move(desc), cancel);
//   ... 프레임마다: if (!candidate.IsDone()) { (void)candidate.Serve(budget); }
//   ... 끝나면:     if (candidate.Join()) { ... candidate.Scene() ... }
class BakeCandidate {
public:
    BakeCandidate() noexcept = default;
    // RequestStop을 부르고 스레드를 기다린다.
    ~BakeCandidate();
    BakeCandidate(const BakeCandidate&) = delete;
    BakeCandidate& operator=(const BakeCandidate&) = delete;

    // 추출 스레드를 띄운다. 앞의 추출은 Join했어야 한다. world와 packages는 스레드가 끝나거나
    // RequestStop을 부를 때까지 산다. cancel이 취소되어도 그만둔다. 실패: OutOfMemory,
    // NotReady(운영체제가 스레드를 만들지 못함).
    Result<void> Start(World& world, EditorPackageSet& packages, BakeCandidateDesc desc,
                       const CancelToken& cancel) noexcept;

    // 추출이 맡긴 일을 한다(ExtractGameLane::Serve). 실패하면 그 추출은 그만둔다.
    Result<void> Serve(uint64 budgetNanoseconds) noexcept;

    // 그만두게 한다. 기다리지 않는다. 이 뒤로 World와 패키지를 만지지 않는다.
    void RequestStop() noexcept;

    // 스레드가 끝났거나 띄운 적이 없다.
    bool IsDone() const noexcept {
        return isDone_.Load<platform::MemoryOrder::Acquire>();
    }

    // 스레드가 끝나기를 기다리고 BuildBakeCandidate의 결과를 돌려준다.
    Result<void> Join() noexcept;

    // Join이 성공한 뒤의 장면이다. 가져가지 않은 것은 다음 추출 스레드가 부순다.
    BakeCandidateScene& Scene() noexcept {
        return scene_;
    }

    // 마지막 추출에서 게임 스레드를 가장 오래 막은 일이다. Join한 뒤에 읽는다.
    const bake_extract::ExtractLaneStats& Stats() const noexcept {
        return stats_;
    }

private:
    static void Entry(void* context) noexcept;

    BakeCandidateDesc desc_;
    BakeCandidateScene scene_;
    // 도는 동안만 있다. World가 없어져도 Join할 때까지 남는다.
    UniquePtr<bake_extract::ExtractGameLane> lane_;
    bake_extract::ExtractLaneStats stats_;
    ErrorCode error_ = ErrorCode::None;
    platform::Atomic<bool> isDone_{true};
    platform::Thread thread_;
};

} // namespace rocks::bake_session
