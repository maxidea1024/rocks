#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Plume/PlumeArrayPortKind.h>
#include <Plume/PlumeArrayPortValues.h>
#include <Plume/PlumeParticleId.h>
#include <Plume/PlumeUserPortView.h>

namespace rocks {

class FloatArrayPort;
class Vector2ArrayPort;
class VectorArrayPort;
class PositionArrayPort;
class Vector4ArrayPort;
class ColorArrayPort;
class QuatArrayPort;
class MatrixArrayPort;
class Int32ArrayPort;
class UInt8ArrayPort;
class BoolArrayPort;
class IdArrayPort;

// 배열 포트 class의 저장 원소 타입과 종류다(Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.6절). 포트 class 기준이다: Position과 Vector는 원소가 둘 다
// Vec3라 원소 타입으로는 class를 가를 수 없다.
//   using Element = PlumeArrayPortTraits<PositionArrayPort>::Element;   // Vec3(시뮬레이션 공간)
template <class Port>
struct PlumeArrayPortTraits;

template <typename E, PlumeArrayPortKind K>
struct PlumeArrayPortTraitsOf {
    using Element = E;
    static constexpr PlumeArrayPortKind Kind = K;
};

template <>
struct PlumeArrayPortTraits<FloatArrayPort>
    : PlumeArrayPortTraitsOf<float, PlumeArrayPortKind::Float> {};
template <>
struct PlumeArrayPortTraits<Vector2ArrayPort>
    : PlumeArrayPortTraitsOf<Vec2, PlumeArrayPortKind::Vector2> {};
template <>
struct PlumeArrayPortTraits<VectorArrayPort>
    : PlumeArrayPortTraitsOf<Vec3, PlumeArrayPortKind::Vector> {};
template <>
struct PlumeArrayPortTraits<PositionArrayPort>
    : PlumeArrayPortTraitsOf<Vec3, PlumeArrayPortKind::Position> {};
template <>
struct PlumeArrayPortTraits<Vector4ArrayPort>
    : PlumeArrayPortTraitsOf<Vec4, PlumeArrayPortKind::Vector4> {};
template <>
struct PlumeArrayPortTraits<ColorArrayPort>
    : PlumeArrayPortTraitsOf<LinearColor, PlumeArrayPortKind::Color> {};
template <>
struct PlumeArrayPortTraits<QuatArrayPort>
    : PlumeArrayPortTraitsOf<Quat, PlumeArrayPortKind::Quat> {};
template <>
struct PlumeArrayPortTraits<MatrixArrayPort>
    : PlumeArrayPortTraitsOf<Mat4, PlumeArrayPortKind::Matrix> {};
template <>
struct PlumeArrayPortTraits<Int32ArrayPort>
    : PlumeArrayPortTraitsOf<int32, PlumeArrayPortKind::Int32> {};
template <>
struct PlumeArrayPortTraits<UInt8ArrayPort>
    : PlumeArrayPortTraitsOf<uint8, PlumeArrayPortKind::UInt8> {};
template <>
struct PlumeArrayPortTraits<BoolArrayPort>
    : PlumeArrayPortTraitsOf<bool, PlumeArrayPortKind::Bool> {};
template <>
struct PlumeArrayPortTraits<IdArrayPort>
    : PlumeArrayPortTraitsOf<PlumeParticleId, PlumeArrayPortKind::Id> {};

// kind의 포트 class 리플렉션 타입이다.
ROCKS_PLUME_API TypeId PlumeArrayPortType(PlumeArrayPortKind kind) noexcept;

// 원소 하나의 byte 수다(PlumeArrayPortValues.data 걸음).
ROCKS_PLUME_API usize PlumeArrayPortElementSize(PlumeArrayPortKind kind) noexcept;

// 원소 기본값(PlumeArrayPortElementSize byte — 9.13.1절: Color 흰색, Quat·Matrix 단위, Id
// (-1, -1), 그 밖 0)이다. 게임 API가 배열을 늘릴 때 쓴다. 수명: 프로그램 끝까지 유효하다.
ROCKS_PLUME_API const void* PlumeArrayPortDefaultElement(PlumeArrayPortKind kind) noexcept;

// view 근원의 읽기 배열이다(수정 사본이 있으면 그것, 아니면 실행 객체 배열 — 9.13.3절).
// 오류: view.objectType이 kind의 class가 아니거나 runtime이 null이면 TypeMismatch.
ROCKS_PLUME_API Result<PlumeArrayPortValues>
PlumeReadArrayPortValues(const PlumeUserPortView& view, PlumeArrayPortKind kind) noexcept;

// PlumeReadArrayPortValues의 원소 타입 판이다.
//   auto user = instance.UserPortData(0);
//   auto colors = PlumeReadArrayPort<ColorArrayPort>(user.Value());   // Span<const LinearColor>
// 수명: PlumeArrayPortValues와 같다(바로 복사한다).
template <class Port>
Result<Span<const typename PlumeArrayPortTraits<Port>::Element>>
PlumeReadArrayPort(const PlumeUserPortView& view) noexcept {
    using Element = typename PlumeArrayPortTraits<Port>::Element;
    using SpanResult = Result<Span<const Element>>;
    auto values = PlumeReadArrayPortValues(view, PlumeArrayPortTraits<Port>::Kind);
    if (!values) {
        return SpanResult::Failure(values.Error());
    }

    return SpanResult::Success(Span<const Element>(static_cast<const Element*>(values.Value().data),
                                                   values.Value().count));
}

} // namespace rocks
