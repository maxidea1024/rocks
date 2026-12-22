#pragma once

#include "../Material/BakeSupplyView.h"
#include "BakeGridGeometry.h"
#include "BakeSurfacePlan.h"
#include "BakeSurfaceQuad.h"

#include <Core/Containers/Span.h>

namespace rocks {

struct BakeSurfaceChannels;

} // namespace rocks

namespace rocks::bake_material {

class BakeContextTable;
struct BakeMaterialValues;
struct BakeSupplyInstance;
struct BakeSupplyMesh;

} // namespace rocks::bake_material

namespace rocks::bake_texture {

struct BakeTexture;

} // namespace rocks::bake_texture

namespace rocks::bake_surface {

// 표면 한 장의 pass 하나를 평가하는 입력이다(Docs/Design/Ignis 14.9.9절 "평가 작업"). 빌린 자료는
// 평가가 끝날 때까지 살아 있고 바뀌지 않아야 한다. 여러 작업이 나눠 읽는다.
//
// 격자면 quads와 geometry를 채우고 vertices를 비운다. 정점 평가면 반대다.
struct BakeSurfaceEvaluation {
    const material::IrModule* module = nullptr;
    const BakeSurfacePlan* plan = nullptr;
    // plan->passes 번호다.
    uint32 pass = 0;
    const bake_material::BakeContextTable* table = nullptr;
    // 조합 값이다(상수 블록까지 평가한 것).
    const bake_material::BakeMaterialValues* values = nullptr;
    // 번역 텍스처 slot 순의 자료다(표본하지 않는 slot은 null).
    Span<const bake_texture::BakeTexture* const> textures;
    // 굽기 view다. gridSide는 격자 한 변(정점 평가는 1)이다.
    bake_material::BakeSupplyView view;
    // 인스턴스 공간의 메시와 인스턴스다. 재질 공간이면 둘 다 null이다.
    const bake_material::BakeSupplyMesh* mesh = nullptr;
    const bake_material::BakeSupplyInstance* instance = nullptr;
    // 격자 평가 목록과 그 삼각형이다.
    Span<const BakeSurfaceQuad> quads;
    BakeGridGeometry geometry;
    // 정점 평가의 정점 번호다(오름차순).
    Span<const uint32> vertices;
    // 결과 자리다. PrepareBakeSurfaceChannels로 이 pass의 채널을 미리 잡아 둔다. 작업마다 다른
    // 원소에만 쓴다.
    BakeSurfaceChannels* channels = nullptr;
};

} // namespace rocks::bake_surface
