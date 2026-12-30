#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>

// 상자 + 구 bounds와 그 변환이다(UE FBoxSphereBounds — Core/Public/Math/BoxSphereBounds.h). World
// Component bounds와 렌더러 인스턴스 world bounds가 같이 쓴다(같은 식을 두 곳에 두지 않는다).
//
// 사용 예:
//   const BoxSphereBounds<double> local{Vec3d(0, 0, 50), Vec3d(50, 50, 50), 86.6};
//   const BoxSphereBounds<double> world = TransformBoxSphereBounds(local, localToWorld);
namespace rocks {

// 상자는 origin ± boxExtent, 구는 origin 중심 반지름 sphereRadius다(길이 단위는 호출자 — 엔진은
// cm).
template <typename T>
struct BoxSphereBounds {
    Vector3<T> origin;
    Vector3<T> boxExtent;
    T sphereRadius = 0;
};

// 옮긴 bounds의 구 반지름 규칙이다(UE 클래스마다 식이 다르다 — Docs/Design/EngineRuntime 24.3.6·
// 25.7절).
enum class BoundsSphereRule : uint8 {
    // min(R × 3×3 부분의 최대 열 길이, |새 extent|)(UE FBoxSphereBounds::TransformBy).
    TransformedSphere,
    // |새 extent|(UE FBoxSphereBounds(FBox::TransformBy) — 스플라인).
    BoxExtent
};

// bounds를 affine 행렬(행 벡터 규약 p·M)로 옮긴다(UE TBoxSphereBounds::TransformBy(FMatrix) —
// BoxSphereBounds.h:498과 같은 순서). 중심은 행렬로 옮기고, extent는 |E.x·행0| + |E.y·행1| +
// |E.z·행2|, 구 반지름은 rule을 따른다(TransformedSphere는 UE가 행 0–2의 성분별 제곱합 — 3×3
// 부분의 열 길이 제곱 — 의 최댓값을 쓴다). 입력 검사는 없다(NaN은 그대로 퍼진다).
template <typename T>
BoxSphereBounds<T>
TransformBoxSphereBounds(const BoxSphereBounds<T>& local, const Matrix4<T>& matrix,
                         BoundsSphereRule rule = BoundsSphereRule::TransformedSphere) noexcept {
    const Vector3<T> axisX = matrix.GetScaledAxis(0);
    const Vector3<T> axisY = matrix.GetScaledAxis(1);
    const Vector3<T> axisZ = matrix.GetScaledAxis(2);
    const auto translation = matrix.Row(3);
    BoxSphereBounds<T> result;
    result.origin = axisX * local.origin.x + axisY * local.origin.y + axisZ * local.origin.z +
                    Vector3<T>(translation.x, translation.y, translation.z);
    const Vector3<T> spanX = axisX * local.boxExtent.x;
    const Vector3<T> spanY = axisY * local.boxExtent.y;
    const Vector3<T> spanZ = axisZ * local.boxExtent.z;
    result.boxExtent = Vector3<T>(math::Abs(spanX.x) + math::Abs(spanY.x) + math::Abs(spanZ.x),
                                  math::Abs(spanX.y) + math::Abs(spanY.y) + math::Abs(spanZ.y),
                                  math::Abs(spanX.z) + math::Abs(spanY.z) + math::Abs(spanZ.z));
    if (rule == BoundsSphereRule::BoxExtent) {
        result.sphereRadius = result.boxExtent.Length();
        return result;
    }

    const Vector3<T> columnSquared(axisX.x * axisX.x + axisY.x * axisY.x + axisZ.x * axisZ.x,
                                   axisX.y * axisX.y + axisY.y * axisY.y + axisZ.y * axisZ.y,
                                   axisX.z * axisX.z + axisY.z * axisY.z + axisZ.z * axisZ.z);
    const T maxAxisSquared =
        math::Max(math::Max(columnSquared.x, columnSquared.y), columnSquared.z);
    // 비균일 scale에서는 box에서 얻은 구가 더 작다(UE 주석).
    result.sphereRadius =
        math::Min(math::Sqrt(maxAxisSquared) * local.sphereRadius, result.boxExtent.Length());
    return result;
}

// 두 bounds를 합친다(UE TBoxSphereBounds::operator+ — BoxSphereBounds.h:454와 같은 식). 상자는 두
// 상자를 감싸는 상자이고, 구 반지름은 min(|새 extent|, max(|a.origin − 새 origin| + a.반지름,
// |b.origin − 새 origin| + b.반지름))이다. 입력 검사는 없다.
template <typename T>
BoxSphereBounds<T> UnionBoxSphereBounds(const BoxSphereBounds<T>& a,
                                        const BoxSphereBounds<T>& b) noexcept {
    const Vector3<T> aMin = a.origin - a.boxExtent;
    const Vector3<T> aMax = a.origin + a.boxExtent;
    const Vector3<T> bMin = b.origin - b.boxExtent;
    const Vector3<T> bMax = b.origin + b.boxExtent;
    const Vector3<T> low(math::Min(aMin.x, bMin.x), math::Min(aMin.y, bMin.y),
                         math::Min(aMin.z, bMin.z));
    const Vector3<T> high(math::Max(aMax.x, bMax.x), math::Max(aMax.y, bMax.y),
                          math::Max(aMax.z, bMax.z));
    BoxSphereBounds<T> result;
    result.origin = (low + high) * static_cast<T>(0.5);
    result.boxExtent = (high - low) * static_cast<T>(0.5);
    result.sphereRadius = math::Min(
        result.boxExtent.Length(), math::Max((a.origin - result.origin).Length() + a.sphereRadius,
                                             (b.origin - result.origin).Length() + b.sphereRadius));
    return result;
}

} // namespace rocks
