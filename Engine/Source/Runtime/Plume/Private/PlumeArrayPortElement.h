#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/Memory.h>
#include <Plume/PlumeParticleId.h>
#include <PlumeVm/PlumeVmExternal.h>

// 배열 포트 원소 타입마다의 VM 성분 읽기·쓰기와 기본값이다(Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.1·9.13.2절 — UE NiagaraDataInterfaceArrayImplHelpers.h).
// Components는 Plume 타입 layout 성분 수(float 1·vec2 2·vec3·position 3·vec4·color·quat 4·matrix
// 16·int·bool 1·id 2)이고, first는 그 원소 값의 첫 VM 입력·출력 번호다(입력과 출력은 번호 공간이
// 따로다). 성분은 float와 int 가운데 한 종류만 쓴다.
namespace rocks::detail {

// VM bool 표현이다(5장 — 참 = 모든 비트, 거짓 = 0).
inline constexpr int32 PlumeArrayVmTrue = -1;
inline constexpr int32 PlumeArrayVmFalse = 0;

template <typename T>
struct PlumeArrayElement;

// float 성분 count개를 읽고 쓴다(벡터·색·quaternion·행렬이 같은 꼴).
template <typename T, uint32 Count>
struct PlumeArrayFloatElement {
    static constexpr uint32 Components = Count;

    static T Read(const PlumeVmExternalContext& context, uint32 first, int32 row) noexcept {
        float values[Count] = {};
        for (uint32 component = 0; component < Count; ++component) {
            values[component] = context.InputFloat(first + component, row);
        }

        T value;
        static_assert(sizeof(T) == sizeof(values), "a float element has no padding");
        platform::MemoryCopy(&value, values, sizeof(values));
        return value;
    }

    static void Write(const PlumeVmExternalContext& context, uint32 first, int32 row,
                      const T& value) noexcept {
        float values[Count] = {};
        platform::MemoryCopy(values, &value, sizeof(values));
        for (uint32 component = 0; component < Count; ++component) {
            context.SetOutputFloat(first + component, row, values[component]);
        }
    }

    // GPU 포트 데이터 bit다(Write와 같은 차례의 float bit — 08.30.2절).
    static void GpuBits(const T& value, uint32* out) noexcept {
        static_assert(sizeof(T) == sizeof(uint32) * Count, "a float element has no padding");
        platform::MemoryCopy(out, &value, sizeof(T));
    }
};

template <>
struct PlumeArrayElement<float> : PlumeArrayFloatElement<float, 1> {
    static constexpr float Default() noexcept {
        return 0.0f;
    }
};

template <>
struct PlumeArrayElement<Vec2> : PlumeArrayFloatElement<Vec2, 2> {
    static constexpr Vec2 Default() noexcept {
        return Vec2(0.0f, 0.0f);
    }
};

template <>
struct PlumeArrayElement<Vec3> : PlumeArrayFloatElement<Vec3, 3> {
    static constexpr Vec3 Default() noexcept {
        return Vec3(0.0f, 0.0f, 0.0f);
    }
};

template <>
struct PlumeArrayElement<Vec4> : PlumeArrayFloatElement<Vec4, 4> {
    static constexpr Vec4 Default() noexcept {
        return Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    }
};

// UE FLinearColor::White.
template <>
struct PlumeArrayElement<LinearColor> : PlumeArrayFloatElement<LinearColor, 4> {
    static constexpr LinearColor Default() noexcept {
        return LinearColor(1.0f, 1.0f, 1.0f, 1.0f);
    }
};

// UE FQuat4f::Identity.
template <>
struct PlumeArrayElement<Quat> : PlumeArrayFloatElement<Quat, 4> {
    static constexpr Quat Default() noexcept {
        return Quat(0.0f, 0.0f, 0.0f, 1.0f);
    }
};

// UE FMatrix44f::Identity(행 우선 16 성분 — Plume 타입 matrix 차례).
template <>
struct PlumeArrayElement<Mat4> : PlumeArrayFloatElement<Mat4, 16> {
    static constexpr Mat4 Default() noexcept {
        return Mat4::Identity();
    }
};

template <>
struct PlumeArrayElement<int32> {
    static constexpr uint32 Components = 1;

    static constexpr int32 Default() noexcept {
        return 0;
    }

    static int32 Read(const PlumeVmExternalContext& context, uint32 first, int32 row) noexcept {
        return context.InputInt(first, row);
    }

    static void Write(const PlumeVmExternalContext& context, uint32 first, int32 row,
                      int32 value) noexcept {
        context.SetOutputInt(first, row, value);
    }

    static void GpuBits(int32 value, uint32* out) noexcept {
        out[0] = static_cast<uint32>(value);
    }
};

// 쓰기는 int32의 아래 8 bit(UE (uint8) 변환), 읽기는 0–255다.
template <>
struct PlumeArrayElement<uint8> {
    static constexpr uint32 Components = 1;

    static constexpr uint8 Default() noexcept {
        return 0;
    }

    static uint8 Read(const PlumeVmExternalContext& context, uint32 first, int32 row) noexcept {
        return static_cast<uint8>(static_cast<uint32>(context.InputInt(first, row)));
    }

    static void Write(const PlumeVmExternalContext& context, uint32 first, int32 row,
                      uint8 value) noexcept {
        context.SetOutputInt(first, row, static_cast<int32>(value));
    }

    static void GpuBits(uint8 value, uint32* out) noexcept {
        out[0] = value;
    }
};

// 쓰기는 0이 아니면 참(UE FNiagaraBool::GetValue), 읽기는 VM bool이다.
template <>
struct PlumeArrayElement<bool> {
    static constexpr uint32 Components = 1;

    static constexpr bool Default() noexcept {
        return false;
    }

    static bool Read(const PlumeVmExternalContext& context, uint32 first, int32 row) noexcept {
        return context.InputInt(first, row) != PlumeArrayVmFalse;
    }

    static void Write(const PlumeVmExternalContext& context, uint32 first, int32 row,
                      bool value) noexcept {
        context.SetOutputInt(first, row, value ? PlumeArrayVmTrue : PlumeArrayVmFalse);
    }

    static void GpuBits(bool value, uint32* out) noexcept {
        out[0] = static_cast<uint32>(value ? PlumeArrayVmTrue : PlumeArrayVmFalse);
    }
};

// int 두 성분(index, acquireTag)이다. 기본은 (-1, -1)(UE FNiagaraID 기본).
template <>
struct PlumeArrayElement<PlumeParticleId> {
    static constexpr uint32 Components = 2;

    static constexpr PlumeParticleId Default() noexcept {
        return PlumeParticleId{.index = -1, .acquireTag = -1};
    }

    static PlumeParticleId Read(const PlumeVmExternalContext& context, uint32 first,
                                int32 row) noexcept {
        return PlumeParticleId{.index = context.InputInt(first, row),
                               .acquireTag = context.InputInt(first + 1, row)};
    }

    static void Write(const PlumeVmExternalContext& context, uint32 first, int32 row,
                      const PlumeParticleId& value) noexcept {
        context.SetOutputInt(first, row, value.index);
        context.SetOutputInt(first + 1, row, value.acquireTag);
    }

    static void GpuBits(const PlumeParticleId& value, uint32* out) noexcept {
        out[0] = static_cast<uint32>(value.index);
        out[1] = static_cast<uint32>(value.acquireTag);
    }
};

// 원소 비트가 같은가(PUD292 — float 성분은 비트로 비교한다: NaN도 같은 비트면 같고 +0·-0은
// 다르다). 원소 타입에는 채움 byte가 없다(위 static_assert·int·bool·id).
template <typename T>
bool PlumeSameArrayElementBits(const T& left, const T& right) noexcept {
    return platform::MemoryCompare(&left, &right, sizeof(T)) == 0;
}

} // namespace rocks::detail
