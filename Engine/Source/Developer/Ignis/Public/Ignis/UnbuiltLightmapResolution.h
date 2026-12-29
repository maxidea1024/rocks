#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class IgnisValidityProvider;
class World;

// 정적 메시 컴포넌트를 지금 구우면 받을 라이트맵에서 메시 UV가 덮는 한 변의 texel 수다(여백을 뺀
// 값, Docs/Design/Ignis 14.19.3절). 유효한 구운 결과가 있는지는 보지 않는다. 받지 않으면 0이다:
// 숨김, 볼륨 강제, 해상도 0, 라이트맵 UV 없음, ISM, 정적 표면이 아닌 것, World가 구운 조명을 끈 것.
//
// provider가 아직 읽지 않은 메시도 0이고 읽을 일로 적는다. 다 읽어 provider.Revision()이 오르거나
// WorldSettings가 바뀌면 RenderSceneSubsystem::InvalidateUnbuiltLightmaps()로 다시 묻게 한다.
//
// 사용 예: RenderUnbuiltLightmapQuery(WorldIntegration)의 예를 본다.
ROCKS_IGNIS_API uint32 FindUnbuiltLightmapResolution(World& world, IgnisValidityProvider& provider,
                                                     ObjectHandle component) noexcept;

} // namespace rocks
