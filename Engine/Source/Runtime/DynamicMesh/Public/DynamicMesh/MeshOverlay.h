#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <DynamicMesh/MeshOverlayBase.h>

namespace rocks {

namespace detail {

inline constexpr uint32 MaxMeshComponents = 4;

template <typename Value>
inline constexpr uint32 MeshComponentCount = 0;
template <>
inline constexpr uint32 MeshComponentCount<Vec2> = 2;
template <>
inline constexpr uint32 MeshComponentCount<Vec3> = 3;
template <>
inline constexpr uint32 MeshComponentCount<Vec4> = 4;

} // namespace detail

// 삼각형의 코너마다 두는 값의 층이다(UE TDynamicMeshOverlay). Value는 Vec2, Vec3, Vec4다. 이음매와
// 원소의 규칙은 MeshOverlayBase에 있다. MeshAttributes에서 얻는다.
//
// 사용 예(사각형 하나에 UV를 준다):
//   if (auto added = mesh.Attributes().SetUvLayerCount(1); !added) { return added; }
//   MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
//   uint32 elements[4];
//   for (uint32 i = 0; i < 4; ++i) {
//       auto added = uv.AddElement(corners[i]);
//       if (!added) { return Result<void>::Failure(added.Error()); }
//       elements[i] = added.Value();
//   }
//   (void)uv.SetTriangle(first, {elements[0], elements[1], elements[2]});
//   (void)uv.SetTriangle(second, {elements[0], elements[2], elements[3]});
template <typename Value>
class MeshOverlay final : public MeshOverlayBase {
    static constexpr uint32 ComponentCount = detail::MeshComponentCount<Value>;
    static_assert(ComponentCount != 0, "MeshOverlay supports Vec2, Vec3 and Vec4");

public:
    MeshOverlay(MeshLayerKey, Allocator& allocator, MeshOverlayBlend blend) noexcept
        : MeshOverlayBase(allocator, ComponentCount, blend) {
    }

    // 없는 원소면 프로세스를 끝낸다.
    Value GetValue(uint32 element) const noexcept {
        const float* values = Components(element);
        if constexpr (ComponentCount == 2) {
            return Value(values[0], values[1]);
        } else if constexpr (ComponentCount == 3) {
            return Value(values[0], values[1], values[2]);
        } else {
            return Value(values[0], values[1], values[2], values[3]);
        }
    }

    // 아직 쓰지 않는 원소를 더한다. SetTriangle로 쓴다. 오류: 유한하지 않은 값은 InvalidArgument,
    // 그 밖은 OutOfMemory·CapacityExceeded다.
    Result<uint32> AddElement(const Value& value) noexcept {
        float values[detail::MaxMeshComponents];
        Store(value, values);
        return AddComponents(values);
    }

    // 거부: NotAnElement, InvalidValue(유한하지 않은 값).
    MeshEditStatus SetValue(uint32 element, const Value& value) noexcept {
        float values[detail::MaxMeshComponents];
        Store(value, values);
        return SetComponents(element, values);
    }

private:
    static void Store(const Value& value, float (&values)[detail::MaxMeshComponents]) noexcept {
        values[0] = value.x;
        values[1] = value.y;
        if constexpr (ComponentCount >= 3) {
            values[2] = value.z;
        }

        if constexpr (ComponentCount >= 4) {
            values[3] = value.w;
        }
    }
};

using MeshUvOverlay = MeshOverlay<Vec2>;
using MeshNormalOverlay = MeshOverlay<Vec3>;
// xyz는 접선, w는 종법선의 부호(1 또는 -1)다.
using MeshTangentOverlay = MeshOverlay<Vec4>;
// 선형 색이다.
using MeshColorOverlay = MeshOverlay<Vec4>;

} // namespace rocks
