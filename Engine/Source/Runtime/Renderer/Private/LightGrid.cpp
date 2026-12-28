#include <Renderer/LightGrid.h>
#include <Renderer/RectLightAtlas.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/SkyLight.h>

namespace rocks::render {

namespace {

shader::ShaderFloat4 Float4(double x, double y, double z, double w) noexcept {
    return shader::ShaderFloat4{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
                                static_cast<float>(w)};
}

// view 깊이 z의 device z다(UE ConvertToDeviceZ — (0, 0, z, 1)·viewToClip의 z/w).
double DeviceZ(const RenderView& view, double depth) noexcept {
    const Vec4d clip = view.viewToClip.TransformVector4(Vec4d(0.0, 0.0, depth, 1.0));
    return clip.z / clip.w;
}

// (ndc, device z)의 view 공간 xy다(UE mul(float4(…), ClipToView)의 xy/w).
void ClipCornerToView(const RenderView& view, double ndcX, double ndcY, double deviceZ, double& x,
                      double& y) noexcept {
    const Vec4d corner = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, deviceZ, 1.0));
    x = corner.x / corner.w;
    y = corner.y / corner.w;
}

uint32 GridTilesOver(uint32 value, uint32 divisor) noexcept {
    return (value + divisor - 1) / divisor;
}

} // namespace

LightGridZParams CalculateLightGridZParams(double nearPlane, double farPlane,
                                           uint32 sizeZ) noexcept {
    // UE GetLightGridZParams: 단 수 인자는 sizeZ − 1이다(마지막 단은 먼 곳 전부 — usf).
    const double slices = static_cast<double>(sizeZ - 1);
    const double s = LightGridDepthDistributionScale;
    const double n = nearPlane + LightGridNearOffset;
    const double f = farPlane;
    LightGridZParams params;
    params.s = s;
    params.o = (f - n * platform::PlatformMath::Pow(2.0, slices / s)) / (f - n);
    params.b = (1.0 - params.o) / n;
    return params;
}

double LightGridSliceDepth(const LightGridLayout& layout, uint32 slice) noexcept {
    if (slice == 0) {
        return layout.nearPlane;
    }

    if (slice == layout.sizeZ) {
        return LightGridLastSliceDepth;
    }

    const LightGridZParams& z = layout.zParams;
    return (platform::PlatformMath::Pow(2.0, static_cast<double>(slice) / z.s) - z.o) / z.b;
}

uint32 LightGridSliceFromDepth(const LightGridLayout& layout, double depth) noexcept {
    const LightGridZParams& z = layout.zParams;
    const double argument = depth * z.b + z.o;
    const double slice = argument > 0.0 ? platform::PlatformMath::Log2(argument) * z.s : 0.0;
    if (!(slice > 0.0)) {
        return 0;
    }

    const uint32 last = layout.sizeZ - 1;
    return slice >= static_cast<double>(last) ? last : static_cast<uint32>(slice);
}

LightGridCellBounds ComputeLightGridCellBounds(const RenderView& view,
                                               const LightGridLayout& layout, uint32 x, uint32 y,
                                               uint32 z) noexcept {
    // UE ComputeCellBounds: 타일 ndc 크기 = (2, −2)·pixelSize/renderSize, 시작 (−1, 1).
    const double tileX = 2.0 * layout.pixelSize / view.renderSize.x;
    const double tileY = -2.0 * layout.pixelSize / view.renderSize.y;
    const double minX = x * tileX - 1.0;
    const double maxX = (x + 1.0) * tileX - 1.0;
    const double minY = y * tileY + 1.0;
    const double maxY = (y + 1.0) * tileY + 1.0;
    const double nearDepth = LightGridSliceDepth(layout, z);
    const double farDepth = LightGridSliceDepth(layout, z + 1);
    const double depths[2] = {DeviceZ(view, nearDepth), DeviceZ(view, farDepth)};
    const double cornersX[2] = {minX, maxX};
    const double cornersY[2] = {minY, maxY};
    double lowX = 0.0;
    double lowY = 0.0;
    double highX = 0.0;
    double highY = 0.0;
    bool first = true;
    for (const double deviceZ : depths) {
        for (const double cornerX : cornersX) {
            for (const double cornerY : cornersY) {
                double viewX = 0.0;
                double viewY = 0.0;
                ClipCornerToView(view, cornerX, cornerY, deviceZ, viewX, viewY);
                lowX = first || viewX < lowX ? viewX : lowX;
                lowY = first || viewY < lowY ? viewY : lowY;
                highX = first || viewX > highX ? viewX : highX;
                highY = first || viewY > highY ? viewY : highY;
                first = false;
            }
        }
    }

    LightGridCellBounds bounds;
    bounds.center = Vec3d(0.5 * (lowX + highX), 0.5 * (lowY + highY), 0.5 * (nearDepth + farDepth));
    bounds.extent =
        Vec3d(highX - bounds.center.x, highY - bounds.center.y, farDepth - bounds.center.z);
    return bounds;
}

bool LightGridOverlapsLight(const LightGridCellBounds& cell, const LightGridLight& light,
                            double relativeMargin) noexcept {
    const double scale = math::Max(math::Max(light.viewPosition.Length(), light.radius),
                                   cell.center.Length() + cell.extent.Length());
    const double margin = relativeMargin * scale;
    // UE ComputeSquaredDistanceFromBoxToPoint < R².
    const double radius = light.radius - margin;
    if (!(radius > 0.0)) {
        return false;
    }

    double distanceSquared = 0.0;
    for (int axis = 0; axis < 3; ++axis) {
        const double outside = math::Max(
            math::Abs(light.viewPosition[axis] - cell.center[axis]) - cell.extent[axis], 0.0);
        distanceSquared += outside * outside;
    }

    if (!(distanceSquared < radius * radius)) {
        return false;
    }

    // rect(32.14절 RS9e2b — UE IsAabbInFrontOfPlane(D, extent, (Direction, 0))): 셀 전체가 광원 면
    // 뒤(비추는 방향의 반대쪽)면 겹치지 않는다.
    if (light.tanConeAngle == LightGridRectLightMarker) {
        const Vec3d d = cell.center - light.viewPosition;
        const double behind = -Dot(d, light.viewAxis);
        const double extentRadius = cell.extent.x * math::Abs(light.viewAxis.x) +
                                    cell.extent.y * math::Abs(light.viewAxis.y) +
                                    cell.extent.z * math::Abs(light.viewAxis.z);
        return !(behind > extentRadius - margin);
    }

    if (!(light.tanConeAngle > 0.0)) {
        return true;
    }

    // UE IsAabbOutsideInfiniteAcuteConeApprox: 축과 셀 중심이 이루는 평면에서 원뿔 옆면 쪽 분리
    // 평면.
    const Vec3d d = cell.center - light.viewPosition;
    auto m = (-Cross(Cross(d, light.viewAxis), light.viewAxis)).TryNormalize();
    if (!m) {
        // 셀 중심이 축 위다 — 분리 평면이 없다(겹친다고 본다).
        return true;
    }

    const Vec3d normal = light.viewAxis * -light.tanConeAngle + m.Value();
    const double distance = Dot(d, normal);
    const double extentRadius = cell.extent.x * math::Abs(normal.x) +
                                cell.extent.y * math::Abs(normal.y) +
                                cell.extent.z * math::Abs(normal.z);
    return !(distance > extentRadius - margin);
}

LightGridProjection LightGridProjectionOf(const RenderView& view) noexcept {
    // 행 벡터: clip.x = x·P00 + z·P20 + P30, clip.w = z·P23 + P33 → x = (ndc·w − z·P20 − P30)/P00.
    const Mat4d& p = view.viewToClip;
    const auto axis = [&p](int index) noexcept {
        const double scale = 1.0 / p.At(index, index);
        LightGridAxisProjection out;
        out.a = p.At(2, 3) * scale;
        out.b = p.At(3, 3) * scale;
        out.c = -p.At(2, index) * scale;
        out.d = -p.At(3, index) * scale;
        return out;
    };

    LightGridProjection projection;
    projection.x = axis(0);
    projection.y = axis(1);
    return projection;
}

bool ContactShadowEligible(const RenderLightDesc& desc) noexcept {
    return desc.kind == RenderLightKind::Directional || desc.castShadows ||
           desc.contactShadowLength > 0.0f;
}

void PackForwardLightData(const RenderLightDesc& desc, const Vec3d& cameraLocation,
                          shader::ShaderFloat4* out, bool contactShadows) noexcept {
    const bool local = desc.kind != RenderLightKind::Directional;
    const Vec3d translated = desc.position - cameraLocation;
    const double invRadius =
        local ? 1.0 / math::Max(desc.attenuationRadius, ForwardLightMinRadius) : 0.0;
    const uint32 kindAndChannels =
        static_cast<uint32>(desc.kind) +
        (desc.lightingChannels & RenderLightChannelMask) * ForwardLightChannelScale;
    out[0] = Float4(translated.x, translated.y, translated.z, invRadius);
    out[1] = Float4(desc.color.x, desc.color.y, desc.color.z, desc.falloffExponent);
    out[2] = Float4(desc.direction.x, desc.direction.y, desc.direction.z,
                    static_cast<double>(kindAndChannels));
    out[3] = shader::ShaderFloat4{desc.cosOuterCone, desc.invCosConeDifference, desc.sourceRadius,
                                  desc.softSourceRadius};
    out[4] = Float4(desc.tangent.x, desc.tangent.y, desc.tangent.z, desc.sourceLength);
    // 5: scale 둘, 표지(정수 값 float — bit 0 동적 그림자, UE ShadowedBits: 그림자 없는 광원은
    // Deferred 직접광에 화면 AO를 곱한다, Renderer 30.4절 개정 121. bit 1 투과, 그림자 광원만 —
    // 32.6.19절)와 예약(RS5 volumetric — 24.4절 표).
    // bit 3–6은 구운 그림자 mask의 채널이다(30.6.6절 RS7e2b — ApplyLightShadowRule이 mask를 쓰는
    // 광원에만 채널을 남긴다).
    const bool usesMask = desc.castShadows && desc.shadowMapChannel >= 0;
    uint32 flags = desc.castVolumetricShadow ? ForwardLightFlagVolumetricShadow : 0u;
    if (desc.castShadows) {
        flags |= ForwardLightFlagShadows;
        if (desc.transmission) {
            flags |= ForwardLightFlagTransmission;
        }

        if (usesMask) {
            flags |=
                1u << (ForwardLightStaticShadowShift + static_cast<uint32>(desc.shadowMapChannel));
        }
    }

    // w: rect source texture atlas 최대 mip(32.14.5절 RS9e2c — 기본은 무효 mip, 렌더러가 슬롯이
    // 있는 rect만 고친다).
    out[5] = shader::ShaderFloat4{desc.specularScale, desc.diffuseScale, static_cast<float>(flags),
                                  RectLightAtlasInvalidMip};
    // 6: 그림자(26.7절 — 렌더러가 그림자 프레임을 만든 뒤 채운다, 기본은 그림자 없음).
    out[6] = shader::ShaderFloat4{0.0f, 0.0f, 1.0f, 1.0f};
    // 7: rect barn door(32.14절 RS9e2b — rect가 아니면 셰이더가 읽지 않는다), IES slice·광원 함수
    // 번호(RS9e3·RS9e4 전에는 없음).
    out[7] = shader::ShaderFloat4{desc.rectBarnCosAngle, desc.rectBarnLength,
                                  ForwardLightNoIesSlice, 0.0f};
    // mask를 쓰는 directional은 xy가 거리 fade다. CSM이 없으면 모든 거리에서 구운 값이고(0, 1),
    // 렌더러가 CSM을 만든 광원만 고친다.
    if (!local && usesMask) {
        out[7].x = 0.0f;
        out[7].y = 1.0f;
    }

    // 8: rect source texture atlas UV(RS9e2c 전에는 없음 — 0이면 texture 없음).
    out[8] = shader::ShaderFloat4{0.0f, 0.0f, 0.0f, 0.0f};
    // 9: contact shadow(34.2절 RS10e1 — UE LightRendering.cpp:671–688: WS면 길이 × −1, 설정이
    // 꺼지면 길이 0·세기 1·0)와 평가 대상 표지다.
    const float length = contactShadows ? desc.contactShadowLength : 0.0f;
    out[9] = shader::ShaderFloat4{desc.contactShadowLengthInWorldSpace ? -length : length,
                                  contactShadows ? desc.contactShadowCastingIntensity : 1.0f,
                                  contactShadows ? desc.contactShadowNonCastingIntensity : 0.0f,
                                  ContactShadowEligible(desc) ? 1.0f : 0.0f};
    // 10: 볼륨 안개 산란 배율(40.5a절 VF1)과 HV 그림자 기록 위치(47.5e절 HV6a — 없음 −1,
    // AppendHeterogeneousVolumeShadowRecords가 채운다)다.
    out[10] = shader::ShaderFloat4{desc.volumetricScatteringIntensity,
                                   ForwardLightNoHeterogeneousVolumeShadow, 0.0f, 0.0f};
}

void PackReflectionCaptureData(const RenderReflectionCaptureDesc& desc,
                               const ReflectionCaptureSlotUse& use, const Vec3d& cameraLocation,
                               shader::ShaderFloat4* out) noexcept {
    const Vec3d position = desc.position - cameraLocation;
    out[0] = Float4(position.x, position.y, position.z, desc.influenceRadius);
    out[1] =
        Float4(desc.brightness, static_cast<double>(use.slot),
               static_cast<double>(static_cast<uint32>(desc.shape)), static_cast<double>(use.fade));
    for (int row = 0; row < 3; ++row) {
        const Vector4<double> values = desc.worldToBox.Row(row);
        out[2 + row] = Float4(values.x, values.y, values.z, 0.0);
    }

    out[5] =
        Float4(desc.boxScales.x, desc.boxScales.y, desc.boxScales.z, desc.boxTransitionDistance);
    // 비율은 1보다 작아 옛 slot과 겹치지 않는다(slot 341까지 소수 14 bit가 남는다).
    const double blend =
        use.blendSlot == ReflectionCaptureNoSlot
            ? 0.0
            : static_cast<double>(use.blendSlot) + 1.0 +
                  math::Clamp(static_cast<double>(use.blend), 0.0, ReflectionCaptureMaxPackedBlend);
    out[6] = Float4(desc.captureOffset.x, desc.captureOffset.y, desc.captureOffset.z, blend);
}

Result<void> BuildViewLightGrid(const RenderView& view, const ViewLights& lights,
                                const RenderLightTable& table, const LightGridSettings& settings,
                                uint32 texelBufferElements, ViewLightGrid& out) noexcept {
    return BuildViewLightGrid(view, lights, table, Span<const RenderReflectionCaptureDesc>(),
                              Span<const ReflectionCaptureSlotUse>(), settings, texelBufferElements,
                              out);
}

Result<void> BuildViewLightGrid(const RenderView& view, const ViewLights& lights,
                                const RenderLightTable& table,
                                Span<const RenderReflectionCaptureDesc> captures,
                                Span<const ReflectionCaptureSlotUse> captureSlots,
                                const LightGridSettings& settings, uint32 texelBufferElements,
                                ViewLightGrid& out) noexcept {
    out.forwardLightData.Clear();
    out.localCulling.Clear();
    out.localLights.Clear();
    out.captureLights.Clear();
    out.directionalCount = static_cast<uint32>(lights.directional.Size());
    // capture 한도: 데이터(×7)·판정(×2)이 장치 typed buffer의 절반 안이다(나머지는 광원 몫).
    const usize captureTotal =
        captures.Size() < captureSlots.Size() ? captures.Size() : captureSlots.Size();
    const uint64 captureLimit =
        texelBufferElements / 2 / (ReflectionCaptureDataFloat4Count + LightCullingFloat4Count);
    const usize captureKept =
        captureTotal > captureLimit ? static_cast<usize>(captureLimit) : captureTotal;
    out.droppedCaptures = static_cast<uint32>(captureTotal - captureKept);
    out.captureCount = static_cast<uint32>(captureKept);
    const uint64 captureData = uint64{captureKept} * ReflectionCaptureDataFloat4Count;
    const uint64 captureCulling = uint64{captureKept} * LightCullingFloat4Count;
    // local 상한: 광원 데이터(×6)·판정 데이터(×2)가 장치 typed buffer 안이고, 셀 × local 합이 2³²
    // 미만이다(셀 수는 pixel size 올림 전 최대 — 보수적). 넘으면 뒤를 자른다(24.4절).
    const uint64 maxCells =
        static_cast<uint64>(
            GridTilesOver(static_cast<uint32>(view.renderSize.x), settings.pixelSize)) *
        GridTilesOver(static_cast<uint32>(view.renderSize.y), settings.pixelSize) * settings.sizeZ;
    // capture 행 뒤에 섞기 계수 한 행과 slot 평균 밝기 행이 온다(30.6.8절 RS7e3).
    out.reflectionBrightnessRows =
        captureKept > 0
            ? (settings.reflectionCaptureSlots + ReflectionCaptureBrightnessPerRow - 1) /
                  ReflectionCaptureBrightnessPerRow
            : 0u;
    const uint64 mixingData = 1 + uint64{out.reflectionBrightnessRows};
    // capture 행 앞에는 sky light 조도 행이 늘 있다(30.6.12절).
    const uint64 reflectionData = SkyIrradianceElementCount + captureData + mixingData;
    const uint64 dataLimit = texelBufferElements > reflectionData
                                 ? (texelBufferElements - reflectionData) / ForwardLightFloat4Count
                                 : 0;
    const uint64 byData = dataLimit > out.directionalCount ? dataLimit - out.directionalCount : 0;
    const uint64 byCulling = (texelBufferElements - captureCulling) / LightCullingFloat4Count;
    const uint64 byList = maxCells > 0 ? (uint64{1} << 32) / maxCells - 1 : byCulling;
    uint64 maxLocal = byData < byCulling ? byData : byCulling;
    maxLocal = byList < maxLocal ? byList : maxLocal;
    const usize localTotal = lights.local.Size();
    const usize kept = localTotal > maxLocal ? static_cast<usize>(maxLocal) : localTotal;
    out.droppedLocal = static_cast<uint32>(localTotal - kept);
    out.localCount = static_cast<uint32>(kept);
    const usize total = lights.directional.Size() + kept;
    if (auto resized = out.forwardLightData.TryResize(total * ForwardLightFloat4Count +
                                                      static_cast<usize>(reflectionData));
        !resized) {
        return resized;
    }

    if (auto resized = out.localCulling.TryResize((kept + captureKept) * LightCullingFloat4Count);
        !resized) {
        return resized;
    }

    if (auto resized = out.localLights.TryResize(kept); !resized) {
        return resized;
    }

    if (auto resized = out.captureLights.TryResize(captureKept); !resized) {
        return resized;
    }

    usize slot = 0;
    const auto pack = [&](const RenderLightDesc& desc, const LightShadowRule& rule) noexcept {
        shader::ShaderFloat4* const cells = &out.forwardLightData[slot++ * ForwardLightFloat4Count];
        PackForwardLightData(desc, view.cameraLocation, cells, settings.contactShadows);
        if (rule.usesMask && !rule.isDynamic) {
            cells[ForwardLightFlagsRow].z += static_cast<float>(ForwardLightFlagMaskOnly);
        }
    };
    for (const uint32 row : lights.directional) {
        // 대기 광원은 지면 transmittance를 곱한 색이다(28.5절).
        const RenderLightDesc& source = table.Desc(row);
        const LightShadowRule rule =
            ResolveLightShadowRule(source, settings.unbuiltShadows, settings.readsStaticShadows);
        RenderLightDesc desc = ApplyLightShadowRule(source, rule);
        desc.color = table.LightingColor(row);
        pack(desc, rule);
    }

    // 판정 데이터와 가장 먼 광원(UE FurthestLight — 하한 1000, view z + 반경의 최대)이다.
    double furthest = LightGridFurthestLightMinimum;
    for (usize index = 0; index < kept; ++index) {
        // 거리 fade(53.4절)를 곱한 색이다.
        const RenderLightDesc& source = table.Desc(lights.local[index]);
        const LightShadowRule rule =
            ResolveLightShadowRule(source, settings.unbuiltShadows, settings.readsStaticShadows);
        RenderLightDesc desc = ApplyLightShadowRule(source, rule);
        desc.color = desc.color * static_cast<double>(lights.localFade[index]);
        pack(desc, rule);
        LightGridLight& light = out.localLights[index];
        light.viewPosition =
            view.translatedWorldToView.TransformPoint(desc.position - view.cameraLocation);
        light.radius = desc.attenuationRadius;
        // 원뿔 축은 spot이 비추는 방향(desc.direction의 반대 — UE
        // −ViewSpaceDirAndPreprocAngle.xyz)이다.
        light.viewAxis = view.translatedWorldToView.TransformVector(-desc.direction);
        light.tanConeAngle = 0.0;
        if (desc.kind == RenderLightKind::Rect) {
            light.tanConeAngle = LightGridRectLightMarker;
        } else if (desc.kind == RenderLightKind::Spot) {
            const double outer =
                math::Acos(math::Clamp(static_cast<double>(desc.cosOuterCone), -1.0, 1.0));
            if (outer < math::Pi<double> / LightGridAcuteConeLimitDivisor) {
                light.tanConeAngle = math::Tan(outer);
            }
        }

        out.localCulling[index * LightCullingFloat4Count] =
            Float4(light.viewPosition.x, light.viewPosition.y, light.viewPosition.z, light.radius);
        out.localCulling[index * LightCullingFloat4Count + 1] =
            Float4(light.viewAxis.x, light.viewAxis.y, light.viewAxis.z, light.tanConeAngle);
        furthest = math::Max(furthest, light.viewPosition.z + light.radius);
    }

    out.furthestLight = furthest;
    // 반사 capture(30.3절 RS7b3): 셰이딩 데이터는 local 광원 데이터 뒤, 판정 구는 local 판정 뒤다.
    // 가장 먼 capture는 카메라 거리 + 반경이다(UE FurthestReflectionCaptureDistance).
    out.skyIrradianceStart = static_cast<uint32>(total * ForwardLightFloat4Count);
    for (uint32 row = 0; row < SkyIrradianceElementCount; ++row) {
        out.forwardLightData[out.skyIrradianceStart + row] = shader::ShaderFloat4{};
    }

    out.captureDataStart = out.skyIrradianceStart + SkyIrradianceElementCount;
    const usize mixingRow = out.captureDataStart + static_cast<usize>(captureData);
    out.forwardLightData[mixingRow] =
        shader::ShaderFloat4{settings.reflectionMixing.scale, settings.reflectionMixing.bias,
                             settings.reflectionMixing.largestWeight, 0.0f};
    out.reflectionBrightnessStart = static_cast<uint32>(mixingRow + 1);
    for (uint32 row = 0; row < out.reflectionBrightnessRows; ++row) {
        out.forwardLightData[out.reflectionBrightnessStart + row] = shader::ShaderFloat4{
            ReflectionCaptureEmptyBrightness, ReflectionCaptureEmptyBrightness,
            ReflectionCaptureEmptyBrightness, ReflectionCaptureEmptyBrightness};
    }

    double furthestCapture = 0.0;
    for (usize index = 0; index < captureKept; ++index) {
        const RenderReflectionCaptureDesc& desc = captures[index];
        PackReflectionCaptureData(
            desc, captureSlots[index], view.cameraLocation,
            &out.forwardLightData[out.captureDataStart + index * ReflectionCaptureDataFloat4Count]);
        LightGridLight& capture = out.captureLights[index];
        capture.viewPosition =
            view.translatedWorldToView.TransformPoint(desc.position - view.cameraLocation);
        capture.radius = desc.influenceRadius;
        capture.viewAxis = Vec3d(0.0, 0.0, 1.0);
        capture.tanConeAngle = 0.0;
        out.localCulling[(kept + index) * LightCullingFloat4Count] = Float4(
            capture.viewPosition.x, capture.viewPosition.y, capture.viewPosition.z, capture.radius);
        out.localCulling[(kept + index) * LightCullingFloat4Count + 1] = Float4(0.0, 0.0, 1.0, 0.0);
        furthestCapture = math::Max(
            furthestCapture, (desc.position - view.cameraLocation).Length() + desc.influenceRadius);
    }

    // UE: FarPlane = min(max(FurthestLight, FurthestReflectionCaptureDistance),
    // LightCullingMaxDistance)
    // + 10(LightGridInjection.cpp:1729).
    double farPlane = math::Min(math::Max(furthest, furthestCapture), settings.maxCullingDistance) +
                      LightGridFarPadding;
    // near가 커서 F ≤ N + 1이면 Z 분포가 퇴화한다 — F를 N 너머로 둔다(24.4절).
    const double nearOffset = view.nearPlane + LightGridNearOffset;
    if (farPlane <= nearOffset + 1.0) {
        farPlane = nearOffset + LightGridFurthestLightMinimum;
    }

    LightGridLayout& layout = out.layout;
    // 머리(2·셀) + 셀당 최소 1이 장치 상한 안에 들도록 pixel size를 올린다(24.4절 RS1c2).
    const uint32 width = static_cast<uint32>(view.renderSize.x);
    const uint32 height = static_cast<uint32>(view.renderSize.y);
    uint32 pixelSize = settings.pixelSize;
    out.pixelSizeRaised = false;
    // capture가 있으면 머리가 두 벌이다(30.3절 RS7b3 — 없으면 지금과 같다).
    const uint32 headerSets = captureKept > 0 ? 2u : 1u;
    uint64 cells = 0;
    for (;;) {
        cells = static_cast<uint64>(GridTilesOver(width, pixelSize)) *
                GridTilesOver(height, pixelSize) * settings.sizeZ;
        if (cells * (LightGridHeaderUints * headerSets + headerSets) <= texelBufferElements ||
            (pixelSize >= width && pixelSize >= height)) {
            break;
        }

        pixelSize *= 2;
        out.pixelSizeRaised = true;
    }

    layout.pixelSize = pixelSize;
    layout.sizeX = GridTilesOver(width, pixelSize);
    layout.sizeY = GridTilesOver(height, pixelSize);
    layout.sizeZ = settings.sizeZ;
    layout.nearPlane = view.nearPlane;
    layout.zParams = CalculateLightGridZParams(view.nearPlane, farPlane, settings.sizeZ);
    layout.headerSets = headerSets;
    const uint64 headers = cells * LightGridHeaderUints * headerSets;
    const uint64 room = texelBufferElements > headers ? texelBufferElements - headers : 0;
    const uint64 wanted = cells * (settings.maxLightsPerCell +
                                   (headerSets > 1 ? settings.maxReflectionCapturesPerCell : 0u));
    layout.listCapacity = static_cast<uint32>(wanted < room ? wanted : room);
    return Result<void>::Success();
}

Result<void> BuildLightGridReference(const RenderView& view, const ViewLightGrid& grid,
                                     double relativeMargin, LightGridReference& out) noexcept {
    const LightGridLayout& layout = grid.layout;
    const uint32 cells = layout.CellCount();
    out.indices.Clear();
    if (auto resized = out.counts.TryResize(layout.VirtualCellCount()); !resized) {
        return resized;
    }

    if (auto resized = out.starts.TryResize(layout.VirtualCellCount()); !resized) {
        return resized;
    }

    for (uint32 z = 0; z < layout.sizeZ; ++z) {
        for (uint32 y = 0; y < layout.sizeY; ++y) {
            for (uint32 x = 0; x < layout.sizeX; ++x) {
                const uint32 cell = layout.CellIndex(x, y, z);
                const LightGridCellBounds bounds =
                    ComputeLightGridCellBounds(view, layout, x, y, z);
                out.starts[cell] = static_cast<uint32>(out.indices.Size());
                uint32 count = 0;
                for (uint32 light = 0; light < grid.localCount; ++light) {
                    if (!LightGridOverlapsLight(bounds, grid.localLights[light], relativeMargin)) {
                        continue;
                    }

                    if (auto pushed = out.indices.TryPushBack(light); !pushed) {
                        return pushed;
                    }

                    ++count;
                }

                out.counts[cell] = count;
            }
        }
    }

    // 반사 capture 머리(30.3절 RS7b3 — 가상 셀 셀 수 + c, 목록은 광원 목록 뒤)다.
    if (layout.headerSets > 1) {
        for (uint32 z = 0; z < layout.sizeZ; ++z) {
            for (uint32 y = 0; y < layout.sizeY; ++y) {
                for (uint32 x = 0; x < layout.sizeX; ++x) {
                    const uint32 cell = cells + layout.CellIndex(x, y, z);
                    const LightGridCellBounds bounds =
                        ComputeLightGridCellBounds(view, layout, x, y, z);
                    out.starts[cell] = static_cast<uint32>(out.indices.Size());
                    uint32 count = 0;
                    for (uint32 capture = 0; capture < grid.captureCount; ++capture) {
                        if (!LightGridOverlapsLight(bounds, grid.captureLights[capture],
                                                    relativeMargin)) {
                            continue;
                        }

                        if (auto pushed = out.indices.TryPushBack(capture); !pushed) {
                            return pushed;
                        }

                        ++count;
                    }

                    out.counts[cell] = count;
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
