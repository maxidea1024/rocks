#pragma once

#include "ExtractState.h"

namespace rocks::bake_extract {

// 컴포넌트의 instanceWorlds에서 element번째 인스턴스를 하늘 capture가
// 찍는지다(Docs/Design/Ignis 14.12.5절). component의 메시는 usable이다. LOD 0의 world 경계 상자가
// 문턱 상자(sky light 중심, 반 변 = 문턱) 안에 완전히 들어가면 찍지 않는다. 정밀한 판정은 광선의
// 가장 짧은 거리가 한다.
bool IsSkyCaptureTarget(const ExtractState& state, const MeshComponent& component,
                        uint32 element) noexcept;

} // namespace rocks::bake_extract
