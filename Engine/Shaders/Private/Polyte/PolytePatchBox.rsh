// 변위로 민 patch를 감싸는 인스턴스 local 상자다(Docs/Design/Polyte 13.3절, UE NaniteSplit.usf의 DisplaceBounds와 FSplitTask::Run).
//
// 사용 예:
//   const PolytePatchBox box = MakePolytePatchBox(positions, normals, lowest, highest);
//   const HzbBox projected = HzbProjectBox(object, camera, box.center, box.extent + worldOffsetPad);
#pragma once

struct PolytePatchBox {
    float3 center;
    float3 extent;
};

// 꼭짓점의 자리 셋과 미는 방향 셋(길이는 상관없다), 미는 길이의 범위다(lowest는 0 이하, highest는 0 이상). 방향 셋을 감싸는 원뿔
// 안으로 그 범위만큼 민 자리를 모두 덮는다.
PolytePatchBox MakePolytePatchBox(float3 positions[3], float3 normals[3], float lowest, float highest) {
    const float3 normal0 = normalize(normals[0]);
    const float3 normal1 = normalize(normals[1]);
    const float3 normal2 = normalize(normals[2]);
    const float3 sum = normal0 + normal1 + normal2;
    const float sumSquared = dot(sum, sum);
    const float3 axis = sumSquared > 1.0e-8 ? sum / sqrt(sumSquared) : float3(0.0, 0.0, 1.0);
    const float cosine =
        sumSquared > 1.0e-8 ? min(dot(axis, normal0), min(dot(axis, normal1), dot(axis, normal2))) : -1.0;
    // 원뿔 안의 방향이 축마다 갖는 값의 범위다(축의 부호 쪽을 양으로 본다): cos(두 각의 합)과 cos(두 각의 차).
    const float3 along = cosine * abs(axis);
    const float3 across = sqrt(saturate(1.0 - cosine * cosine) * saturate(1.0 - axis * axis));
    // 원뿔이 반구보다 넓으면 모든 방향으로 본다.
    const bool isWide = cosine <= 0.0;
    const float3 least = isWide ? -1.0.xxx : along - across;
    const float3 most = isWide ? 1.0.xxx : select(abs(axis) >= cosine, 1.0.xxx, along + across);
    const float3 inward = min(most * lowest, least * highest);
    const float3 outward = max(most * highest, least * lowest);
    const bool3 isPositive = axis >= 0.0;
    const float3 minimum =
        min(positions[0], min(positions[1], positions[2])) + select(isPositive, inward, -outward);
    const float3 maximum =
        max(positions[0], max(positions[1], positions[2])) + select(isPositive, outward, -inward);
    PolytePatchBox box;
    box.center = (minimum + maximum) * 0.5;
    box.extent = (maximum - minimum) * 0.5;
    return box;
}
