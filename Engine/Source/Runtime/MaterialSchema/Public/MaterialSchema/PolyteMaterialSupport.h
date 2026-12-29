#pragma once

#include <Base/Types.h>

namespace rocks::material {

struct MaterialShaderTraitsFixed;

// 머티리얼 하나를 Polyte로 그릴 수 있는가다(Docs/Design/Polyte 1.3절 5번).
enum class PolyteMaterialSupport : uint8 {
    // 반투명, 물, 하늘, 볼륨이다. 이런 섹션이 하나라도 있으면 인스턴스 전체를 보통 메시로 그린다.
    Unsupported,
    Opaque,
    // render.polyte.allow_masked가 꺼지면 보통 메시로 그린다.
    Masked
};

// 메시 섹션이 traits의 머티리얼을 쓸 때의 답이다. 렌더러가 그리는 방법을 고를 때와, 렌더 장면이
// 스킨 메시의 LOD를 고를 때(Polyte 8.1.1절) 같은 함수를 쓴다.
//
// 사용 예:
//   const PolyteMaterialSupport support = PolyteMaterialSupportOf(traits);
//   if (support == PolyteMaterialSupport::Unsupported) { drawsPolyte = false; }
//
// Surface도 Volume도 아닌 영역은 메시가 그릴 수 없어 렌더러가 엔진 기본 머티리얼(불투명)로 바꾼다.
// 그래서 Opaque다.
ROCKS_MATERIALSCHEMA_API PolyteMaterialSupport
PolyteMaterialSupportOf(const MaterialShaderTraitsFixed& traits) noexcept;

} // namespace rocks::material
