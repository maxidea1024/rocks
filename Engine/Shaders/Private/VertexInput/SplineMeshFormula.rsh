// 메시를 Hermite 곡선 한 구간을 따라 휘는 식이다(Docs/Design/EngineRuntime 46.3절, Renderer 56.5절 — UE
// SplineMeshCommon.ush). 식과 문턱값은 C++ SplineMeshCurve와 같다. 충돌과 구운 라이트맵이 그 식으로 만든 모양을 쓰므로
// 한쪽만 고치지 않는다. 값은 InstanceCustomData에 있고 배치는 Shared/SplineMeshLayout.h다.
//
// 버퍼의 이름이 pass마다 다르므로 include하기 전에 SPLINE_MESH_ROW(index)를 정의한다: 메시 pass는
// SplineMeshDeform.rsh, Polyte의 셰이더는 Polyte/PolyteDeform.rsh다.
//
// 자리를 정하는 중간값은 모두 precise다: 다른 셰이더 단계가 같은 정점과 같은 구를 휠 때 bit까지 같아야 한다(Polyte의
// 래스터 둘과 culling, 깊이와 base pass). SPIR-V의 NoContraction은 부르는 쪽의 precise가 함수 안으로 이어지지 않고
// 내장 함수(lerp, cross, smoothstep)에도 붙지 않으므로, 함수마다 선언하고 사칙연산으로 쓴다.
#pragma once

#if !defined(SPLINE_MESH_ROW)
#error "SPLINE_MESH_ROW must be defined before including the spline mesh formula"
#endif

#include "/Engine/Shared/SplineMeshLayout.h"

// 길이 제곱이 이보다 작은 벡터는 방향이 없다고 본다(UE GetSafeNormal).
static const float SplineMeshMinSquaredLength = 1.0e-8;

struct SplineMeshValues {
    float4 startPosition;
    float4 endPosition;
    float4 startTangent;
    float4 endTangent;
    float4 scale;
    float4 offset;
    float3 up;
    uint axis;
    bool isSmooth;
    float2 ratioRange;
};

// 메시 진행 축 값 하나의 단면이다. axes의 행은 메시 x, y, z축이 향하는 인스턴스 local 방향이다.
struct SplineMeshSlice {
    float3 origin;
    float3x3 axes;
    float3 scale;
};

// link는 GPU Scene 행이 가리키는 값의 첫 원소 + 1이다(GpuSceneSplineLink). previous면 이전 프레임의 값이다. 값이 있는
// 행에서만 부른다.
uint SplineMeshFirstRow(uint link, bool previous) {
    return max(link, 1u) - 1u + (previous ? SplineMeshFloat4Count : 0u);
}

SplineMeshValues LoadSplineMeshValues(uint link, bool previous) {
    const uint first = SplineMeshFirstRow(link, previous);
    const float4 up = SPLINE_MESH_ROW(first + SplineMeshUpFloat4);
    const uint modes = (uint)up.w;
    SplineMeshValues values;
    values.startPosition = SPLINE_MESH_ROW(first + SplineMeshStartPositionFloat4);
    values.endPosition = SPLINE_MESH_ROW(first + SplineMeshEndPositionFloat4);
    values.startTangent = SPLINE_MESH_ROW(first + SplineMeshStartTangentFloat4);
    values.endTangent = SPLINE_MESH_ROW(first + SplineMeshEndTangentFloat4);
    values.scale = SPLINE_MESH_ROW(first + SplineMeshScaleFloat4);
    values.offset = SPLINE_MESH_ROW(first + SplineMeshOffsetFloat4);
    values.up = up.xyz;
    values.axis = modes % SplineMeshSmoothMode;
    values.isSmooth = modes >= SplineMeshSmoothMode;
    values.ratioRange = SPLINE_MESH_ROW(first + SplineMeshRatioFloat4).xy;
    return values;
}

float SplineMeshAxisValue(float3 value, uint axis) {
    return axis == 0u ? value.x : (axis == 1u ? value.y : value.z);
}

float3 SplineMeshSafeNormal(float3 value) {
    precise const float squared = dot(value, value);
    precise const float3 normal = value * (1.0 / sqrt(max(squared, SplineMeshMinSquaredLength)));
    return squared < SplineMeshMinSquaredLength ? float3(0.0, 0.0, 0.0) : normal;
}

float3 SplineMeshCross(float3 a, float3 b) {
    precise const float3 product = a.yzx * b.zxy - a.zxy * b.yzx;
    return product;
}

// 배율이나 구간이 뒤집는가에 따른 부호다. 0은 뒤집지 않는다.
float SplineMeshSign(float value) {
    return value < 0.0 ? -1.0 : 1.0;
}

// 메시 진행 축 값(cm)이 놓이는 곡선 자리다(0 = 시작, 1 = 끝).
float SplineMeshRatio(SplineMeshValues spline, float meshDistance) {
    const float range = spline.endTangent.w;
    precise const float ratio = (meshDistance - spline.startTangent.w) / (range == 0.0 ? 1.0 : range);
    return range == 0.0 ? 0.0 : ratio;
}

// roll, 배율, offset을 잇는 비율이다. 직선은 0과 1 밖으로도 잇는다.
float SplineMeshBlend(SplineMeshValues spline, float ratio) {
    const float unit = saturate(ratio);
    precise const float eased = unit * unit * (3.0 - 2.0 * unit);
    return spline.isSmooth ? eased : ratio;
}

// 단면 두 축의 배율이다.
float2 SplineMeshScaleAt(SplineMeshValues spline, float ratio) {
    precise const float2 scale = spline.scale.xy + (spline.scale.zw - spline.scale.xy) * SplineMeshBlend(spline, ratio);
    return scale;
}

SplineMeshSlice SplineMeshSliceAt(SplineMeshValues spline, float ratio) {
    const float3 p0 = spline.startPosition.xyz;
    const float3 p1 = spline.endPosition.xyz;
    const float3 t0 = spline.startTangent.xyz;
    const float3 t1 = spline.endTangent.xyz;
    // 휘는 범위 밖은 그 끝의 접선으로 곧게 잇는다.
    const float inside = clamp(ratio, spline.ratioRange.x, spline.ratioRange.y);
    precise const float3 a = (p0 - p1) * 6.0 + (t0 + t1) * 3.0;
    precise const float3 b = (p1 - p0) * 6.0 - t0 * 4.0 - t1 * 2.0;
    precise const float3 tangent = (a * inside + b) * inside + t0;
    precise const float square = inside * inside;
    precise const float cube = square * inside;
    precise const float3 position = p0 * (2.0 * cube - 3.0 * square + 1.0) + t0 * (cube - 2.0 * square + inside) +
                                    t1 * (cube - square) + p1 * (3.0 * square - 2.0 * cube) +
                                    tangent * (ratio - inside);

    const float3 forward = SplineMeshSafeNormal(tangent);
    const float3 baseRight = SplineMeshSafeNormal(SplineMeshCross(spline.up, forward));
    const float3 baseUp = SplineMeshSafeNormal(SplineMeshCross(forward, baseRight));
    const float blend = SplineMeshBlend(spline, ratio);
    precise const float2 offset = spline.offset.xy + (spline.offset.zw - spline.offset.xy) * blend;
    precise const float roll = spline.startPosition.w + (spline.endPosition.w - spline.startPosition.w) * blend;
    float rollSine;
    float rollCosine;
    sincos(roll, rollSine, rollCosine);
    precise const float3 right = baseRight * rollCosine - baseUp * rollSine;
    precise const float3 up = baseUp * rollCosine + baseRight * rollSine;
    const float2 scale = SplineMeshScaleAt(spline, ratio);

    precise const float3 origin = position + baseRight * offset.x + baseUp * offset.y;

    SplineMeshSlice slice;
    slice.origin = origin;
    if (spline.axis == 0u) {
        slice.axes = float3x3(forward, right, up);
        slice.scale = float3(1.0, scale.x, scale.y);
    } else if (spline.axis == 1u) {
        slice.axes = float3x3(up, forward, right);
        slice.scale = float3(scale.y, 1.0, scale.x);
    } else {
        slice.axes = float3x3(right, up, forward);
        slice.scale = float3(scale.x, scale.y, 1.0);
    }

    return slice;
}

SplineMeshSlice SplineMeshSliceAtPosition(SplineMeshValues spline, float3 meshPosition) {
    return SplineMeshSliceAt(spline, SplineMeshRatio(spline, SplineMeshAxisValue(meshPosition, spline.axis)));
}

// 메시 local 점을 휜 자리(인스턴스 local cm)로 옮긴다.
float3 SplineMeshDeformPoint(SplineMeshValues spline, float3 meshPosition) {
    const SplineMeshSlice slice = SplineMeshSliceAtPosition(spline, meshPosition);
    // 진행 축 값은 단면의 자리가 이미 정했다.
    const float3 inSlice = float3(spline.axis == 0u ? 0.0 : meshPosition.x, spline.axis == 1u ? 0.0 : meshPosition.y,
                                  spline.axis == 2u ? 0.0 : meshPosition.z);
    precise const float3 scaled = inSlice * slice.scale;
    precise const float3 placed =
        slice.origin + (scaled.x * slice.axes[0] + scaled.y * slice.axes[1] + scaled.z * slice.axes[2]);
    return placed;
}

// 단면에 놓인 법선이나 tangent를 휜 방향으로 돌린다. 배율은 부호만 본다. 곡선이 한 점으로 준 자리에서는 돌릴
// 방향이 없어 그대로 둔다(0 벡터는 뒤에서 NaN이 된다).
float3 SplineMeshDeformDirection(SplineMeshValues spline, SplineMeshSlice slice, float3 direction) {
    const float forwardSign = SplineMeshSign(spline.endTangent.w);
    const float3 signs = float3(spline.axis == 0u ? forwardSign : SplineMeshSign(slice.scale.x),
                                spline.axis == 1u ? forwardSign : SplineMeshSign(slice.scale.y),
                                spline.axis == 2u ? forwardSign : SplineMeshSign(slice.scale.z));
    const float3 bent = mul(direction * signs, slice.axes);
    return dot(bent, bent) < SplineMeshMinSquaredLength ? direction : bent;
}

// 곡선의 한 자리에서 메시가 거울상이면 −1, 아니면 1이다.
float SplineMeshMirrorSign(SplineMeshValues spline, float ratio) {
    const float2 scale = SplineMeshScaleAt(spline, ratio);
    return SplineMeshSign(scale.x) * SplineMeshSign(scale.y) * SplineMeshSign(spline.endTangent.w);
}

// 앞뒤를 정하는 부호다. 자르는 방향은 물체마다 하나라 시작 자리를 따른다(C++ IsSplineMeshStartMirrored).
float SplineMeshFacingSign(SplineMeshValues spline) {
    return SplineMeshSign(spline.scale.x) * SplineMeshSign(spline.scale.y) * SplineMeshSign(spline.endTangent.w);
}
