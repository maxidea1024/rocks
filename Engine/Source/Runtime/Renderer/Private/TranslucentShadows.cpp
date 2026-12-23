#include <Renderer/TranslucentShadows.h>

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 물체별 반투명 그림자의 CPU 설정이다(Docs/Design/Renderer 52.12절 TLV6c1). UE 근거는 공개 헤더
// 주석이다.
namespace rocks::render {

namespace {

constexpr double Pi = 3.14159265358979323846;

// axisZ에 수직인 기저(axisY는 world 위쪽에 가장 덜 평행한 축에서 만든다 — 결정적)다.
void FillPerpendicularBasis(TranslucentShadowSetup& setup) noexcept {
    const Vec3d z = setup.axisZ;
    const Vec3d reference = math::Abs(z.z) < 0.9 ? Vec3d{0.0, 0.0, 1.0} : Vec3d{1.0, 0.0, 0.0};
    setup.axisX = Cross(reference, z).TryNormalize().Value();
    setup.axisY = Cross(z, setup.axisX);
}

uint32 CeilLogTwo(uint32 value) noexcept {
    uint32 log = 0;
    while (value > 1u && (1u << log) < value) {
        ++log;
    }

    return log;
}

struct PackItem {
    uint32 index = 0;
    uint32 tile = 0;
};

} // namespace

bool MakeTranslucentShadowProjection(const RenderLightDesc& light, const Vec3d& center,
                                     double radius, TranslucentShadowSetup& setup) noexcept {
    if (!(radius > 0.0)) {
        return false;
    }

    if (light.kind == RenderLightKind::Directional) {
        // UE DirectionalLightComponent GetPerObjectProjectedShadowInitializer: 구 중심 원점, 배율
        // 1/R, W 축 (0, 0, 0, 1).
        const double length = light.direction.Length();
        if (!(length > 0.0)) {
            return false;
        }

        setup.orthographic = true;
        setup.origin = center;
        setup.axisZ = -light.direction / length;
        FillPerpendicularBasis(setup);
        setup.halfWidth = radius;
        setup.cotHalfFov = 1.0;
        setup.minSubjectZ = -radius;
        setup.maxSubjectZ = math::Max(radius, setup.minSubjectZ + 1.0);
        return true;
    }

    // UE FLocalLightSceneProxy::GetPerObjectProjectedShadowInitializer.
    Vec3d lightPosition = light.position;
    Vec3d toSubject = center - lightPosition;
    double distance = toSubject.Length();
    double silhouette = 1.0;
    if (distance > radius) {
        silhouette = math::Min(radius / math::Sqrt((distance - radius) * (distance + radius)), 1.0);
    }

    if (distance <= radius * TranslucentShadowRadiusMultiplier) {
        if (!(distance > 0.0)) {
            return false;
        }

        toSubject = toSubject / distance * (radius * TranslucentShadowRadiusMultiplier);
        lightPosition = center - toSubject;
        distance = radius * TranslucentShadowRadiusMultiplier;
        silhouette = 1.0;
    }

    setup.orthographic = false;
    setup.origin = lightPosition;
    setup.axisZ = toSubject / distance;
    FillPerpendicularBasis(setup);
    setup.halfWidth = radius;
    setup.cotHalfFov = 1.0 / silhouette;
    setup.minSubjectZ = math::Max(TranslucentShadowMinLightW, distance - radius);
    setup.maxSubjectZ = math::Max(distance + radius, setup.minSubjectZ + 1.0);
    return true;
}

double TranslucentShadowMaxAxisScale(const Mat4d& localToWorld) noexcept {
    double largest = 0.0;
    for (int32 axis = 0; axis < 3; ++axis) {
        largest = math::Max(largest, localToWorld.GetScaledAxis(axis).Length());
    }

    return largest;
}

double TranslucentShadowStartOffsetScale(const TranslucentShadowSetup& setup) noexcept {
    return setup.maxAxisScale / (setup.maxSubjectZ - setup.minSubjectZ);
}

double TranslucentShadowScreenRadius(const RenderView& view, const Vec3d& center,
                                     double radius) noexcept {
    // UE ScreenScale(투영 M[0][0]·M[1][1] × 화면 반 크기 가운데 큰 값 — LocalLightScreenRadius와
    // 같다).
    const double screenScale =
        math::Max(view.renderSize.x * 0.5 * view.viewToClipNoJitter.At(0, 0),
                  view.renderSize.y * 0.5 * view.viewToClipNoJitter.At(1, 1));
    const double distance = (center - view.cameraLocation).Length();
    return screenScale * radius / math::Max(distance, 1.0);
}

LocalShadowResolution ComputeTranslucentShadowResolution(double screenRadius, float resolutionScale,
                                                         uint32 atlasSize,
                                                         const ShadowSettings& settings) noexcept {
    const double unclamped = screenRadius * settings.texelsPerPixel;
    // fade와 안쪽 0 판정은 local 그림자와 같은 식이다(UE ClampShadowResolution →
    // CalculateShadowFadeAlpha).
    LocalShadowResolution result =
        ComputeLocalShadowResolution(unclamped, resolutionScale, settings);
    if (result.innerResolution == 0) {
        result.fadeAlpha = 0.0f;
        return result;
    }

    const uint32 maxInner =
        settings.maxResolution > 2 * ShadowBorder ? settings.maxResolution - 2 * ShadowBorder : 1;
    // UE ClampShadowRolution(배율 > 1이면 상한 앞, 아니면 뒤).
    double clamped = unclamped;
    if (resolutionScale > 1.0f) {
        clamped *= resolutionScale;
    }

    clamped = math::Min(clamped, static_cast<double>(maxInner));
    if (resolutionScale <= 1.0f) {
        clamped *= resolutionScale;
    }

    // UE MaxDesiredResolution(정수 — 자름) → 2^(⌈log2⌉ − 1), 상한 → 반투명 ÷ 2.
    const uint32 desired =
        math::Max(static_cast<uint32>(clamped), math::Min(settings.minResolution, maxInner));
    const uint32 log = CeilLogTwo(math::Max(desired, 1u));
    uint32 opaque = log > 0 ? (1u << (log - 1)) : 1u;
    opaque = math::Min(opaque, maxInner);
    const uint32 translucentMax = atlasSize > 2 * ShadowBorder ? atlasSize - 2 * ShadowBorder : 1u;
    result.innerResolution =
        math::Clamp(opaque / TranslucentShadowDownsampleFactor, 1u, translucentMax);
    return result;
}

TranslucentShadowPoint TranslucentShadowProject(const TranslucentShadowSetup& setup,
                                                const Vec3d& worldPoint) noexcept {
    TranslucentShadowPoint result;
    const Vec3d offset = worldPoint - setup.origin;
    const double x = Dot(offset, setup.axisX);
    const double y = Dot(offset, setup.axisY);
    const double z = Dot(offset, setup.axisZ);
    result.depth = (z - setup.minSubjectZ) / (setup.maxSubjectZ - setup.minSubjectZ);
    if (setup.orthographic) {
        result.x = x / setup.halfWidth;
        result.y = y / setup.halfWidth;
        result.valid = true;
        return result;
    }

    if (!(z > 0.0)) {
        return result;
    }

    result.x = x * setup.cotHalfFov / z;
    result.y = y * setup.cotHalfFov / z;
    result.valid = true;
    return result;
}

Result<uint32> PackTranslucentShadowAtlases(Allocator& allocator,
                                            Span<TranslucentShadowSetup> shadows,
                                            uint32 atlasSize) noexcept {
    Array<PackItem> order(allocator);
    if (!order.TryReserve(shadows.Size())) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < shadows.Size(); ++index) {
        TranslucentShadowSetup& shadow = shadows[index];
        shadow.tileResolution = shadow.innerResolution + 2 * ShadowBorder;
        shadow.placed = false;
        shadow.atlas = 0;
        shadow.atlasX = 0;
        shadow.atlasY = 0;
        (void)order.TryPushBack(PackItem{static_cast<uint32>(index), shadow.tileResolution});
    }

    // 큰 타일부터, 같으면 목록 순서(삽입 정렬 — 안정)다.
    for (usize at = 1; at < order.Size(); ++at) {
        for (usize scan = at; scan > 0 && order[scan].tile > order[scan - 1].tile; --scan) {
            const PackItem held = order[scan];
            order[scan] = order[scan - 1];
            order[scan - 1] = held;
        }
    }

    // atlas마다 줄 단위 선반(현재 줄 x·y·높이)이다. 큰 타일부터 놓으므로 앞 atlas에 자리가 없으면
    // 그보다 작지 않은 타일도 같은 줄에 들어가지 않는다 — 앞 atlas의 다음 줄을 먼저 본다.
    uint32 cursorX[TranslucentShadowMaxAtlases] = {};
    uint32 cursorY[TranslucentShadowMaxAtlases] = {};
    uint32 rowHeight[TranslucentShadowMaxAtlases] = {};
    for (const PackItem& item : order) {
        TranslucentShadowSetup& shadow = shadows[item.index];
        if (item.tile > atlasSize) {
            continue;
        }

        for (uint32 atlas = 0; atlas < TranslucentShadowMaxAtlases; ++atlas) {
            if (cursorX[atlas] + item.tile > atlasSize) {
                cursorY[atlas] += rowHeight[atlas];
                cursorX[atlas] = 0;
                rowHeight[atlas] = 0;
            }

            if (cursorY[atlas] + item.tile > atlasSize) {
                continue;
            }

            shadow.atlas = atlas;
            shadow.atlasX = cursorX[atlas];
            shadow.atlasY = cursorY[atlas];
            shadow.placed = true;
            cursorX[atlas] += item.tile;
            rowHeight[atlas] = math::Max(rowHeight[atlas], item.tile);
            break;
        }
    }

    // 쓴 atlas 수는 배치된 그림자가 있는 가장 큰 번호 + 1이다.
    uint32 count = 0;
    for (const TranslucentShadowSetup& shadow : shadows) {
        if (shadow.placed) {
            count = math::Max(count, shadow.atlas + 1);
        }
    }

    return Result<uint32>::Success(count);
}

void PackTranslucentShadowData(const TranslucentShadowSetup& setup, const RenderLightDesc& light,
                               const Vec3d& cameraLocation, uint32 atlasSize,
                               shader::ShaderFloat4* out) noexcept {
    for (uint32 row = 0; row < TranslucentShadowFloat4Count; ++row) {
        out[row] = shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
    }

    if (!setup.placed || atlasSize == 0 || setup.tileResolution == 0) {
        return;
    }

    // translated world p(= world − camera)의 원점 기준 좌표: dot(p, 축) − dot(o − camera, 축).
    const Vec3d origin = setup.origin - cameraLocation;
    const double tileScale = static_cast<double>(setup.innerResolution) / setup.tileResolution;
    const auto row = [](const Vec3d& axis, double scale, double offset) noexcept {
        return shader::ShaderFloat4{
            static_cast<float>(axis.x * scale), static_cast<float>(axis.y * scale),
            static_cast<float>(axis.z * scale), static_cast<float>(offset * scale)};
    };
    const double xyScale =
        (setup.orthographic ? 1.0 / setup.halfWidth : setup.cotHalfFov) * tileScale;
    out[0] = row(setup.axisX, xyScale, -Dot(origin, setup.axisX));
    out[1] = row(setup.axisY, xyScale, -Dot(origin, setup.axisY));
    out[2] = setup.orthographic ? shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 1.0f}
                                : row(setup.axisZ, 1.0, -Dot(origin, setup.axisZ));
    const double depthScale = 1.0 / (setup.maxSubjectZ - setup.minSubjectZ);
    const shader::ShaderFloat4 depth = row(setup.axisZ, depthScale, -Dot(origin, setup.axisZ));
    out[3] = shader::ShaderFloat4{
        depth.x, depth.y, depth.z,
        static_cast<float>((-Dot(origin, setup.axisZ) - setup.minSubjectZ) * depthScale)};
    // 타일 clip ±1 → 타일 전체(y는 위가 타일 윗줄 — uv v는 아래로 늘어난다).
    const double atlas = static_cast<double>(atlasSize);
    const double tile = setup.tileResolution;
    out[4] = shader::ShaderFloat4{static_cast<float>(0.5 * tile / atlas),
                                  static_cast<float>((setup.atlasX + 0.5 * tile) / atlas),
                                  static_cast<float>(-0.5 * tile / atlas),
                                  static_cast<float>((setup.atlasY + 0.5 * tile) / atlas)};
    out[5] = shader::ShaderFloat4{
        static_cast<float>((setup.atlasX + ShadowBorder) / atlas),
        static_cast<float>((setup.atlasY + ShadowBorder) / atlas),
        static_cast<float>((setup.atlasX + ShadowBorder + setup.innerResolution) / atlas),
        static_cast<float>((setup.atlasY + ShadowBorder + setup.innerResolution) / atlas)};
    // 광원 진행 방향(UE FTranslucentSelfShadowUniformParameters::DirectionalLightDirection =
    // GetDirection — 광원 종류를 가리지 않는다)이다.
    out[6] = shader::ShaderFloat4{
        static_cast<float>(-light.direction.x), static_cast<float>(-light.direction.y),
        static_cast<float>(-light.direction.z), setup.orthographic ? 1.0f : 0.0f};

    const double colorScale = setup.fadeAlpha / Pi;
    out[7] = shader::ShaderFloat4{static_cast<float>(light.color.x * colorScale),
                                  static_cast<float>(light.color.y * colorScale),
                                  static_cast<float>(light.color.z * colorScale), setup.fadeAlpha};
    // GPU Scene 행은 2^24 미만이라(RenderIdIndexLimit) float로 정확하다. 지형도 GPU Scene 행이
    // 있어 self-shadow가 인스턴스와 같은 비교로 찾는다.
    const bool terrain = setup.terrainRow != NoTerrainRow;
    out[8] = shader::ShaderFloat4{
        static_cast<float>(setup.atlas), static_cast<float>(setup.lightRow),
        static_cast<float>(terrain ? setup.terrainRow : setup.instanceRow),
        setup.gpuRow == NoGpuSceneRow ? -1.0f : static_cast<float>(setup.gpuRow)};
}

void AccumulateTranslucentShadowLayer(TranslucentShadowCoefficients& coefficients, double density,
                                      double depth) noexcept {
    const double integrated =
        -2.0 *
        platform::PlatformMath::Log(math::Max(1.0 - density, TranslucentShadowMinTransmission));
    coefficients.cos0[0] += integrated;
    for (uint32 k = 1; k <= TranslucentShadowFourierTerms; ++k) {
        const double phase = 2.0 * Pi * k * depth;
        coefficients.cos0[k] += integrated * math::Cos(phase);
        coefficients.sin1[k] += integrated * math::Sin(phase);
    }
}

double TranslucentShadowDensity(const TranslucentShadowCoefficients& coefficients,
                                double depth) noexcept {
    double density = coefficients.cos0[0] * depth / 2.0;
    for (uint32 k = 1; k <= TranslucentShadowFourierTerms; ++k) {
        const double frequency = 2.0 * Pi * k;
        const double ratio = k / TranslucentShadowRingingTerms;
        const double scale =
            platform::PlatformMath::Exp(-TranslucentShadowRingingFactor * ratio * ratio) /
            frequency;
        density += math::Sin(frequency * depth) * coefficients.cos0[k] * scale;
        density += (1.0 - math::Cos(frequency * depth)) * coefficients.sin1[k] * scale;
    }

    return density;
}

double TranslucentShadowTransmission(const TranslucentShadowCoefficients& coefficients,
                                     double depth) noexcept {
    return math::Clamp(platform::PlatformMath::Exp(-TranslucentShadowDensity(coefficients, depth)),
                       0.0, 1.0);
}

} // namespace rocks::render
