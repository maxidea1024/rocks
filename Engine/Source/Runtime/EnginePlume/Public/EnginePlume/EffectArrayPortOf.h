#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Plume/PlumeArrayPortTraits.h>

namespace rocks {

// 게임 API 원소 타입 T의 배열 포트 class다(Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.6절 — UE UNiagaraDataInterfaceArrayFunctionLibrary의 타입).
// Vec3는 VectorArrayPort다(PositionArrayPort는 SetEffectArrayPositions로 — 원소 타입이 같다).
// Matrix·PlumeParticleId는 없다(Matrix는 SetEffectArrayMatrices, Id는 UE 함수 라이브러리에 없다 —
// PUD293).
//   using Port = EffectArrayPortOf<LinearColor>::Port;   // ColorArrayPort
template <typename T>
struct EffectArrayPortOf;

template <class P>
struct EffectArrayPortIs {
    using Port = P;
};

template <>
struct EffectArrayPortOf<float> : EffectArrayPortIs<FloatArrayPort> {};
template <>
struct EffectArrayPortOf<Vec2> : EffectArrayPortIs<Vector2ArrayPort> {};
template <>
struct EffectArrayPortOf<Vec3> : EffectArrayPortIs<VectorArrayPort> {};
template <>
struct EffectArrayPortOf<Vec4> : EffectArrayPortIs<Vector4ArrayPort> {};
template <>
struct EffectArrayPortOf<LinearColor> : EffectArrayPortIs<ColorArrayPort> {};
template <>
struct EffectArrayPortOf<Quat> : EffectArrayPortIs<QuatArrayPort> {};
template <>
struct EffectArrayPortOf<int32> : EffectArrayPortIs<Int32ArrayPort> {};
template <>
struct EffectArrayPortOf<uint8> : EffectArrayPortIs<UInt8ArrayPort> {};
template <>
struct EffectArrayPortOf<bool> : EffectArrayPortIs<BoolArrayPort> {};

} // namespace rocks
