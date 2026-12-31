#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveBlend.h"

#include <AnimationRuntime/Blend/AnimationBlendData.h>

namespace rocks::editor {

Result<void> AnimationGraphLiveBlend::Read(const AnimationBlendData& data) noexcept {
    if (auto copied = axes_.TryAppend(data.axes.View()); !copied) {
        return copied;
    }

    usesGrid_ = data.usesGrid;
    diagonal_ = data.diagonal;
    return samples_.TryAppend(data.samples.View());
}

Text AnimationGraphLiveBlend::AxisName(uint32) const noexcept {
    return Text();
}

AssetId AnimationGraphLiveBlend::SampleClip(uint32) const noexcept {
    return {};
}

Text AnimationGraphLiveBlend::SampleName(uint32) const noexcept {
    return Text();
}

Text AnimationGraphLiveBlend::SampleIssue(uint32) const noexcept {
    return Text();
}

Optional<int32> AnimationGraphLiveBlend::SampleFrame(uint32) const noexcept {
    return {};
}

bool AnimationGraphLiveBlend::BeginEdit(const Text&) noexcept {
    return false;
}

Result<void> AnimationGraphLiveBlend::MoveSample(const AnimationBlendSampleMove&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

void AnimationGraphLiveBlend::EndEdit(bool) noexcept {
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
