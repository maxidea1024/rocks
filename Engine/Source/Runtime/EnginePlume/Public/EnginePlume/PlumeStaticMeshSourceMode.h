#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// StaticMeshPort가 메시를 어디서 찾을지다(UE ENDIStaticMesh_SourceMode — Docs/Design/Plume/
// 09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절). 값은 UE 값 차례와 같다(0–4).
// - Default: 원천 컴포넌트·원천 Actor → User 매개변수 → 붙은 부모 → 기본 메시 차례로 본다.
// - Source: 원천 컴포넌트(EffectComponent::SetStaticMeshPortComponent)·원천 Actor만 본다.
// - AttachParent: 효과가 붙은 부모 컴포넌트·그 뿌리 Actor만 본다.
// - DefaultMeshOnly: 기본 메시만 쓴다.
// - MeshParameterBinding: User 매개변수만 본다.
ROCKS_ENUM()
enum class PlumeStaticMeshSourceMode : uint8 {
    Default = 0,
    Source = 1,
    AttachParent = 2,
    DefaultMeshOnly = 3,
    MeshParameterBinding = 4,
};

} // namespace rocks
