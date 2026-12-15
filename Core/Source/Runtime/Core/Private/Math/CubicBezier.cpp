#include <Core/Math/CubicBezier.h>

#include <Core/Math/MathUtility.h>

// 3차 Bezier 펴기다(UE Engine/Private/Curves/BezierUtilities.cpp TessellateRecursive —
// Docs/Design/EngineRuntime 42.4.3절).
namespace rocks {

namespace {

// 끝점 차이가 이 값 이하(성분별)면 퇴화 곡선이다(UE FVector::IsNearlyZero 기본 KINDA_SMALL_NUMBER).
constexpr double CubicBezierDegenerateTolerance = 1.0e-4;
// de Casteljau 반 나누기 매개변수다.
constexpr double CubicBezierHalf = 0.5;

bool CubicBezierFinite(const Vec3d& value) noexcept {
    return value.IsFinite();
}

// 한 단계다. 할당 실패면 거짓이다(out 되돌리기는 부른 쪽이 한다).
bool CubicBezierTessellateLevel(Array<Vec3d>& out, const Vec3d& p0, const Vec3d& p1,
                                const Vec3d& p2, const Vec3d& p3, double toleranceSquared,
                                int32 level, int32 maxLevel) noexcept {
    if (level >= maxLevel) {
        return out.TryPushBack(p3).IsOk();
    }

    const Vec3d chord = p3 - p0;
    if (chord.IsNearlyZero(CubicBezierDegenerateTolerance)) {
        return out.TryPushBack(p3).IsOk();
    }

    // 조절점이 p0–p3 직선에서 tolerance 안이면 더 나누지 않는다.
    const Vec3d direction = chord / chord.Length();
    const Vec3d relative1 = p1 - p0;
    const Vec3d relative2 = p2 - p0;
    const Vec3d projected1 = direction * Dot(direction, relative1);
    const Vec3d projected2 = direction * Dot(direction, relative2);
    if (DistanceSquared(relative1, projected1) < toleranceSquared &&
        DistanceSquared(relative2, projected2) < toleranceSquared) {
        return out.TryPushBack(p3).IsOk();
    }

    const Vec3d p01 = Lerp(p0, p1, CubicBezierHalf);
    const Vec3d p12 = Lerp(p1, p2, CubicBezierHalf);
    const Vec3d p23 = Lerp(p2, p3, CubicBezierHalf);
    const Vec3d p012 = Lerp(p01, p12, CubicBezierHalf);
    const Vec3d p123 = Lerp(p12, p23, CubicBezierHalf);
    const Vec3d p0123 = Lerp(p012, p123, CubicBezierHalf);
    return CubicBezierTessellateLevel(out, p0, p01, p012, p0123, toleranceSquared, level + 1,
                                      maxLevel) &&
           CubicBezierTessellateLevel(out, p0123, p123, p23, p3, toleranceSquared, level + 1,
                                      maxLevel);
}

} // namespace

Result<void> CubicBezierTessellate(Array<Vec3d>& out, const Vec3d& p0, const Vec3d& p1,
                                   const Vec3d& p2, const Vec3d& p3, double tolerance,
                                   int32 maxLevel) noexcept {
    if (!CubicBezierFinite(p0) || !CubicBezierFinite(p1) || !CubicBezierFinite(p2) ||
        !CubicBezierFinite(p3) || !math::IsFinite(tolerance) || tolerance < 0.0 || maxLevel < 0 ||
        maxLevel > CubicBezierTessellateLevelLimit) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize before = out.Size();
    if (!CubicBezierTessellateLevel(out, p0, p1, p2, p3, tolerance * tolerance, 0, maxLevel)) {
        (void)out.TryResize(before);
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

} // namespace rocks
