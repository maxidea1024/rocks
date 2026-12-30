#pragma once

#include <Base/Compiler.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <EngineAudio/AudioInspection.h>

namespace rocks {
class ShapeLineList;
}

// 감쇠의 모양이다. 재생 표시(AudioVisualization)와 에디터의 선택 표시가 같이 쓴다.
namespace rocks::engine_audio_detail {

// 감쇠에서 모양과 크기만 뽑는다.
ROCKS_ENGINEAUDIO_API AudioAttenuationArea
AttenuationAreaOf(const SoundAttenuation& attenuation) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 고른 컴포넌트의 감쇠 모양을 lines에 넣는다(UE FAudioComponentVisualizer). 감쇠가 시작되는 안쪽과
// 끝나는 바깥을 두 색으로, 둘이 같으면 바깥 색 하나로 그린다. position과 rotation은 소리가 나는
// 자리다. scale은 감쇠 계산처럼 쓰지 않는다.
ROCKS_ENGINEAUDIO_API void AppendAttenuationArea(ShapeLineList& lines,
                                                 const AudioAttenuationArea& area,
                                                 const Vec3d& position,
                                                 const Quatd& rotation) noexcept;
#endif

} // namespace rocks::engine_audio_detail
