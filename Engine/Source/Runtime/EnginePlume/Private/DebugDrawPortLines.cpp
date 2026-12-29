#include "DebugDrawPortLines.h"

#include "DebugDrawPortInstanceData.h"
#include "EnginePlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Plume/PlumeSystemInstance.h>

// DebugDrawPort 도형 선 만들기다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.6절 — UE NiagaraDataInterfaceDebugDraw.cpp 41–425의 식 차례 그대로).
namespace rocks::debug_draw_lines {

namespace {

// UE UE_PI(float)다.
constexpr float DebugDrawPi = 3.1415926535897932f;
// UE SMALL_NUMBER다(Normalize·GetSafeNormal 문턱).
constexpr float DebugDrawSmallNumber = 1.0e-8f;
// UE FindBetween_Helper의 반대 방향 문턱이다.
constexpr float DebugDrawOppositeThreshold = 1.0e-6f;
constexpr float DebugDrawColorScale = 255.0f;
constexpr uint32 DebugDrawRedShift = 24;
constexpr uint32 DebugDrawGreenShift = 16;
constexpr uint32 DebugDrawBlueShift = 8;
// 사각형 칸 범위(UE AddRectangle — unbounded는 아래 2)다.
constexpr int32 RectangleMinSegments = 1;
constexpr int32 RectangleUnboundedMinSegments = 2;
constexpr int32 RectangleMaxSegments = 16;
// 원뿔 칸 범위(UE AddCone)다.
constexpr int32 ConeMinHeightSegments = 2;
constexpr int32 ConeMinRadiusSegments = 3;
constexpr int32 ConeMaxSegments = 32;
// 원환 칸 범위(UE AddTorus)다.
constexpr int32 TorusMinSegments = 3;
constexpr int32 TorusMaxSegments = 32;

// UE FMath::Clamp(c, 0, 1): c < 0 ? 0 : (c < 1 ? c : 1) — NaN은 1이다.
float ClampUnit(float value) noexcept {
    return value < 0.0f ? 0.0f : (value < 1.0f ? value : 1.0f);
}

uint32 PackChannel(float value, uint32 shift) noexcept {
    return static_cast<uint32>(ClampUnit(value) * DebugDrawColorScale) << shift;
}

int32 ClampSegments(int32 value, int32 minimum, int32 maximum) noexcept {
    return value < minimum ? minimum : (value < maximum ? value : maximum);
}

// UE TQuat::Normalize(스칼라 식): 제곱 합이 문턱 이상이면 1 / sqrt를 곱하고, 아니면(NaN 포함)
// 단위다.
Quat NormalizeLikeUe(const Quat& value) noexcept {
    const float squareSum =
        value.x * value.x + value.y * value.y + value.z * value.z + value.w * value.w;
    if (squareSum >= DebugDrawSmallNumber) {
        const float scale = 1.0f / math::Sqrt(squareSum);
        return Quat(value.x * scale, value.y * scale, value.z * scale, value.w * scale);
    }

    return Quat::Identity();
}

Quat FindBetween(const Vec3& a, const Vec3& b, float normAB) noexcept {
    float w = normAB + Dot(a, b);
    Quat result;
    if (w >= DebugDrawOppositeThreshold * normAB) {
        result = Quat(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, w);
    } else {
        // 반대 방향이면 a에 직교하는 축으로 돈다.
        w = 0.0f;
        const float x = math::Abs(a.x);
        const float y = math::Abs(a.y);
        const float z = math::Abs(a.z);
        const Vec3 basis = (x > y && x > z) ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(-1.0f, -0.0f, -0.0f);
        result = Quat(a.y * basis.z - a.z * basis.y, a.z * basis.x - a.x * basis.z,
                      a.x * basis.y - a.y * basis.x, w);
    }

    return NormalizeLikeUe(result);
}

// UE FTransform3f::SetComponents(rotation, 0, scale).TransformVector(v) = R(scale · v).
Vec3 TransformVector(const Quat& rotation, const Vec3& scale, const Vec3& vector) noexcept {
    return rotation.RotateVector(scale * vector);
}

// UE Lerp(v, |v|, mask)에서 mask 성분이 0·1뿐이면 성분을 고르는 것과 같다(v + (|v| − v)는 |v|와
// 같다).
Vec3 HemiMask(const Vec3& value, bool maskX, bool maskY, bool maskZ) noexcept {
    const Vec3 absolute = value.GetAbs();
    return Vec3(maskX ? absolute.x : value.x, maskY ? absolute.y : value.y,
                maskZ ? absolute.z : value.z);
}

} // namespace

void WarnOutOfMemory(DebugDrawPortInstanceData& state) noexcept {
    if (state.warnedOutOfMemory) {
        return;
    }

    state.warnedOutOfMemory = true;
    Log::Warning(LogEnginePlume,
                 "Plume port DebugDrawPort of system {System} dropped debug lines: out of memory",
                 state.instance->SystemName());
}

Quat FindBetweenNormals(const Vec3& a, const Vec3& b) noexcept {
    return FindBetween(a, b, 1.0f);
}

Quat FindBetweenVectors(const Vec3& a, const Vec3& b) noexcept {
    return FindBetween(a, b, math::Sqrt(a.LengthSquared() * b.LengthSquared()));
}

Vec3 SafeNormal(const Vec3& vector) noexcept {
    const float squareSum = vector.x * vector.x + vector.y * vector.y + vector.z * vector.z;
    if (squareSum == 1.0f) {
        return vector;
    }

    if (squareSum < DebugDrawSmallNumber) {
        return Vec3::Zero();
    }

    const float scale = 1.0f / math::Sqrt(squareSum);
    return Vec3(vector.x * scale, vector.y * scale, vector.z * scale);
}

void AddLine(DebugDrawPortInstanceData& state, const Vec3& start, const Vec3& end,
             const LinearColor& color) noexcept {
    if (state.maxLines != 0 && state.lines.Size() >= state.maxLines) {
        return;
    }

    DebugDrawPortLine line;
    line.start = start;
    line.end = end;
    line.color = PackChannel(color.r, DebugDrawRedShift) |
                 PackChannel(color.g, DebugDrawGreenShift) |
                 PackChannel(color.b, DebugDrawBlueShift) | PackChannel(color.a, 0);
    if (auto pushed = state.lines.TryPushBack(line); !pushed) {
        WarnOutOfMemory(state);
    }
}

void AddSphere(DebugDrawPortInstanceData& state, const Vec3& location, const Vec3& radius,
               const Quat& axisRotator, const Quat& worldRotate, const Vec3& worldScale,
               int32 segments, bool hemiX, bool hemiY, bool hemiZ,
               const LinearColor& color) noexcept {
    const float increment = 2.0f * DebugDrawPi / static_cast<float>(segments);
    float ux = 0.0f;
    float sinX0 = math::Sin(ux);
    float cosX0 = math::Cos(ux);
    // hemi가 참이면 그 축은 온 구다(mask 0 — 9.19.6절).
    for (int32 x = 0; x < segments; ++x) {
        ux += increment;
        const float sinX1 = math::Sin(ux);
        const float cosX1 = math::Cos(ux);
        float uy = 0.0f;
        float sinY0 = math::Sin(uy);
        float cosY0 = math::Cos(uy);
        for (int32 y = 0; y < segments; ++y) {
            uy += increment;
            const float sinY1 = math::Sin(uy);
            const float cosY1 = math::Cos(uy);
            Vec3 a(cosX0 * cosY0, sinY0, sinX0 * cosY0);
            Vec3 b(cosX1 * cosY0, sinY0, sinX1 * cosY0);
            Vec3 c(cosX0 * cosY1, sinY1, sinX0 * cosY1);
            a = HemiMask(a, !hemiX, !hemiY, !hemiZ) * radius;
            b = HemiMask(b, !hemiX, !hemiY, !hemiZ) * radius;
            c = HemiMask(c, !hemiX, !hemiY, !hemiZ) * radius;
            a = axisRotator.RotateVector(a);
            b = axisRotator.RotateVector(b);
            c = axisRotator.RotateVector(c);
            const Vec3 point0 = location + TransformVector(worldRotate, worldScale, a);
            const Vec3 point1 = location + TransformVector(worldRotate, worldScale, b);
            const Vec3 point2 = location + TransformVector(worldRotate, worldScale, c);
            AddLine(state, point0, point1, color);
            AddLine(state, point0, point2, color);
            sinY0 = sinY1;
            cosY0 = cosY1;
        }

        sinX0 = sinX1;
        cosX0 = cosX1;
    }
}

void AddBox(DebugDrawPortInstanceData& state, const Vec3& location, const Quat& rotation,
            const Vec3& extents, const Quat& worldRotate, const Vec3& worldScale,
            const LinearColor& color) noexcept {
    const auto corner = [&](float x, float y, float z) noexcept {
        return location +
               TransformVector(worldRotate, worldScale, rotation.RotateVector(Vec3(x, y, z)));
    };
    const Vec3 points[] = {
        corner(extents.x, extents.y, extents.z),    corner(-extents.x, extents.y, extents.z),
        corner(-extents.x, -extents.y, extents.z),  corner(extents.x, -extents.y, extents.z),
        corner(extents.x, extents.y, -extents.z),   corner(-extents.x, extents.y, -extents.z),
        corner(-extents.x, -extents.y, -extents.z), corner(extents.x, -extents.y, -extents.z),
    };
    // UE 선 차례: 위 고리, 아래 고리, 세로 넷.
    constexpr int32 BoxEdges[][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
                                     {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& edge : BoxEdges) {
        AddLine(state, points[edge[0]], points[edge[1]], color);
    }
}

void AddCircle(DebugDrawPortInstanceData& state, const Vec3& location, const Vec3& xAxis,
               const Vec3& yAxis, float scale, int32 segments, const LinearColor& color) noexcept {
    const Vec3 x = xAxis * scale;
    const Vec3 y = yAxis * scale;
    const float step = 2.0f * DebugDrawPi / static_cast<float>(segments);
    float u = 0.0f;
    Vec3 lastPoint = location + (x * math::Cos(u)) + (y * math::Sin(u));
    for (int32 index = 0; index < segments; ++index) {
        u += step;
        const Vec3 currentPoint = location + (x * math::Cos(u)) + (y * math::Sin(u));
        AddLine(state, lastPoint, currentPoint, color);
        lastPoint = currentPoint;
    }
}

void AddRectangle(DebugDrawPortInstanceData& state, const Vec3& location, const Vec3& xAxis,
                  const Vec3& yAxis, const Vec2& extents, int32 segmentsX, int32 segmentsY,
                  const LinearColor& color, bool unbounded) noexcept {
    const Vec3 xAxisNorm = SafeNormal(xAxis);
    const Vec3 yAxisNorm = SafeNormal(yAxis);
    const int32 minimum = unbounded ? RectangleUnboundedMinSegments : RectangleMinSegments;
    const int32 countX = ClampSegments(segmentsX, minimum, RectangleMaxSegments);
    const int32 countY = ClampSegments(segmentsY, minimum, RectangleMaxSegments);
    const Vec3 startPosition = location - ((xAxisNorm * extents.x) + (yAxisNorm * extents.y));
    const float stepXLength = (extents.x * 2.0f) / static_cast<float>(countX);
    const float stepYLength = (extents.y * 2.0f) / static_cast<float>(countY);
    const Vec3 stepX = xAxisNorm * stepXLength;
    const Vec3 stepY = yAxisNorm * stepYLength;
    const int32 lowerBound = unbounded ? 1 : 0;
    const int32 upperBoundX = unbounded ? math::Max(countX - 1, 1) : countX;
    const int32 upperBoundY = unbounded ? math::Max(countY - 1, 1) : countY;
    // Y방향 선을 먼저, X방향 선을 뒤에 긋는다(UE 차례).
    for (int32 index = lowerBound; index <= upperBoundX; ++index) {
        const Vec3 lineStart = startPosition + (stepX * static_cast<float>(index));
        const Vec3 lineEnd = lineStart + (stepY * static_cast<float>(countY));
        AddLine(state, lineStart, lineEnd, color);
    }

    for (int32 index = lowerBound; index <= upperBoundY; ++index) {
        const Vec3 lineStart = startPosition + (stepY * static_cast<float>(index));
        const Vec3 lineEnd = lineStart + (stepX * static_cast<float>(countX));
        AddLine(state, lineStart, lineEnd, color);
    }
}

void AddCylinder(DebugDrawPortInstanceData& state, const Vec3& location, const Quat& rotation,
                 float height, float radius, int32 heightSegments, int32 radiusSegments,
                 const LinearColor& color, bool hemiXDraw, bool hemiYDraw,
                 const Vec3& nonUniformScale, bool centerVertically) noexcept {
    if (heightSegments == 0 || radiusSegments == 0) {
        return;
    }

    const Vec3 zAxis(0.0f, 0.0f, 1.0f);
    const Vec3 xAxis(1.0f, 0.0f, 0.0f);
    const Vec3 yAxis(0.0f, 1.0f, 0.0f);
    const Vec3 heightVector = zAxis * height;
    const Vec3 halfHeightOffset = centerVertically ? heightVector * 0.5f : Vec3::Zero();
    const Vec3 axisStep = zAxis * height / static_cast<float>(heightSegments);
    // hemi가 참이면 그 축 반쪽이다(mask 1 — Sphere와 극성이 반대, UE 235).
    float currentRotation = 0.0f;
    Vec3 lastPointNormal =
        (yAxis * math::Cos(currentRotation)) + (xAxis * math::Sin(currentRotation));
    for (int32 index = 1; index <= radiusSegments; ++index) {
        currentRotation =
            2.0f * DebugDrawPi / static_cast<float>(radiusSegments) * static_cast<float>(index);
        Vec3 currentPointNormal =
            (yAxis * math::Cos(currentRotation)) + (xAxis * math::Sin(currentRotation));
        currentPointNormal = HemiMask(currentPointNormal, hemiXDraw, hemiYDraw, false);
        const Vec3 lastBottom = lastPointNormal * radius - halfHeightOffset;
        const Vec3 currentBottom = currentPointNormal * radius - halfHeightOffset;
        const Vec3 currentTop = currentPointNormal * radius + heightVector - halfHeightOffset;
        // 높이선 → 아래 → 고리들(위 포함).
        AddLine(state, location + rotation.RotateVector(currentBottom * nonUniformScale),
                location + rotation.RotateVector(currentTop * nonUniformScale), color);
        AddLine(state, location + rotation.RotateVector(lastBottom * nonUniformScale),
                location + rotation.RotateVector(currentBottom * nonUniformScale), color);
        for (int32 heightIndex = 1; heightIndex <= heightSegments; ++heightIndex) {
            const Vec3 ringStep = axisStep * static_cast<float>(heightIndex);
            AddLine(state,
                    location + rotation.RotateVector((lastBottom + ringStep) * nonUniformScale),
                    location + rotation.RotateVector((currentBottom + ringStep) * nonUniformScale),
                    color);
        }

        lastPointNormal = currentPointNormal;
    }
}

void AddCone(DebugDrawPortInstanceData& state, const Vec3& location, const Quat& rotation,
             float height, float radiusTop, float radiusBottom, int32 heightSegments,
             int32 radiusSegments, const LinearColor& color, const Vec3& nonUniformScale,
             bool centerVertically) noexcept {
    const int32 heightCount = ClampSegments(heightSegments, ConeMinHeightSegments, ConeMaxSegments);
    const int32 radiusCount = ClampSegments(radiusSegments, ConeMinRadiusSegments, ConeMaxSegments);
    const Vec3 zAxis(0.0f, 0.0f, 1.0f);
    const Vec3 xAxis(1.0f, 0.0f, 0.0f);
    const Vec3 yAxis(0.0f, 1.0f, 0.0f);
    const Vec3 heightVector = zAxis * height;
    const Vec3 halfHeightOffset = centerVertically ? heightVector * 0.5f : Vec3::Zero();
    const Vec3 axisStep = zAxis * height / static_cast<float>(heightCount - 1);
    const float stepAlpha = 1.0f / static_cast<float>(heightCount - 1);
    float currentRotation = 0.0f;
    Vec3 lastPointNormal =
        (yAxis * math::Cos(currentRotation)) + (xAxis * math::Sin(currentRotation));
    for (int32 index = 1; index <= radiusCount; ++index) {
        currentRotation =
            2.0f * DebugDrawPi / static_cast<float>(radiusCount) * static_cast<float>(index);
        const Vec3 currentPointNormal =
            (yAxis * math::Cos(currentRotation)) + (xAxis * math::Sin(currentRotation));
        const Vec3 currentBottom = currentPointNormal * radiusBottom - halfHeightOffset;
        const Vec3 currentTop = currentPointNormal * radiusTop + heightVector - halfHeightOffset;
        AddLine(state, location + rotation.RotateVector(currentBottom * nonUniformScale),
                location + rotation.RotateVector(currentTop * nonUniformScale), color);
        for (int32 heightIndex = 0; heightIndex < heightCount; ++heightIndex) {
            // UE FMath::Lerp(a, b, t) = a + t · (b − a).
            const float alpha = stepAlpha * static_cast<float>(heightIndex);
            const float ringRadius = radiusBottom + alpha * (radiusTop - radiusBottom);
            const Vec3 ringOffset = axisStep * static_cast<float>(heightIndex);
            const Vec3 lastRing = lastPointNormal * ringRadius + ringOffset - halfHeightOffset;
            const Vec3 currentRing =
                currentPointNormal * ringRadius + ringOffset - halfHeightOffset;
            AddLine(state, location + rotation.RotateVector(lastRing * nonUniformScale),
                    location + rotation.RotateVector(currentRing * nonUniformScale), color);
        }

        lastPointNormal = currentPointNormal;
    }
}

void AddTorus(DebugDrawPortInstanceData& state, const Vec3& location, const Vec3& axis,
              float majorRadius, float minorRadius, int32 majorSegments, int32 minorSegments,
              const LinearColor& color) noexcept {
    const int32 minorCount = ClampSegments(minorSegments, TorusMinSegments, TorusMaxSegments);
    const int32 majorCount = ClampSegments(majorSegments, TorusMinSegments, TorusMaxSegments);
    const Vec3 axisNorm = SafeNormal(axis);
    const Quat axisRotation = FindBetweenNormals(Vec3(0.0f, 0.0f, 1.0f), axisNorm);
    const Vec3 tangentX = axisRotation.RotateVector(Vec3(1.0f, 0.0f, 0.0f));
    const Vec3 tangentY = axisRotation.RotateVector(Vec3(0.0f, 1.0f, 0.0f));
    const float majorDelta = 2.0f * DebugDrawPi / static_cast<float>(majorCount);
    const float minorDelta = 2.0f * DebugDrawPi / static_cast<float>(minorCount);
    float currentMajor = 0.0f;
    Vec3 previousMajorNormal =
        (tangentX * math::Cos(currentMajor)) + (tangentY * math::Sin(currentMajor));
    for (int32 majorIndex = 0; majorIndex < majorCount; ++majorIndex) {
        currentMajor += majorDelta;
        const Vec3 currentMajorNormal =
            (tangentX * math::Cos(currentMajor)) + (tangentY * math::Sin(currentMajor));
        float currentMinor = 0.0f;
        Vec3 previousMinorNormal =
            (currentMajorNormal * math::Cos(currentMinor)) + (axisNorm * math::Sin(currentMinor));
        for (int32 minorIndex = 0; minorIndex < minorCount; ++minorIndex) {
            currentMinor += minorDelta;
            const Vec3 currentMinorNormal = (currentMajorNormal * math::Cos(currentMinor)) +
                                            (axisNorm * math::Sin(currentMinor));
            AddLine(state,
                    location + currentMajorNormal * majorRadius + previousMinorNormal * minorRadius,
                    location + currentMajorNormal * majorRadius + currentMinorNormal * minorRadius,
                    color);
            const Vec3 previousMajorMinorNormal = (previousMajorNormal * math::Cos(currentMinor)) +
                                                  (axisNorm * math::Sin(currentMinor));
            AddLine(state,
                    location + previousMajorNormal * majorRadius +
                        previousMajorMinorNormal * minorRadius,
                    location + currentMajorNormal * majorRadius + currentMinorNormal * minorRadius,
                    color);
            previousMinorNormal = currentMinorNormal;
        }

        previousMajorNormal = currentMajorNormal;
    }
}

void AddCoordinateSystem(DebugDrawPortInstanceData& state, const Vec3& location,
                         const Quat& rotation, float scale) noexcept {
    const Vec3 xAxis = rotation.RotateVector(Vec3(scale, 0.0f, 0.0f));
    const Vec3 yAxis = rotation.RotateVector(Vec3(0.0f, scale, 0.0f));
    const Vec3 zAxis = rotation.RotateVector(Vec3(0.0f, 0.0f, scale));
    AddLine(state, location, location + xAxis, LinearColor::Red());
    AddLine(state, location, location + yAxis, LinearColor::Green());
    AddLine(state, location, location + zAxis, LinearColor::Blue());
}

void AddGrid2D(DebugDrawPortInstanceData& state, const Vec3& center, const Quat& rotation,
               const Vec2& extents, int32 cellsX, int32 cellsY, const LinearColor& color) noexcept {
    const Vec3 corner = center - rotation.RotateVector(Vec3(extents.x, extents.y, 0.0f));
    const Vec3 xLength = rotation.RotateVector(Vec3(extents.x * 2.0f, 0.0f, 0.0f));
    const Vec3 yLength = rotation.RotateVector(Vec3(0.0f, extents.y * 2.0f, 0.0f));
    const Vec3 xDelta = xLength / static_cast<float>(cellsX);
    const Vec3 yDelta = yLength / static_cast<float>(cellsY);
    for (int32 x = 0; x <= cellsX; ++x) {
        const Vec3 xOffset = xDelta * static_cast<float>(x);
        for (int32 y = 0; y <= cellsY; ++y) {
            const Vec3 yOffset = yDelta * static_cast<float>(y);
            AddLine(state, corner + xOffset, corner + xOffset + yLength, color);
            AddLine(state, corner + yOffset, corner + yOffset + xLength, color);
        }
    }
}

void AddGrid3D(DebugDrawPortInstanceData& state, const Vec3& center, const Quat& rotation,
               const Vec3& extents, int32 cellsX, int32 cellsY, int32 cellsZ,
               const LinearColor& color) noexcept {
    const Vec3 corner = center - rotation.RotateVector(extents);
    const Vec3 xLength = rotation.RotateVector(Vec3(extents.x * 2.0f, 0.0f, 0.0f));
    const Vec3 yLength = rotation.RotateVector(Vec3(0.0f, extents.y * 2.0f, 0.0f));
    const Vec3 zLength = rotation.RotateVector(Vec3(0.0f, 0.0f, extents.z * 2.0f));
    const Vec3 xDelta = xLength / static_cast<float>(cellsX);
    const Vec3 yDelta = yLength / static_cast<float>(cellsY);
    const Vec3 zDelta = zLength / static_cast<float>(cellsZ);
    for (int32 x = 0; x <= cellsX; ++x) {
        const Vec3 xOffset = xDelta * static_cast<float>(x);
        for (int32 y = 0; y <= cellsY; ++y) {
            const Vec3 yOffset = yDelta * static_cast<float>(y);
            for (int32 z = 0; z <= cellsZ; ++z) {
                const Vec3 zOffset = zDelta * static_cast<float>(z);
                AddLine(state, corner + zOffset + xOffset, corner + zOffset + xOffset + yLength,
                        color);
                AddLine(state, corner + zOffset + yOffset, corner + zOffset + yOffset + xLength,
                        color);
                AddLine(state, corner + xOffset + yOffset, corner + xOffset + yOffset + zLength,
                        color);
                AddLine(state, corner + xOffset + zOffset, corner + xOffset + zOffset + yLength,
                        color);
            }
        }
    }
}

} // namespace rocks::debug_draw_lines
