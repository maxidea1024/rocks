#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderInstanceGroupValues.h>
#include <WorldIntegration/Components/InstanceIdTable.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.h>

namespace rocks {

// 렌더러에 보낼 값을 읽는 곳이다(InstancedRenderChanges::Build의 입력). 배열은 번호 순서이고 ids가
// 번호와 자리를 잇는다. 호출하는 동안만 살아 있으면 된다.
struct InstancedRenderSource {
    Span<const InstancedStaticMeshInstanceData> instances;
    // 인스턴스마다 values.customDataCount개다.
    Span<const float> customData;
    const InstanceIdTable& ids;
    int32 randomSeed = 0;
    // slotCount는 Build가 ids에서 채운다.
    render::RenderInstanceGroupValues values;
    // 인스턴스마다 준 random이다. 비었으면 randomSeed와 번호로 구한다.
    Span<const float> randoms{};
};

} // namespace rocks
