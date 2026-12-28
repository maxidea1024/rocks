#pragma once

#include <Base/Types.h>

// 프로그램의 상한이다(Docs/Design/AnimationGraph 13.9·13.11절). 컴파일러는 넘으면 진단하고, 로드는
// 거부한다.
namespace rocks {

inline constexpr uint32 AnimationMaxParameters = 1024;
// 값 명령과 자세 노드를 따로 센다. 상수와 참조의 수도 이 값을 넘지 않는다.
inline constexpr uint32 AnimationMaxNodes = 65536;
inline constexpr uint32 AnimationMaxRequiredCommands = 262144;
// 상태 기계 하나에서 함께 진행하는 전이의 수다. 넘으면 가장 오래된 것을 끝낸다(6.4절).
inline constexpr uint32 AnimationMaxActiveTransitions = 8;
// 그래프가 그래프를 부르는 깊이다. 주 그래프가 부른 그래프가 1이다(19.3절).
inline constexpr uint32 AnimationMaxCallDepth = 8;
// 부르는 그래프를 끝까지 폈을 때의 그래프 수다. 자기도 센다.
inline constexpr uint32 AnimationMaxGraphUnits = 256;
// 프로그램에 적는 이름과 노드 키의 길이(byte)다.
inline constexpr uint32 AnimationMaxNameBytes = 1024;
// 노드 하나가 번호로 늘릴 수 있는 입력의 수다(pose와 그 시간이나 가중이 하나다).
inline constexpr uint32 AnimationMaxIndexedInputs = 64;
// 커브 고치기 노드 하나가 고치는 커브의 수다.
inline constexpr uint32 AnimationMaxModifiedCurves = 32;

} // namespace rocks
