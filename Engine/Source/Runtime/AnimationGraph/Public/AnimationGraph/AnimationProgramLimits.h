#pragma once

#include <Base/Types.h>

// 프로그램의 상한이다(Docs/Design/AnimationGraph 13.9·13.11절). 컴파일러는 넘으면 진단하고, 로드는
// 거부한다.
namespace rocks {

inline constexpr uint32 AnimationMaxParameters = 1024;
// 값 명령과 자세 노드를 따로 센다. 상수와 참조의 수도 이 값을 넘지 않는다.
inline constexpr uint32 AnimationMaxNodes = 65536;
inline constexpr uint32 AnimationMaxRequiredCommands = 262144;
// 프로그램에 적는 이름과 노드 키의 길이(byte)다.
inline constexpr uint32 AnimationMaxNameBytes = 1024;

} // namespace rocks
