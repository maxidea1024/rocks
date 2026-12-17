#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderClothData.h>
#include <RenderData/RenderIds.h>

// skinned 인스턴스의 천 결과 갱신이다(Docs/Design/Renderer 38.5e절 RS12e, 천 시뮬레이션 5.2절).
// 그 인스턴스의 천 자료 전체를 바꾼다: data에 없는 천 데이터의 섹션은 skin만 쓰고, 빈 data는 천을
// 끈다. 갱신이 없는 프레임은 직전 값을 현재·이전으로 쓴다. teleport와 처음 받은 천 데이터는 이전 =
// 현재다(velocity 0).
//
// blendWeight는 천 ↔ skin 섞기 무게(1 = 천만 — UE ClothBlendWeight), worldScale은 컴포넌트 world
// scale(부호는 렌더러가 버린다 — UE WorldScale)이다. 이전 위치도 지금 두 값으로 계산한다(UE와
// 같다).
//
// 거부(그 갱신 전체 — Error): skinned가 아님, 메시에 천 섹션이 없음, 메시에 없는 dataIndex·중복,
// positions·normals 길이가 다르거나 메시 requiredSimVertices보다 작음, 유한하지 않은 값.
//
// 사용 예(게임 lane — 프레임 arena):
//   render::RenderClothData data{0, positions, normals, clothToLocal};
//   render::RenderClothUpdate update{instance, Span<const render::RenderClothData>(&data, 1)};
//
// 스레드: 값 타입이다(동기화 없음).
namespace rocks::render {

struct RenderClothUpdate {
    RenderInstanceId id;
    Span<const RenderClothData> data;
    float blendWeight = 1.0f;
    Vec3 worldScale = Vec3(1.0f, 1.0f, 1.0f);
    bool teleport = false;
};

} // namespace rocks::render
