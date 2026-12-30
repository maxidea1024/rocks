#pragma once

#include <Core/Math/Vector3.h>
#include <IgnisCore/Scene/BakeInstance.h>
#include <IgnisCore/Scene/BakeMesh.h>
#include <IgnisCore/Scene/BakeTransform.h>

// 굽기 계산이 함께 쓰는 삼각형 계산이다(Docs/Design/Ignis 4.4·14.10.6·14.10.8절). 표본점과 광선
// hit이 같은 식으로 위치와 앞면을 정해야 자기 면을 다시 맞히지 않는다.
namespace rocks::ignis {

// 지역 점의 장면 위치다.
constexpr Vec3 TransformBakePoint(const BakeTransform& transform, const Vec3& point) noexcept {
    return transform.axisX * point.x + transform.axisY * point.y + transform.axisZ * point.z +
           transform.translation;
}

// 지역 법선의 장면 방향이다(역전치 행렬에 비례하고 길이는 1이 아니다). negativeDeterminant는
// BakeInstanceFlags::NegativeDeterminant다. 여인수 행렬에 행렬식의 부호를 곱한 것이라 0으로 나누는
// 일이 없다.
constexpr Vec3 TransformBakeNormal(const BakeTransform& transform, const Vec3& normal,
                                   bool negativeDeterminant) noexcept {
    const Vec3 cofactor = Cross(transform.axisY, transform.axisZ) * normal.x +
                          Cross(transform.axisZ, transform.axisX) * normal.y +
                          Cross(transform.axisX, transform.axisY) * normal.z;
    return negativeDeterminant ? -cofactor : cofactor;
}

// 장면 위치 셋의 앞면 쪽 벡터다(길이는 넓이의 두 배). 렌더 메시의 앞면은 Cross(c − a, b − a)
// 쪽이다(UE MeshDescription.cpp:1311). 음수 행렬식 변환은 감김을 뒤집으므로 부호를 되돌린다.
constexpr Vec3d BakeTriangleFront(const Vec3& a, const Vec3& b, const Vec3& c,
                                  bool negativeDeterminant) noexcept {
    const Vec3d origin(a);
    const Vec3d front = Cross(Vec3d(c) - origin, Vec3d(b) - origin);
    return negativeDeterminant ? -front : front;
}

// 무게중심 좌표(b·c의 몫)로 섞은 값이다.
constexpr Vec3 BlendBakeTriangle(const Vec3& a, const Vec3& b, const Vec3& c, float weightB,
                                 float weightC) noexcept {
    return a * (1.0f - weightB - weightC) + b * weightB + c * weightC;
}

constexpr bool HasBakeInstanceFlag(const BakeInstance& instance, BakeInstanceFlags flag) noexcept {
    return (instance.flags & BakeInstanceFlagBit(flag)) != 0;
}

// 보간한 shading 법선이다. 길이가 0이거나 기하 법선의 반대쪽이면 기하 법선을 쓴다.
//
// 인자: geometricNormal은 앞면 쪽 단위 벡터, triangle은 메시 삼각형 번호다.
inline Vec3 BakeShadingNormal(const BakeMesh& mesh, const BakeInstance& instance, uint32 triangle,
                              float weightB, float weightC, const Vec3& geometricNormal) noexcept {
    const usize first = static_cast<usize>(triangle) * 3;
    const Vec3 local =
        BlendBakeTriangle(mesh.normals[mesh.indices[first]], mesh.normals[mesh.indices[first + 1]],
                          mesh.normals[mesh.indices[first + 2]], weightB, weightC);
    const bool mirrored = HasBakeInstanceFlag(instance, BakeInstanceFlags::NegativeDeterminant);
    const Vec3 normal =
        TransformBakeNormal(instance.localToWorld, local, mirrored).NormalizedOr(geometricNormal);
    return Dot(normal, geometricNormal) > 0.0f ? normal : geometricNormal;
}

} // namespace rocks::ignis
