#pragma once

#include "EnginePlumeStaticMeshScene.h"

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>

// StaticMesh 함수 시험의 기준
// 식이다(Docs/Design/Plume/09-DataPorts/09.20.10-Pu8g3EditorTestsDecisions.ko.md PUD358): 9.20.7절
// 뜻을 double로 따로 옮긴다(포트 구현 코드를 부르지 않는다). 메시 값은 정점 창 (Mesh 모듈 — 그
// 시험이 따로 본다)에서 읽는다. 비교는 경우의 가장 큰 성분 크기의 4 ulp다.
namespace rocks::engine_plume_static_mesh_test {

inline constexpr uint32 ReferenceUlps = 4;

inline Vec3d ToDouble(const Vec3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

// UE FTransform::TransformPosition: R(s ⊙ p) + t.
inline Vec3d RefPoint(const Transform& transform, const Vec3d& point) noexcept {
    const Vec3d scaled(point.x * transform.scale.x, point.y * transform.scale.y,
                       point.z * transform.scale.z);
    return transform.rotation.RotateVector(scaled) + transform.translation;
}

// |s| ≤ 1e−8이면 0인 역수다(UE GetSafeScaleReciprocal).
inline double SafeReciprocal(double value) noexcept {
    return math::Abs(value) <= 1e-8 ? 0.0 : 1.0 / value;
}

// 법선 변환(역행렬의 전치)이다: R(v ⊙ s⁻¹). 정규화하지 않는다.
inline Vec3d RefNormalVector(const Transform& transform, const Vec3d& vector) noexcept {
    const Vec3d scaled(vector.x * SafeReciprocal(transform.scale.x),
                       vector.y * SafeReciprocal(transform.scale.y),
                       vector.z * SafeReciprocal(transform.scale.z));
    return transform.rotation.RotateVector(scaled);
}

// 단위 벡터 변환이다(법선 변환 뒤 정규화 — 길이 0이면 0 벡터로 둔다. 시험은 그 경우를 쓰지 않는다).
inline Vec3d RefUnit(const Transform& transform, const Vec3d& vector) noexcept {
    const Vec3d value = RefNormalVector(transform, vector);
    const double length = math::Sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
    return length > 0.0 ? Vec3d(value.x / length, value.y / length, value.z / length) : value;
}

inline Vec3d RefLerp(const Vec3d& a, const Vec3d& b, double t) noexcept {
    return Vec3d(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}

inline Vec3d RefBary(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& bary) noexcept {
    return Vec3d(a.x * bary.x + b.x * bary.y + c.x * bary.z,
                 a.y * bary.x + b.y * bary.y + c.y * bary.z,
                 a.z * bary.x + b.z * bary.y + c.z * bary.z);
}

// sRGB 8비트 → 선형(UE FLinearColor(FColor) — sRGBToLinearTable은 이 식의 float 값이다).
inline double RefSrgb(uint8 value) noexcept {
    const double c = static_cast<double>(value) / 255.0;
    return c <= 0.04045 ? c / 12.92 : platform::PlatformMath::Pow((c + 0.055) / 1.055, 2.4);
}

// 정점 접선 기저다(X 접선·Y = sign × (Z × X)·Z 법선 — 9.20.7절).
struct RefBasis {
    Vec3d x;
    Vec3d y;
    Vec3d z;
};

inline RefBasis RefVertexBasis(const StaticMeshLodVertices& lod, uint32 vertex) noexcept {
    const Vec3d x = ToDouble(lod.Tangent(vertex));
    const Vec3d z = ToDouble(lod.Normal(vertex));
    const double sign = lod.BinormalSign(vertex);
    const Vec3d cross(z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x);
    return RefBasis{x, Vec3d(cross.x * sign, cross.y * sign, cross.z * sign), z};
}

// UE TransformAndEnsureValid: |Y|² ≤ 0.001이면 단위축, 각 축은 단위 벡터 변환.
inline RefBasis RefEnsureValid(const Transform& transform, RefBasis basis) noexcept {
    const double length = basis.y.x * basis.y.x + basis.y.y * basis.y.y + basis.y.z * basis.y.z;
    if (length <= 0.001) {
        basis = RefBasis{Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    }

    return RefBasis{RefUnit(transform, basis.x), RefUnit(transform, basis.y),
                    RefUnit(transform, basis.z)};
}

inline float UlpAt(double magnitude) noexcept {
    const float value = static_cast<float>(magnitude);
    if (!(value > 0.0f)) {
        return 0.0f;
    }

    return BitsFloat(FloatBits(value) + 1) - value;
}

// actual 성분 count개가 expected와 경우 크기(magnitude)의 4 ulp 안에서 같은가.
inline bool NearAll(const float* actual, const double* expected, uint32 count,
                    double magnitude) noexcept {
    const double tolerance = static_cast<double>(UlpAt(magnitude)) * ReferenceUlps;
    for (uint32 index = 0; index < count; ++index) {
        if (!(math::Abs(static_cast<double>(actual[index]) - expected[index]) <= tolerance)) {
            return false;
        }
    }

    return true;
}

inline double MaxAbs(const double* values, uint32 count) noexcept {
    double largest = 0.0;
    for (uint32 index = 0; index < count; ++index) {
        largest = math::Max(largest, math::Abs(values[index]));
    }

    return largest;
}

// 결과 row 행의 float 성분 [first, first + count)가 expected와 같은가(크기는 expected 전체).
inline bool RowNear(const SceneVmResult& result, int32 row, uint32 first, const double* expected,
                    uint32 count) noexcept {
    if (!result.ran || first + count > result.outputs) {
        return false;
    }

    float actual[SceneVmMaxComponents] = {};
    for (uint32 index = 0; index < count; ++index) {
        actual[index] = result.Float(row, first + index);
    }

    return NearAll(actual, expected, count, MaxAbs(expected, count));
}

// 표면 출력 다섯(위치·속도·법선·bitangent·tangent)의 기대값이다.
struct RefSurface {
    Vec3d position;
    Vec3d velocity;
    RefBasis basis;

    void Fill(double* out) const noexcept {
        const Vec3d values[] = {position, velocity, basis.z, basis.y, basis.x};
        for (uint32 index = 0; index < 5; ++index) {
            out[index * 3] = values[index].x;
            out[index * 3 + 1] = values[index].y;
            out[index * 3 + 2] = values[index].z;
        }
    }
};

inline bool SurfaceNear(const SceneVmResult& result, int32 row, uint32 first,
                        const RefSurface& expected) noexcept {
    double values[15] = {};
    expected.Fill(values);
    return RowNear(result, row, first, values, 15);
}

} // namespace rocks::engine_plume_static_mesh_test
