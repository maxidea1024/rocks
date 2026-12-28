#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

namespace rocks {

struct DebugDrawPortInstanceData;

// DebugDrawPort의 선 더하기와 도형 선 만들기다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.5·9.19.6절 — UE FNDIDebugDrawInstanceData_GameThread
// AddLine·Add*, NiagaraDataInterfaceDebugDraw.cpp 41–425). 식과 차례는 UE와 같다(float 계산, 각은
// 2π/s 누적 등). 모든 선은 state.lines에 시뮬레이션 좌표로 들어가고 상한(maxLines)을 선마다 본다.
// 스레드: 인스턴스 데이터를 쓰는 한 스레드(즉시 함수는 RequiresSerial, 지속 도형은 뒤 tick).
namespace debug_draw_lines {

// 선 하나를 더한다(상한·색 묶기 — 9.19.5절). 할당 실패면 그 선을 버리고 경고를 초기화마다 한 번
// 남긴다.
void AddLine(DebugDrawPortInstanceData& state, const Vec3& start, const Vec3& end,
             const LinearColor& color) noexcept;
void AddSphere(DebugDrawPortInstanceData& state, const Vec3& location, const Vec3& radius,
               const Quat& axisRotator, const Quat& worldRotate, const Vec3& worldScale,
               int32 segments, bool hemiX, bool hemiY, bool hemiZ,
               const LinearColor& color) noexcept;
void AddBox(DebugDrawPortInstanceData& state, const Vec3& location, const Quat& rotation,
            const Vec3& extents, const Quat& worldRotate, const Vec3& worldScale,
            const LinearColor& color) noexcept;
void AddCircle(DebugDrawPortInstanceData& state, const Vec3& location, const Vec3& xAxis,
               const Vec3& yAxis, float scale, int32 segments, const LinearColor& color) noexcept;
void AddRectangle(DebugDrawPortInstanceData& state, const Vec3& location, const Vec3& xAxis,
                  const Vec3& yAxis, const Vec2& extents, int32 segmentsX, int32 segmentsY,
                  const LinearColor& color, bool unbounded) noexcept;
void AddCylinder(DebugDrawPortInstanceData& state, const Vec3& location, const Quat& rotation,
                 float height, float radius, int32 heightSegments, int32 radiusSegments,
                 const LinearColor& color, bool hemiXDraw, bool hemiYDraw,
                 const Vec3& nonUniformScale, bool centerVertically) noexcept;
void AddCone(DebugDrawPortInstanceData& state, const Vec3& location, const Quat& rotation,
             float height, float radiusTop, float radiusBottom, int32 heightSegments,
             int32 radiusSegments, const LinearColor& color, const Vec3& nonUniformScale,
             bool centerVertically) noexcept;
void AddTorus(DebugDrawPortInstanceData& state, const Vec3& location, const Vec3& axis,
              float majorRadius, float minorRadius, int32 majorSegments, int32 minorSegments,
              const LinearColor& color) noexcept;
void AddCoordinateSystem(DebugDrawPortInstanceData& state, const Vec3& location,
                         const Quat& rotation, float scale) noexcept;
void AddGrid2D(DebugDrawPortInstanceData& state, const Vec3& center, const Quat& rotation,
               const Vec2& extents, int32 cellsX, int32 cellsY, const LinearColor& color) noexcept;
void AddGrid3D(DebugDrawPortInstanceData& state, const Vec3& center, const Quat& rotation,
               const Vec3& extents, int32 cellsX, int32 cellsY, int32 cellsZ,
               const LinearColor& color) noexcept;

// 할당 실패로 선을 버렸다는 Warning을 초기화마다 한 번 남긴다(warnedOutOfMemory — PUD337).
void WarnOutOfMemory(DebugDrawPortInstanceData& state) noexcept;

// UE FQuat4f::FindBetweenNormals·FindBetweenVectors(UnrealMath.cpp 1402–1452 — 정규화는 UE
// Normalize: 제곱 합이 SMALL_NUMBER보다 작으면 단위)와 FVector3f::GetSafeNormal이다. Core 식과
// 차이(정규화 문턱)를 두지 않으려고 UE 식을 그대로 둔다.
Quat FindBetweenNormals(const Vec3& a, const Vec3& b) noexcept;
Quat FindBetweenVectors(const Vec3& a, const Vec3& b) noexcept;
Vec3 SafeNormal(const Vec3& vector) noexcept;

} // namespace debug_draw_lines

} // namespace rocks
