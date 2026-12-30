// 변위의 길이와 그 역이다(Docs/Design/Polyte 9.2절·9.6절, UE NaniteRasterizationCommon.ush). C++는 Renderer/PolyteDisplacement와
// Renderer/PolyteTessellationReference다.
//
// 밀린 자리는 P(b) + d × N(b)다. P와 N은 세 꼭짓점의 위치와 정규화하지 않은 법선(인스턴스 배율이 들어 있다)을 무게 b로 섞은 값,
// d는 머티리얼의 높이로 정한 길이(인스턴스 배율 1의 cm)다.
#pragma once

// 섹션 하나가 view 하나에서 쓰는 변위 값이다. 거리는 view 깊이(cm, 직교면 1)다.
struct PolyteDisplacementRow {
    float magnitude;
    float center;
    float fadeStart;
    float fadeEnd;
};

// 깊이에 따라 약해지는 정도다. 1이면 그대로, 0이면 밀지 않는다.
float PolyteDisplacementFade(PolyteDisplacementRow displacement, float depth) {
    const float span = max(displacement.fadeEnd - displacement.fadeStart, 1.0e-6);
    return saturate((displacement.fadeEnd - depth) / span);
}

// 가장 안쪽으로 밀린 길이다. 그림자는 약해질수록 여기로 간다: 표면이 파인 자리에서 약해진 그림자가 스스로를 가리지 않는다.
float PolyteLowestDisplacement(PolyteDisplacementRow displacement) {
    return min(-displacement.center * displacement.magnitude, (1.0 - displacement.center) * displacement.magnitude);
}

// 높이에서 밀 길이다.
float PolyteDisplacementLength(PolyteDisplacementRow displacement, float height, float fade, bool isShadow) {
    const float whole = (saturate(height) - displacement.center) * displacement.magnitude;
    const float faded = isShadow ? PolyteLowestDisplacement(displacement) : 0.0;
    return faded + (whole - faded) * fade;
}

// 인스턴스 행렬(행 벡터 4×3의 열 셋)이 가장 크게 늘이는 축의 배율이다. 변위의 거리들은 배율 1의 값이라 이것을 곱해 쓴다.
float PolyteLargestScale(float3 column0, float3 column1, float3 column2) {
    const float3 squares = column0 * column0 + column1 * column1 + column2 * column2;
    return sqrt(max(squares.x, max(squares.y, squares.z)));
}

struct PolyteDisplacedPlace {
    // 바탕 삼각형의 무게(합 1)와 민 길이다.
    float3 weights;
    float offset;
};

// P(b) + t × N(b) = position인 b와 t다. 변위 텍스처를 다시 읽지 않고 밀린 표면의 자리에서 바탕 삼각형의 자리를 되찾는다. 미지수
// 셋의 Newton 세 번이고, 세 법선이 나란하면 한 번에 정확하다. 넓이가 없는 삼각형은 가운데를 준다.
PolyteDisplacedPlace FindPolyteDisplacedPlace(float3 position0, float3 position1, float3 position2, float3 normal0,
                                              float3 normal1, float3 normal2, float3 position) {
    const float3 origin = position0 - position;
    const float3 edge1 = position1 - position0;
    const float3 edge2 = position2 - position0;
    const float3 turn1 = normal1 - normal0;
    const float3 turn2 = normal2 - normal0;
    float2 along = (1.0 / 3.0).xx;
    float offset = 0.0;
    [unroll]
    for (uint iteration = 0u; iteration < 3u; ++iteration) {
        const float3 normal = normal0 + turn1 * along.x + turn2 * along.y;
        const float3 side1 = edge1 + turn1 * offset;
        const float3 side2 = edge2 + turn2 * offset;
        const float3 miss = origin + edge1 * along.x + edge2 * along.y + normal * offset;
        const float3 across = cross(side2, normal);
        const float volume = dot(side1, across);
        const float inverse = volume != 0.0 ? 1.0 / volume : 0.0;
        along -= float2(dot(miss, across), dot(side1, cross(miss, normal))) * inverse;
        offset -= dot(side1, cross(side2, miss)) * inverse;
    }

    PolyteDisplacedPlace place;
    place.weights = float3(1.0 - along.x - along.y, along);
    place.offset = offset;
    return place;
}
