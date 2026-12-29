#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// SkeletalMeshPort가 스킨 메시 컴포넌트를 어디서 찾을지다(UE ENDISkeletalMesh_SourceMode —
// Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.4절). 값은 UE 값 차례와
// 같다(0–4). User 매개변수(meshUserParameter)가 묶였으면 모드와 상관없이 그 값만 본다.
// - Default: 원천 컴포넌트·원천 Actor → 붙은 부모 → 기본 메시 차례로 본다.
// - Source: 원천 컴포넌트(EffectComponent::SetSkeletalMeshPortComponent)·원천 Actor만 본다.
// - AttachParent: 효과가 붙은 부모 컴포넌트·그 뿌리 Actor만 본다.
// - DefaultMeshOnly: 기본 메시만 쓴다.
// - ChildrenOnly: 효과 컴포넌트의 직접 자식만 본다(손자는 보지 않는다).
ROCKS_ENUM()
enum class PlumeSkeletalMeshSourceMode : uint8 {
    Default = 0,
    Source = 1,
    AttachParent = 2,
    DefaultMeshOnly = 3,
    ChildrenOnly = 4,
};

} // namespace rocks
