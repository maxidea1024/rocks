#pragma once

#include <Base/Compiler.h>

// 이 프로세스가 기기 시뮬레이터(iOS 시뮬레이터) 안에서 도는지다(Docs/Design/IosPlatform.ko.md ND3 —
// 시뮬레이터·기기는 컴파일 매크로가 아니라 실행 중 조회로 가른다). 시뮬레이터 실행 파일은 기기와
// 다른 쿠킹 대상(IOSSimulator 프로필, METAL_IOS_SIM 셰이더)을 연다. iOS 밖의 플랫폼은 false다.
//
// 사용 예:
//   const char* profile = platform::RunsInSimulator() ? "IOSSimulator" : "IOS";
namespace rocks::platform {

ROCKS_PLATFORMBASE_API bool RunsInSimulator() noexcept;

} // namespace rocks::platform
