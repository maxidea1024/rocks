#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// SceneSurfaceMaterialTrace 하나의 답이다(RenderSceneSubsystem::TakeSurfaceMaterialTrace).
struct SceneSurfaceMaterialTraceResult {
    // RequestSurfaceMaterialTrace가 준 번호다.
    uint32 request = 0;
    // None이 아니면 답을 얻지 못했고 아래는 모두 비어 있다. NotReady는 다시 요청하면 될 수 있다:
    // 메시, 머티리얼, 셰이더를 아직 읽거나 렌더 연결이 바뀌었다. Unsupported는 물리 재질 출력이
    // 있는 표면이 하나도 없다는 뜻이다.
    ErrorCode error = ErrorCode::None;
    // 물리 재질 출력이 있는 표면에 맞았다. 거짓이면 아래는 모두 비어 있다.
    bool hit = false;
    // 가장 큰 출력의 물리 재질이다. 모든 출력이 0 이하면 null이다.
    AssetId physicalMaterial;
    // 맞은 컴포넌트와, 그릴 때의 LOD에서 그 섹션 번호다.
    ObjectHandle component;
    uint32 section = 0;
};

} // namespace rocks
