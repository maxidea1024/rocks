#pragma once

#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/AnimationSyncSettings.h>
#include <Core/Result.h>

namespace rocks::animation_nodes {

// 재생 노드의 동기 속성을 읽는다(Docs/Design/AnimationGraph 18.2절).
Result<void> ReadPlaybackSync(AnimationSettingsReader& reader, AnimationSyncSettings& out) noexcept;

// 표본 노드의 동기 속성을 읽는다. 표본이 맡을 수 없는 역할이면 InvalidArgument다.
Result<void> ReadSampleSync(AnimationSettingsReader& reader, AnimationSyncSettings& out) noexcept;

} // namespace rocks::animation_nodes
