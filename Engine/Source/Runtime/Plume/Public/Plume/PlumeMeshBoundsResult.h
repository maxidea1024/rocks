#pragma once

#include <Core/Error.h>
#include <Core/Math/Shapes.h>
#include <Plume/PlumeMeshBoundsStatus.h>

namespace rocks {

// 메시 경계 찾기 결과다(Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.6절).
// box는 status가 Found일 때만 뜻이 있다(메시 local 공간, cm). error는 status가 Failed일 때의
// 오류다.
//
// 사용 예:
//   PlumeMeshBoundsResult found = lookup.Find(entry.mesh);
//   if (found.status == PlumeMeshBoundsStatus::Found) { Merge(found.box); }
struct PlumeMeshBoundsResult {
    PlumeMeshBoundsStatus status = PlumeMeshBoundsStatus::NotFound;
    Box<double> box{};
    ErrorCode error = ErrorCode::None;
};

} // namespace rocks
