// 변위로 민 patch가 화면에 걸칠 수 있는가를 밀기 전의 세 점으로 정한다(Docs/Design/Polyte 9.3절과 13.4.7절, UE NaniteSplit.usf의
// 상자 시험).
//
// 사용 예:
//   const PolytePatchBounds bounds = MakePolytePatchBounds(toClip, pad, nearDepth, true);
//   if (IsPolytePatchInView(bounds, clip)) { ... }
#pragma once

// 표면이 바탕 위치에서 떨어질 수 있는 만큼 넓힌 화면이다. 옆면 넷(PolyteSideDistances의 차례)과 가까운 면에서 이보다 멀리
// 바깥이면 밀린 자리도 바깥이다.
struct PolytePatchBounds {
    float4 sidePad;
    float nearPad;
    float nearDepth;
    bool clipsNear;
};

// 화면의 왼쪽, 오른쪽, 아래, 위 면에서 안쪽으로의 거리에 면의 법선 길이를 곱한 값이다.
float4 PolyteSideDistances(float4 clip) {
    precise const float4 distances = float4(clip.w + clip.x, clip.w - clip.x, clip.w + clip.y, clip.w - clip.y);
    return distances;
}

// 축마다 pad까지 옮긴 자리가 법선 normal인 면에서 멀어지는 가장 큰 거리다(|normal|을 곱한 값). WPO는 축마다 따로 잘리므로
// 대각선으로 옮긴 자리는 pad보다 멀리 간다.
float PolytePlanePad(float3 normal, float pad) {
    precise const float reach = pad * (abs(normal.x) + abs(normal.y) + abs(normal.z));
    return reach;
}

// clip = (카메라 상대 위치, 1) × toClip이다. pad(cm)는 표면이 축마다 바탕에서 떨어질 수 있는 만큼(인스턴스 행의 경계 여유)이고,
// nearDepth는 가까운 면의 view 깊이다.
PolytePatchBounds MakePolytePatchBounds(float4x4 toClip, float pad, float nearDepth, bool clipsNear) {
    const float3 axisX = float3(toClip[0].x, toClip[1].x, toClip[2].x);
    const float3 axisY = float3(toClip[0].y, toClip[1].y, toClip[2].y);
    const float3 axisW = float3(toClip[0].w, toClip[1].w, toClip[2].w);
    PolytePatchBounds bounds;
    bounds.sidePad = float4(PolytePlanePad(axisW + axisX, pad), PolytePlanePad(axisW - axisX, pad),
                            PolytePlanePad(axisW + axisY, pad), PolytePlanePad(axisW - axisY, pad));
    bounds.nearPad = PolytePlanePad(axisW, pad);
    bounds.nearDepth = nearDepth;
    bounds.clipsNear = clipsNear;
    return bounds;
}

// 점들이 모두 넓힌 화면의 한 면 밖인가다. sides는 면마다의 가장 큰 PolyteSideDistances, depth는 가장 큰 view 깊이다.
bool IsPolyteBeyondView(PolytePatchBounds bounds, float4 sides, float depth) {
    precise const float ahead = depth - bounds.nearDepth;
    return any(sides < -bounds.sidePad) || (bounds.clipsNear && ahead < -bounds.nearPad);
}

// 꼭짓점 셋의 clip 좌표로 정한다.
bool IsPolytePatchInView(PolytePatchBounds bounds, float4 clip[3]) {
    const float4 sides = max(PolyteSideDistances(clip[0]),
                             max(PolyteSideDistances(clip[1]), PolyteSideDistances(clip[2])));
    return !IsPolyteBeyondView(bounds, sides, max(clip[0].w, max(clip[1].w, clip[2].w)));
}
