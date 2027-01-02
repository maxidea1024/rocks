#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>

namespace rocks {

// 컴포넌트가 렌더 장면에 만드는 것의 종류다.
enum class SceneRowKind : uint8 {
    // 장면에 만드는 것이 없다. 렌더 장면이 기다릴 것도 없다.
    None,
    // 메시 하나나 인스턴스 묶음 하나다(RenderSceneSubsystem::AddPrimitive).
    Primitive,
    // 지형 component 하나다(RenderTerrainScene::AddComponent).
    Terrain
};

// 컴포넌트가 렌더 장면에 만든 것이다(PrimitiveComponent::SceneRow). kind가 None이 아닌데 slot이
// null이면 아직 만들지 못했고 곧 만들 것이다.
struct SceneRowRef {
    SceneRowKind kind = SceneRowKind::None;
    SlotHandle slot;
};

} // namespace rocks
