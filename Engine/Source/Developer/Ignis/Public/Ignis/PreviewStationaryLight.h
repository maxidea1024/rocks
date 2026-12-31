#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <IgnisCore/Scene/BakeLight.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 지금 구우면 정적 그림자 채널을 다툴 광원 하나와 받을 채널이다(Docs/Design/Ignis 14.19.4절 — 보기
// 모드 Stationary Light Overlap).
struct PreviewStationaryLight {
    ObjectHandle component;
    BakeLightType type = BakeLightType::Point;
    // 월드 위치(cm)와 빛이 나아가는 단위 방향이다.
    Vec3d position;
    Vec3d direction{0.0, 0.0, -1.0};
    // 감쇠 반지름(cm)이다. directional은 0이다.
    double attenuationRadius = 0.0;
    // 바깥 원뿔 반각의 cos이다. spot만 뜻이 있다.
    float cosOuterConeAngle = 0.0f;
    // 채널(0–3)이다. 받지 못한 광원은 NoShadowMapChannel(LightmapConstants.h)이다.
    int32 channel = -1;
    // 화면에서 셀 광원인지다. 거짓이어도 굽기에서 채널은 차지한다. 색이 사실상 검정이거나(UE
    // FLinearColor::IsAlmostBlack), 그림자를 끄고 광원 함수만 있거나(UE CastsStaticShadow),
    // 감쇠 반지름이 0이면 거짓이다. IES 텍스처의 밝기는 보지 않는다.
    bool isCounted = true;
};

// World의 광원에 굽기와 같은 규칙으로 채널을 준다. out을 비우고 채널 후보만 광원 키 순서로 채운다.
// 후보는 Stationary이고 세기가 있으며, 정적 그림자를 켜고 그림자나 광원 함수가 있는 광원이다. 숨긴
// 광원도 굽기에 들어가므로 넣는다. 메시와 텍스처는 읽지 않는다. World::LightRevision()은 광원이
// 새로 들어올 때만 오른다. 광원을 옮기거나 지우거나 값을 바꾼 것은 문서의 판으로도 봐야 한다. 오류:
// OutOfMemory, 객체 접근 오류(out은 비어 있다).
//
// 사용 예(편집기 — 렌더 장면에 넘긴다):
//   Array<PreviewStationaryLight> lights(allocator);
//   if (AssignPreviewShadowChannels(world, lights)) {
//       // isCounted인 것만 render::RenderOverlapLight로 바꿔
//       // RenderSceneSubsystem::SetStationaryLightOverlap에 준다.
//   }
//
// 스레드: World의 스레드에서 부른다.
ROCKS_IGNIS_API Result<void>
AssignPreviewShadowChannels(World& world, Array<PreviewStationaryLight>& out) noexcept;

// 위와 같지만 World의 Actor를 훑지 않고 받은 컴포넌트만 본다. 광원 목록을 들고 자주 다시 계산하는
// 쪽이 쓴다. World의 광원이 모두 들어 있으면 결과가 위와 같다. 빠진 광원은 채널을 다투지 않은 것이
// 되므로, World::LightRevision()이 바뀌면 목록을 다시 만든다. 죽은 handle, 광원이 아닌 컴포넌트,
// 파괴 대기인 것, 끌어 놓기의 미리보기 Actor는 건너뛰고 같은 handle은 한 번만 센다. 오류와 스레드도
// 위와 같다.
//
// 사용 예:
//   if (built != world.LightRevision()) { /* components를 다시 모은다 */ }
//   if (AssignPreviewShadowChannels(world, components.View(), lights)) { ... }
ROCKS_IGNIS_API Result<void>
AssignPreviewShadowChannels(World& world, Span<const ObjectHandle> components,
                            Array<PreviewStationaryLight>& out) noexcept;

} // namespace rocks
