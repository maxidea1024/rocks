#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionTiming.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimingSource.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 컴포지션에서 일이 일어나는 자리의 순서를 구한다(Docs/Design/AnimationComposition 13.16.5절).
// 편집기의 타이밍 번호가 쓴다. 순서의 규칙은 재생과 같다.
//
// 사용 예:
//   AnimationCompositionData data(allocator);
//   if (auto read = ReadAnimationCompositionTimingData(source, data); !read) { ... 까닭을 보인다 }
//   Array<AnimationCompositionTiming> timings(allocator);
//   if (auto ordered = OrderAnimationCompositionTimings(data, timings); !ordered) { ... }
//   // timings[n]의 번호가 n + 1이다
//
// 스레드: 어느 스레드든 된다. 입력을 읽기만 한다.
namespace rocks {

struct AnimationCompositionData;

// 번호를 구하는 일의 상한이다. loopCount에는 상한이 없으므로 뽑기 전에 센다. 구간 이벤트는 시작과
// 끝으로 둘이고, 클립의 이벤트는 반복마다 센다.
inline constexpr uint32 MaxAnimationCompositionTimings = 4096;

// 타이밍을 구하는 데 필요한 칸만 채운 자료를 만든다. 재생에는 쓸 수 없다. 이벤트의 설정은 비어
// 있다. 재생 자료를 만들 때와 같은 방법으로 세그먼트를 놓고 자체 이벤트를 길이에 맞춘다.
//
// 오류: 놓을 수 없는 세그먼트(없는 클립, 0인 배율, 뒤집힌 범위, 0번 반복)이거나 시간이 유한하지
// 않은 이벤트나 섹션이 있음 NotReady, 일이 MaxAnimationCompositionTimings보다 많음
// CapacityExceeded, 할당 실패. 실패하면 out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
ReadAnimationCompositionTimingData(const AnimationCompositionTimingSource& source,
                                   AnimationCompositionData& out) noexcept;

// data의 이벤트와 섹션을 일어나는 순서로 out에 쓴다. 섹션의 연결은 보지 않고 놓인 순서로 한 번
// 지나간다고 본다. 이어지는 구간 이벤트는 재생처럼 시작과 끝이 한 번씩이다. out의 앞 내용은 버린다.
// 재생 자료(ReadAnimationCompositionData)를 줘도 된다.
//
// 오류: 할당 실패. 실패하면 out의 내용은 정하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
OrderAnimationCompositionTimings(const AnimationCompositionData& data,
                                 Array<AnimationCompositionTiming>& out) noexcept;

} // namespace rocks
