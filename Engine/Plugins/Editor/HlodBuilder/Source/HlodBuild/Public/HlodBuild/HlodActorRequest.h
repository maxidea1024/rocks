#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <HlodBuildInterface/HlodOutputComponent.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// MakeHlodActor가 만들 대신(HlodActor) 하나다. 가리키는 것은 호출 동안만 산다.
struct HlodActorRequest {
    // 넣을 Level이다. null이면 영속 Level이다.
    ObjectHandle level;
    // HlodActorEntityId의 값이다. 레벨을 다시 구워도 같다.
    Guid entity;
    // HLOD 단계다(HlodActor::stage).
    uint8 stage = 0;
    // 층의 HlodLayerAsset::castShadow다. 거짓이면 소스의 설정과 상관없이 그림자를 끈다.
    bool castShadow = true;
    Span<const HlodOutputComponent> components{};
};

} // namespace rocks
