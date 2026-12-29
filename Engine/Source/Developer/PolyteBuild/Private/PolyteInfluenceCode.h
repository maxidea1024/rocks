#pragma once

#include <Base/Types.h>
#include <PolyteBuild/PolyteVertexFormat.h>

// 정점 하나의 본 영향을 적을 값으로 바꾼다(Docs/Design/Polyte 8.3절, UE NaniteEncodeSkinning.cpp).
namespace rocks::polyte_build {

struct InfluenceCode {
    uint16 bone = 0;
    uint16 weight = 0;
};

struct VertexInfluences {
    InfluenceCode items[PolyteMaxInfluences];
    // 가중치가 0이 아닌 영향의 수다. 나머지 칸은 0이다.
    uint32 count = 0;
};

// values는 정점 속성(format의 배치)이다. 가중치의 합이 꼭 2^weightBits − 1이 되게 나누고 큰 것부터
// 놓는다(같으면 본 번호 차례). 같은 영향이면 어느 cluster에서든 같은 결과다.
ROCKS_POLYTEBUILD_API VertexInfluences QuantizeInfluences(const float* values,
                                                          const PolyteVertexFormat& format,
                                                          uint32 weightBits) noexcept;

} // namespace rocks::polyte_build
