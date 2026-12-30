#pragma once

#include "../../Blend/AnimationBlendGridSource.h"

#include <Animation/Blend/AnimationBlendAxis.h>
#include <Animation/Blend/AnimationBlendDiagonal.h>
#include <Animation/Blend/AnimationBlendSample.h>
#include <AnimationTools/AnimationBlendSampleMove.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

struct AnimationBlendData;

} // namespace rocks

namespace rocks::editor {

// 노드 안의 그림이 그릴 블렌드 하나다(Docs/Design/AnimationGraph 26.4절). 도는 블렌드의 축과 표본의
// 사본이라, 그림이 게임의 자료를 붙잡지 않는다. Read 뒤로 바뀌지 않으므로 여러 노드의 그림이 함께
// 쓴다. 읽기 전용이고 표본의 이름은 없다. UI 스레드 전용이다.
//
// 사용 예:
//   auto blend = SharedPtr<AnimationGraphLiveBlend>::TryMake(allocator, allocator);
//   if (blend && blend.Value()->Read(data)) { grid->SetSource(blend.Value().Get()); }
class AnimationGraphLiveBlend final : public AnimationBlendGridSource {
public:
    explicit AnimationGraphLiveBlend(Allocator& allocator) noexcept
        : axes_(allocator), samples_(allocator) {
    }

    AnimationGraphLiveBlend(const AnimationGraphLiveBlend&) = delete;
    AnimationGraphLiveBlend& operator=(const AnimationGraphLiveBlend&) = delete;

    // data를 복사한다. 한 번만 부른다. 오류: 할당 실패.
    Result<void> Read(const AnimationBlendData& data) noexcept;

    // --- AnimationBlendGridSource ---
    uint64 Revision() noexcept override {
        return 1;
    }

    Span<const AnimationBlendAxis> Axes() const noexcept override {
        return axes_.View();
    }

    Span<const AnimationBlendSample> Samples() const noexcept override {
        return samples_.View();
    }

    bool UsesGrid() const noexcept override {
        return usesGrid_;
    }

    AnimationBlendDiagonal Diagonal() const noexcept override {
        return diagonal_;
    }

    // 도는 자료는 검사를 통과한 것이다.
    bool HasPlacementIssue() const noexcept override {
        return false;
    }

    Text AxisName(uint32 axis) const noexcept override;
    AssetId SampleClip(uint32 sample) const noexcept override;
    Text SampleName(uint32 sample) const noexcept override;
    Text SampleIssue(uint32 sample) const noexcept override;
    Optional<int32> SampleFrame(uint32 sample) const noexcept override;
    bool BeginEdit(const Text& label) noexcept override;
    Result<void> MoveSample(const AnimationBlendSampleMove& move) noexcept override;
    void EndEdit(bool apply) noexcept override;

private:
    Array<AnimationBlendAxis> axes_;
    Array<AnimationBlendSample> samples_;
    bool usesGrid_ = false;
    AnimationBlendDiagonal diagonal_ = AnimationBlendDiagonal::Tangential;
};

} // namespace rocks::editor
