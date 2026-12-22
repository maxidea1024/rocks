#pragma once

#include <Base/Types.h>

namespace rocks {

// ParticleSet::MakeVmBinding이 입력 열로 묶는 버퍼다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.6절). 번역기는 모든 역할의 데이터셋 0 입력 열을 layout
// 전체로 선언하므로 생성 실행도 입력 열이 있어야 한다.
// - None: 입력 열 없음(입력을 선언하지 않은 프로그램).
// - Current: 현재 버퍼(행 수 = 그 인스턴스 수) — 갱신 실행.
// - Destination: 쓰기 버퍼(행 수 = 할당 수) — 생성 실행(새 행은 아직 현재 버퍼에 없다).
enum class ParticleBindingInput : uint8 {
    None,
    Current,
    Destination,
};

} // namespace rocks
