// 지형 Polyte 메시의 설정 정하기(Docs/Design/Terrain 16.3절).
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Polyte/TerrainPolyteSettings.h>
#include <Terrain/TerrainSizing.h>

#include <Base/Compiler.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

bool IsPolyteLength(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

#if ROCKS_WITH_EDITOR_DATA
constexpr uint32 PolyteScaleFractionBits = 52;
constexpr uint64 PolyteScaleExponentMask = 0x7ff;
constexpr uint64 PolyteScaleFractionMask = (uint64{1} << PolyteScaleFractionBits) - 1;
constexpr int64 PolyteScaleExponentBias = 1023;

// trunc(log2(scale) + precision)이다(UE LandscapeNaniteComponent.cpp:323의 실수 → int32). 지수를
// 직접 읽어 수학 라이브러리의 반올림에 기대지 않는다. scale은 유한한 양수다.
int64 PolytePrecisionFor(double scale, int32 precision) noexcept {
    const uint64 bits = platform::BitCast<uint64>(scale);
    const int64 exponent =
        static_cast<int64>((bits >> PolyteScaleFractionBits) & PolyteScaleExponentMask) -
        PolyteScaleExponentBias;
    const int64 floored = exponent + precision;
    const bool isPower = (bits & PolyteScaleFractionMask) == 0;
    return floored < 0 && !isPower ? floored + 1 : floored;
}

// 음수와 −0을 0으로 한다: 같은 뜻의 값이 레시피의 글에서도 같아야 한다.
float PolyteLength(float value) noexcept {
    return value > 0.0f ? value : 0.0f;
}
#endif

} // namespace

Result<void> TerrainPolyteSettings::Validate(const TerrainPolyteSettings& settings) noexcept {
    const bool isValid =
        TerrainSizing::IsValidNumSubsections(settings.numSubsections) && settings.lodIndex >= 0 &&
        settings.positionPrecision >= MinPositionPrecision &&
        settings.positionPrecision <= MaxPositionPrecision &&
        IsPolyteLength(settings.maxEdgeLengthFactor) && IsPolyteLength(settings.skirtDepth) &&
        (settings.hasSkirt || settings.skirtDepth == 0.0f);
    return isValid ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

#if ROCKS_WITH_EDITOR_DATA
Result<TerrainPolyteSettings> TerrainPolyteSettings::Decide(const TerrainProxy& proxy,
                                                            const Vec3d& scale) noexcept {
    using DecideResult = Result<TerrainPolyteSettings>;
    if (!TerrainSizing::IsValidSubsectionSizeQuads(proxy.subsectionSizeQuads) ||
        !TerrainSizing::IsValidNumSubsections(proxy.numSubsections) ||
        !math::IsFinite(proxy.polyteMaxEdgeLengthFactor) ||
        !math::IsFinite(proxy.polyteSkirtDepth) || !math::IsFinite(scale.x) ||
        !math::IsFinite(scale.y) || !math::IsFinite(scale.z)) {
        return DecideResult::Failure(ErrorCode::InvalidArgument);
    }

    const double largest =
        math::Max(math::Max(math::Abs(scale.x), math::Abs(scale.y)), math::Abs(scale.z));
    if (largest <= 0.0) {
        return DecideResult::Failure(ErrorCode::InvalidArgument);
    }

    TerrainPolyteSettings settings;
    settings.numSubsections = proxy.numSubsections;
    settings.lodIndex =
        math::Clamp<int32>(proxy.polyteLodIndex, 0, MaxLodIndex(proxy.subsectionSizeQuads));
    settings.positionPrecision = static_cast<int32>(
        math::Clamp<int64>(PolytePrecisionFor(largest, proxy.polytePositionPrecision),
                           MinPositionPrecision, MaxPositionPrecision));
    settings.maxEdgeLengthFactor = PolyteLength(proxy.polyteMaxEdgeLengthFactor);
    settings.hasSkirt = proxy.polyteSkirtEnabled;
    settings.skirtDepth = settings.hasSkirt ? PolyteLength(proxy.polyteSkirtDepth) : 0.0f;
    return DecideResult::Success(settings);
}
#endif

} // namespace rocks
