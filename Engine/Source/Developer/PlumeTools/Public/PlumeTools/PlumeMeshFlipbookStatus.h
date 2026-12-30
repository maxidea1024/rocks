#pragma once

#include <Base/Types.h>

namespace rocks {

// flipbook 목록 다시 만들기 결과 상태다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md
// 10.17.3절).
enum class PlumeMeshFlipbookStatus : uint8 {
    // enableMeshFlipbook이 거짓이라 목록을 건드리지 않았다.
    Disabled = 0,
    // 목록을 다시 만들었다(없는 프레임은 missingFrames가 센다).
    Rebuilt = 1,
    // 접미 꼴에 {frame_number}가 없어 첫 원소만 두었다(Warning 로그와 함께).
    MissingFrameNumber = 2,
};

} // namespace rocks
