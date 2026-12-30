#pragma once

#include <Base/Types.h>

namespace rocks {

// User 객체 값의 handle이 어느 Registry handle인가다(Docs/Design/Plume/09-DataPorts/
// 09.15-Pu8f4ExportPort.ko.md 9.15.4절 World 객체 값, PUD314). 두 Registry의 handle은 같은
// 꼴(slot·generation)이라 섞으면 다른 객체가 된다. 저장소 객체 slot마다 이 표지를 함께 둔다.
// - Asset: 에셋 Registry handle(시스템 기본 객체·EffectComponent::SetObject가 연 에셋). 메시·
//   머티리얼 렌더러 binding이 읽는다.
// - World: World Registry handle(EffectComponent::SetWorldObject — Actor·컴포넌트·Sparks 객체).
//   Export 포트 handler binding이 읽는다.
enum class PlumeObjectSpace : uint8 {
    Asset = 0,
    World = 1,
};

} // namespace rocks
