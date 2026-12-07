#include <Renderer/LightGrid.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/RenderLightTable.h>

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

uint32 DivideRoundUp(uint32 value, uint32 divisor) noexcept {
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

void PackForwardLightData(const RenderLightDesc& desc, const Vec3d& cameraLocation,
                          shader::ShaderFloat4* out) noexcept {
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
    // 5: scale 둘과 예약(RS3 그림자·RS5 volumetric — 24.4절 표).
    out[5] = shader::ShaderFloat4{desc.specularScale, desc.diffuseScale, 0.0f, 0.0f};
    // 6: 그림자(26.7절 — 렌더러가 그림자 프레임을 만든 뒤 채운다, 기본은 그림자 없음).
    out[6] = shader::ShaderFloat4{0.0f, 0.0f, 1.0f, 1.0f};
}

Result<void> BuildViewLightGrid(const RenderView& view, const ViewLights& lights,
                                const RenderLightTable& table, const LightGridSettings& settings,
                                uint32 texelBufferElements, ViewLightGrid& out) noexcept {
    out.forwardLightData.Clear();
    out.localCulling.Clear();
    out.localLights.Clear();
    out.directionalCount = static_cast<uint32>(lights.directional.Size());
    // local 상한: 광원 데이터(×6)·판정 데이터(×2)가 장치 typed buffer 안이고, 셀 × local 합이 2³²
    // 미만이다(셀 수는 pixel size 올림 전 최대 — 보수적). 넘으면 뒤를 자른다(24.4절).
    const uint64 maxCells =
        static_cast<uint64>(
            DivideRoundUp(static_cast<uint32>(view.renderSize.x), settings.pixelSize)) *
        DivideRoundUp(static_cast<uint32>(view.renderSize.y), settings.pixelSize) * settings.sizeZ;
    const uint64 dataLimit = texelBufferElements / ForwardLightFloat4Count;
    const uint64 byData = dataLimit > out.directionalCount ? dataLimit - out.directionalCount : 0;
    const uint64 byCulling = texelBufferElements / LightCullingFloat4Count;
    const uint64 byList = maxCells > 0 ? (uint64{1} << 32) / maxCells - 1 : byCulling;
    uint64 maxLocal = byData < byCulling ? byData : byCulling;
    maxLocal = byList < maxLocal ? byList : maxLocal;
    const usize localTotal = lights.local.Size();
    const usize kept = localTotal > maxLocal ? static_cast<usize>(maxLocal) : localTotal;
    out.droppedLocal = static_cast<uint32>(localTotal - kept);
    out.localCount = static_cast<uint32>(kept);
    const usize total = lights.directional.Size() + kept;
    if (auto resized = out.forwardLightData.TryResize(total * ForwardLightFloat4Count); !resized) {
        return resized;
    }

    if (auto resized = out.localCulling.TryResize(kept * LightCullingFloat4Count); !resized) {
        return resized;
    }

    if (auto resized = out.localLights.TryResize(kept); !resized) {
        return resized;
    }

    usize slot = 0;
    for (const uint32 row : lights.directional) {
        // 대기 광원은 지면 transmittance를 곱한 색이다(28.5절).
        RenderLightDesc desc = table.Desc(row);
        desc.color = table.LightingColor(row);
        PackForwardLightData(desc, view.cameraLocation,
                             &out.forwardLightData[slot++ * ForwardLightFloat4Count]);
    }

    // 판정 데이터와 가장 먼 광원(UE FurthestLight — 하한 1000, view z + 반경의 최대)이다.
    double furthest = LightGridFurthestLightMinimum;
    for (usize index = 0; index < kept; ++index) {
        const RenderLightDesc& desc = table.Desc(lights.local[index]);
        PackForwardLightData(desc, view.cameraLocation,
                             &out.forwardLightData[slot++ * ForwardLightFloat4Count]);
        LightGridLight& light = out.localLights[index];
        light.viewPosition =
            view.translatedWorldToView.TransformPoint(desc.position - view.cameraLocation);
        light.radius = desc.attenuationRadius;
        // 원뿔 축은 spot이 비추는 방향(desc.direction의 반대 — UE
        // −ViewSpaceDirAndPreprocAngle.xyz)이다.
        light.viewAxis = view.translatedWorldToView.TransformVector(-desc.direction);
        light.tanConeAngle = 0.0;
        if (desc.kind == RenderLightKind::Spot) {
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
    // UE: FarPlane = min(max(FurthestLight, 반사 capture — RS7), LightCullingMaxDistance) + 10.
    double farPlane = math::Min(furthest, settings.maxCullingDistance) + LightGridFarPadding;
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
    uint64 cells = 0;
    for (;;) {
        cells = static_cast<uint64>(DivideRoundUp(width, pixelSize)) *
                DivideRoundUp(height, pixelSize) * settings.sizeZ;
        if (cells * (LightGridHeaderUints + 1) <= texelBufferElements ||
            (pixelSize >= width && pixelSize >= height)) {
            break;
        }

        pixelSize *= 2;
        out.pixelSizeRaised = true;
    }

    layout.pixelSize = pixelSize;
    layout.sizeX = DivideRoundUp(width, pixelSize);
    layout.sizeY = DivideRoundUp(height, pixelSize);
    layout.sizeZ = settings.sizeZ;
    layout.nearPlane = view.nearPlane;
    layout.zParams = CalculateLightGridZParams(view.nearPlane, farPlane, settings.sizeZ);
    const uint64 headers = cells * LightGridHeaderUints;
    const uint64 room = texelBufferElements > headers ? texelBufferElements - headers : 0;
    const uint64 wanted = cells * settings.maxLightsPerCell;
    layout.listCapacity = static_cast<uint32>(wanted < room ? wanted : room);
    return Result<void>::Success();
}

Result<void> BuildLightGridReference(const RenderView& view, const ViewLightGrid& grid,
                                     double relativeMargin, LightGridReference& out) noexcept {
    const LightGridLayout& layout = grid.layout;
    const uint32 cells = layout.CellCount();
    out.indices.Clear();
    if (auto resized = out.counts.TryResize(cells); !resized) {
        return resized;
    }

    if (auto resized = out.starts.TryResize(cells); !resized) {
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

    return Result<void>::Success();
}

} // namespace rocks::render
