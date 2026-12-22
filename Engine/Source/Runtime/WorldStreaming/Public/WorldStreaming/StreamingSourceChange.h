#pragma once

#include <Core/Containers/Span.h>
#include <World/Streaming/StreamingSource.h>

namespace rocks {

// 소스가 이만큼 움직이거나 돌기 전에는 셀을 다시 고르지 않는다(UE FWorldPartitionStreamingSource의
// LocationQuantization·RotationQuantization — Docs/Design/WorldStreaming 4.4.2절).
inline constexpr double StreamingSourceMoveThreshold = 400.0;
// pitch·yaw·roll 차이의 합(도)이다.
inline constexpr double StreamingSourceTurnThreshold = 10.0;

// source의 위치·회전·속도가 유한하고 회전이 단위 quaternion인지다. 아니면 판정에 쓸 수 없다.
ROCKS_WORLDSTREAMING_API bool IsUsableStreamingSource(const StreamingSource& source) noexcept;

// used로 한 판정을 now에도 그대로 써도 되는지다. 수와 순서가 같고, 소스마다 위치와 회전이 문턱
// 안이고 고르는 데 쓰는 나머지 값이 같으면 참이다. 이름은 보지 않고, 속도는 0인지만 본다.
// used는 마지막으로 셀을 고를 때 쓴 소스다. 조금씩 움직여도 그 자리에서 문턱을 넘으면 거짓이 된다.
ROCKS_WORLDSTREAMING_API bool MatchesStreamingSources(Span<const StreamingSource> used,
                                                      Span<const StreamingSource> now) noexcept;

} // namespace rocks
