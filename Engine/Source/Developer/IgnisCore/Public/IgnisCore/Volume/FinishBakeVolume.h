#pragma once

#include <Core/Result.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Volume/BakeVolumeField.h>
#include <IgnisCore/Volume/BakedVolume.h>

// 볼륨 라이트맵의 후처리다(Docs/Design/Ignis 14.18.7절). FinishBakeVolume이 아래 셋을 차례로
// 부른다. 모두 스레드 수와 조각의 순서가 결과를 바꾸지 않는다. 실패는 OutOfMemory와 splitter가 낸
// Cancelled다.
namespace rocks::ignis {

// 표본이 모두 무효인 단계 0 벽돌과, 자식이 없던 단계 1 벽돌을 뺀다. 뺀 수를 돌려준다.
ROCKS_IGNISCORE_API uint32 RemoveBuriedBakeVolumeBricks(BakeVolumeField& field) noexcept;

// 무효 표본을 채운다. 거친 단계부터, 같은 단계의 이웃 26개 평균으로 네 번, 남은 것은 한 단계 거친
// 벽돌의 값으로 채운다. 끝나면 모든 표본에 값이 있다.
ROCKS_IGNISCORE_API ErrorCode FillBakeVolume(BakeVolumeField& field,
                                             BakeWorkSplitter& splitter) noexcept;

// 부모를 보간한 값과 거의 같은 단계 0 벽돌을 뺀다. FillBakeVolume 뒤에 부른다.
ROCKS_IGNISCORE_API Result<uint32> TrimBakeVolumeByError(BakeVolumeField& field,
                                                         BakeWorkSplitter& splitter) noexcept;

// field를 후처리해 저장할 texel을 만든다. field의 표본과 벽돌이 바뀐다. 결과의 key는 비어 있다.
//
// 인자: hasSkyLayer는 HasBakeVolumeSky(scene)다.
ROCKS_IGNISCORE_API Result<BakedVolume> FinishBakeVolume(BakeVolumeField& field, bool hasSkyLayer,
                                                         BakeWorkSplitter& splitter) noexcept;

} // namespace rocks::ignis
