#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <PlumeVm/PlumeVmExternal.h>

// 메시 포트(StaticMesh·SkeletalMesh) VM 함수가 같이 쓰는 출력·변환 도구다
// (Docs/Design/Plume/09-DataPorts/09.20.7-Pu8g3StaticMeshFunctions.ko.md 공통 규칙,
// 09.21.6-Pu8g4SkeletalMeshFunctions.ko.md 공통 — UE FNDITransformHandler·FNDITangentBasis).
namespace rocks::plume_port_vm {

// VM bool 표현이다(참 = 모든 비트).
inline constexpr int32 VmTrue = -1;
inline constexpr int32 VmFalse = 0;

// 변환 길이다: 로컬(아무것도 바꾸지 않음)과 World(transform·역전치·회전·scale).
enum class Space : uint8 {
    Local,
    World,
};

// UE GetUnsafeNormal3: 길이 0이면 NaN이다(따름).
inline Vec3 UnsafeNormal(const Vec3& value) noexcept {
    const float scale =
        1.0f / math::Sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
    return Vec3(value.x * scale, value.y * scale, value.z * scale);
}

// UE SMALL_NUMBER다(GetSafeNormal 문턱).
inline constexpr float SafeNormalTolerance = 1.0e-8f;

// UE GetSafeNormal: 길이 제곱이 1이면 그대로, SMALL_NUMBER보다 작으면 0이다.
inline Vec3 SafeNormal(const Vec3& vector) noexcept {
    const float squareSum = vector.x * vector.x + vector.y * vector.y + vector.z * vector.z;
    if (squareSum == 1.0f) {
        return vector;
    }

    if (squareSum < SafeNormalTolerance) {
        return Vec3::Zero();
    }

    const float scale = 1.0f / math::Sqrt(squareSum);
    return Vec3(vector.x * scale, vector.y * scale, vector.z * scale);
}

// 지금(previous 거짓)·이전 변환으로 바꾸는 handler다(UE FNDITransformHandler·Noop). State는
// transform·transformInverseTransposed·rotation·scale과 그 prev 칸을 가진 포트 인스턴스 값이다.
template <typename State>
struct TransformHandler {
    const State* state;
    Space space;

    Vec3 Position(const Vec3& value, bool previous = false) const noexcept {
        if (space == Space::Local) {
            return value;
        }

        return (previous ? state->prevTransform : state->transform).TransformPoint(value);
    }

    Vec3 UnitVector(const Vec3& value, bool previous = false) const noexcept {
        if (space == Space::Local) {
            return value;
        }

        const Mat4& matrix =
            previous ? state->prevTransformInverseTransposed : state->transformInverseTransposed;
        return UnsafeNormal(matrix.TransformVector(value));
    }

    // 크기다: 크기 ⊙ scale(9.20.7절·9.21.6절 — UE는 방향 변환, 고침 PUD349·PUD368 (z)).
    Vec3 Scale(const Vec3& value, bool previous = false) const noexcept {
        if (space == Space::Local) {
            return value;
        }

        const Vec3& scale = previous ? state->prevScale : state->scale;
        return Vec3(value.x * scale.x, value.y * scale.y, value.z * scale.z);
    }

    Quat Rotation(const Quat& value, bool previous = false) const noexcept {
        if (space == Space::Local) {
            return value;
        }

        return (previous ? state->prevRotation : state->rotation) * value;
    }
};

// 행마다 출력 0에 count를 둔다(수 함수들).
inline ErrorCode CountRows(const PlumeVmExternalContext& context, int32 count) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, count);
    }

    return ErrorCode::None;
}

inline int32 ClampIndex(int32 value, int32 count) noexcept {
    return value < 0 ? 0 : (value > count - 1 ? count - 1 : value);
}

inline Vec3 InputVec3(const PlumeVmExternalContext& context, uint32 input, int32 row) noexcept {
    return Vec3(context.InputFloat(input, row), context.InputFloat(input + 1, row),
                context.InputFloat(input + 2, row));
}

inline void SetVec2(const PlumeVmExternalContext& context, uint32 output, int32 row,
                    const Vec2& value) noexcept {
    context.SetOutputFloat(output, row, value.x);
    context.SetOutputFloat(output + 1, row, value.y);
}

inline void SetVec3(const PlumeVmExternalContext& context, uint32 output, int32 row,
                    const Vec3& value) noexcept {
    context.SetOutputFloat(output, row, value.x);
    context.SetOutputFloat(output + 1, row, value.y);
    context.SetOutputFloat(output + 2, row, value.z);
}

inline void SetQuat(const PlumeVmExternalContext& context, uint32 output, int32 row,
                    const Quat& value) noexcept {
    context.SetOutputFloat(output, row, value.x);
    context.SetOutputFloat(output + 1, row, value.y);
    context.SetOutputFloat(output + 2, row, value.z);
    context.SetOutputFloat(output + 3, row, value.w);
}

inline void SetColor(const PlumeVmExternalContext& context, uint32 output, int32 row,
                     const LinearColor& value) noexcept {
    context.SetOutputFloat(output, row, value.r);
    context.SetOutputFloat(output + 1, row, value.g);
    context.SetOutputFloat(output + 2, row, value.b);
    context.SetOutputFloat(output + 3, row, value.a);
}

inline void SetBool(const PlumeVmExternalContext& context, uint32 output, int32 row,
                    bool value) noexcept {
    context.SetOutputInt(output, row, value ? VmTrue : VmFalse);
}

// 표면 출력 다섯(Position·Velocity·Normal·Bitangent·Tangent — 15 성분)이다.
struct Surface {
    Vec3 position;
    Vec3 velocity;
    Vec3 normal;
    Vec3 bitangent;
    Vec3 tangent;
};

inline void SetSurface(const PlumeVmExternalContext& context, int32 row,
                       const Surface& value) noexcept {
    SetVec3(context, 0, row, value.position);
    SetVec3(context, 3, row, value.velocity);
    SetVec3(context, 6, row, value.normal);
    SetVec3(context, 9, row, value.bitangent);
    SetVec3(context, 12, row, value.tangent);
}

// 정점 접선 기저다(X 접선·Y binormal·Z 법선 — UE VertexTangentX·Y·Z).
struct Basis {
    Vec3 x;
    Vec3 y;
    Vec3 z;
};

// UE FNDITangentBasis::TransformAndEnsureValid: |Y|² ≤ 0.001이면 단위축으로 바꾼 뒤 단위 벡터 변환.
template <typename State>
Basis TransformAndEnsureValid(const TransformHandler<State>& handler, Basis basis,
                              bool previous = false) noexcept {
    if (basis.y.LengthSquared() <= 0.001f) {
        basis.x = Vec3(1.0f, 0.0f, 0.0f);
        basis.y = Vec3(0.0f, 1.0f, 0.0f);
        basis.z = Vec3(0.0f, 0.0f, 1.0f);
    }

    basis.x = handler.UnitVector(basis.x, previous);
    basis.y = handler.UnitVector(basis.y, previous);
    basis.z = handler.UnitVector(basis.z, previous);
    return basis;
}

// 세 정점 값의 무게중심 합이다(UE a·b.X + b·b.Y + c·b.Z 차례).
inline Vec3 Barycentric(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& bary) noexcept {
    Vec3 value = a * bary.x;
    value = value + b * bary.y;
    value = value + c * bary.z;
    return value;
}

} // namespace rocks::plume_port_vm
