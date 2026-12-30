#pragma once

#include <Base/Types.h>
#include <PlumeTools/PlumeMeshFlipbookStatus.h>

namespace rocks {

// flipbook 목록 다시 만들기 결과다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md
// 10.17.3절). missingFrames는 찾지 못해 메시 없이 더한 원소 수다.
struct PlumeMeshFlipbookResult {
    PlumeMeshFlipbookStatus status = PlumeMeshFlipbookStatus::Disabled;
    int32 missingFrames = 0;
};

} // namespace rocks
