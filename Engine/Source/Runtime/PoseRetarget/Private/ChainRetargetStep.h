#pragma once

#include "ChainRetargetLink.h"
#include "ChainRetargetWork.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <PoseRetarget/ChainRetargetSettings.h>
#include <PoseRetarget/RetargetChain.h>
#include <PoseRetarget/RetargetStep.h>

namespace rocks {

// 짝지은 사슬마다 원본의 굽은 모양을 대상에 준다(Docs/Design/PoseRetarget 3.2–3.5절 — UE
// FIKRetargetFKChainsOp).
class ChainRetargetStep final : public RetargetStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStep>> Make(Span<const RetargetChainSettings> settings,
                                                Allocator& allocator) noexcept;

    explicit ChainRetargetStep(Allocator& allocator) noexcept
        : settings_(allocator), pairs_(allocator) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    struct Pair {
        explicit Pair(Allocator& allocator) noexcept : links(allocator) {
        }

        const RetargetChain* source = nullptr;
        const RetargetChain* target = nullptr;
        RetargetChainSettings settings;
        // 원본 사슬의 부모를 대상 사슬의 부모에서 본 변환이다(리타깃 pose, 크기 없음).
        Transform3d parentOffset = Transform3d::Identity();
        // 길이는 대상의 본 수다.
        Array<ChainRetargetLink> links;
    };

    static Result<void> BindPair(const RetargetBindContext& context, Pair& pair) noexcept;
    // 사슬 하나를 옮긴다. 옮기지 못하면 거짓이다.
    static bool RunPair(const Pair& pair, RetargetFrame& frame, ChainRetargetWork& work) noexcept;

    Array<RetargetChainSettings> settings_;
    Array<Pair> pairs_;
};

} // namespace rocks
