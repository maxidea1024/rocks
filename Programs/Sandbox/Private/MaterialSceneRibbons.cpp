#include "MaterialSceneRibbons.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

using namespace rocks;

namespace sandbox {

namespace {

using namespace particle_scene;
using render::RenderParticleBatch;
using render::RenderRibbonAttribute;
using render::RenderRibbonDrawDirection;
using render::RenderRibbonFacing;
using render::RenderRibbonUvDistribution;

enum class RibbonSceneObject : uint8 {
    RibbonWorld,
    RibbonLocal,
    Wall,
    Count
};

constexpr uint32 RibbonSceneObjectCount = static_cast<uint32>(RibbonSceneObject::Count);

// 입자 하나의 값이다. 위치와 방향은 world 공간이고, local 공간 묶음은 쓸 때 옮긴다.
struct RibbonPoint {
    Vec3d position{};
    Vec4 color = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
    float width = 20.0f;
    float twist = 0.0f;
    Vec3d velocity{};
    Vec3d facing = Vec3d(-1.0, 0.0, 0.0);
    Vec3d tangent = Vec3d(0.0, 1.0, 0.0);
    float u0 = 0.0f;
    Vec2 v0Range = Vec2(0.0f, 1.0f);
    Vec3d previousPosition{};
    // M_ParticleValues의 dynamic parameter 0이다(y 크기, w UV).
    Vec4 select{};
};

// 값 배열의 성분 번호다.
constexpr uint32 PositionComponent = 0;
constexpr uint32 ColorComponent = 3;
constexpr uint32 WidthComponent = 7;
constexpr uint32 TwistComponent = 8;
constexpr uint32 VelocityComponent = 9;
constexpr uint32 FacingComponent = 12;
constexpr uint32 U0Component = 15;
constexpr uint32 V0RangeComponent = 16;
constexpr uint32 PreviousPositionComponent = 18;
constexpr uint32 SelectComponent = 21;
constexpr uint32 RibbonFloatCount = 25;

// 묶음 하나다. 리본마다 점 수가 같다.
struct RibbonCase {
    RibbonPoint points[RibbonSceneBatch::MaxPoints];
    uint32 pointCount = 2;
    uint32 ribbonCount = 1;
    RenderRibbonFacing facing = RenderRibbonFacing::Custom;
    RenderRibbonDrawDirection drawDirection = RenderRibbonDrawDirection::FrontToBack;
    RenderRibbonUvDistribution distribution = RenderRibbonUvDistribution::ScaledUniformly;
    float uScale = 1.0f;
    // 리본마다의 U offset이다.
    float uOffset[2] = {0.0f, 0.0f};
    float uDistribution = 1.0f;
    uint32 divisions = 1;
    bool localSpace = false;
    bool accurateMotion = false;
    bool overrideUv = false;
    // 단면이 옆으로 떨어진 띠 둘이다.
    bool strips = false;

    uint32 PointsPerRibbon() const noexcept {
        return pointCount / ribbonCount;
    }

    // 리본 시작부터 그 점까지의 거리다.
    double DistanceTo(uint32 point) const noexcept {
        double distance = 0.0;
        for (uint32 index = point; index % PointsPerRibbon() != 0; --index) {
            distance += (points[index].position - points[index - 1].position).Length();
        }

        return distance;
    }
};

constexpr double SlicePositions[2] = {-0.5, 0.5};
constexpr double StripPositions[4] = {-0.5, -0.2, 0.2, 0.5};

void WriteComponents(ParticleSceneFrame& frame, const RenderParticleBatch& batch, uint32 point,
                     uint32 component, const Vec3d& value) noexcept {
    const Vec3 narrow = ToFloat(value);
    const float values[3] = {narrow.x, narrow.y, narrow.z};
    for (uint32 index = 0; index < 3; ++index) {
        frame.values[batch.firstValue + static_cast<usize>(component + index) * batch.floatStride +
                     point] = values[index];
    }
}

void WriteComponents(ParticleSceneFrame& frame, const RenderParticleBatch& batch, uint32 point,
                     uint32 component, Span<const float> values) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        frame.values[batch.firstValue + (component + index) * batch.floatStride + point] =
            values[index];
    }
}

// 리본 구조(순서·접선·구간·단면)를 채운다. 입자는 거꾸로 놓아 순 번호와 입자 번호를 다르게 한다.
void FillRibbon(const RibbonCase& test, const Mat4d& worldToSimulation,
                RibbonSceneBatch& out) noexcept {
    const uint32 pointsPerRibbon = test.PointsPerRibbon();
    uint32 segmentCount = 0;
    for (uint32 point = 0; point < test.pointCount; ++point) {
        const RibbonPoint& value = test.points[point];
        out.order[point] = test.pointCount - 1 - point;
        out.tangents[point] =
            Vec4(ToFloat(worldToSimulation.TransformVector(SafeNormal(value.tangent))),
                 static_cast<float>(test.DistanceTo(point)));
        out.ribbonIndices[point] = point / pointsPerRibbon;
        if ((point + 1) % pointsPerRibbon != 0) {
            out.segments[segmentCount++] = point;
        }
    }

    for (uint32 index = 0; index < test.ribbonCount; ++index) {
        render::RenderRibbonInfo& info = out.infos[index];
        info.firstIndex = index * pointsPerRibbon;
        info.lastIndex = info.firstIndex + pointsPerRibbon - 1;
        info.firstSegment = index * (pointsPerRibbon - 1);
        info.segmentCount = pointsPerRibbon - 1;
        info.start = test.points[info.firstIndex].position;
        info.end = test.points[info.lastIndex].position;
        info.uScale[0] = test.uScale;
        info.uOffset[0] = test.uOffset[index];
        info.uDistribution[0] = test.uDistribution;
    }

    const Span<const double> positions =
        test.strips ? Span<const double>(StripPositions) : Span<const double>(SlicePositions);
    for (uint32 index = 0; index < positions.Size(); ++index) {
        out.slice[index].position = Vec2(static_cast<float>(positions[index]), 0.0f);
        out.slice[index].textureV = static_cast<float>(positions[index] + 0.5);
    }

    out.pairs[0] = render::RenderRibbonSlicePair{0, 1};
    out.pairs[1] = render::RenderRibbonSlicePair{2, 3};
    render::RenderRibbonBatch& ribbon = out.ribbon;
    ribbon.sortedIndices = Span<const uint32>(out.order, test.pointCount);
    ribbon.tangentsAndDistances = Span<const Vec4>(out.tangents, test.pointCount);
    // 리본이 하나면 리본 번호 표를 비운다.
    ribbon.ribbonIndices =
        Span<const uint32>(out.ribbonIndices, test.ribbonCount == 1 ? 0 : test.pointCount);
    ribbon.segments = Span<const uint32>(out.segments, segmentCount);
    ribbon.ribbons = Span<const render::RenderRibbonInfo>(out.infos, test.ribbonCount);
    ribbon.sliceVertices = Span<const render::RenderRibbonSliceVertex>(out.slice, positions.Size());
    ribbon.slicePairs = Span<const render::RenderRibbonSlicePair>(out.pairs, positions.Size() / 2);
}

void BindRibbon(const RibbonCase& test, render::RenderRibbonBatch& ribbon) noexcept {
    render::RenderRibbonAttributes& attributes = ribbon.attributes;
    attributes.Bind(RenderRibbonAttribute::Position, PositionComponent);
    attributes.Bind(RenderRibbonAttribute::Color, ColorComponent);
    attributes.Bind(RenderRibbonAttribute::Width, WidthComponent);
    attributes.Bind(RenderRibbonAttribute::Twist, TwistComponent);
    attributes.Bind(RenderRibbonAttribute::Velocity, VelocityComponent);
    attributes.Bind(RenderRibbonAttribute::Facing, FacingComponent);
    attributes.Bind(RenderRibbonAttribute::DynamicParameter0, SelectComponent);
    attributes.Bind(RenderRibbonAttribute::PreviousPosition, PreviousPositionComponent);
    attributes.Bind(RenderRibbonAttribute::PreviousWidth, WidthComponent);
    attributes.Bind(RenderRibbonAttribute::PreviousTwist, TwistComponent);
    attributes.Bind(RenderRibbonAttribute::PreviousFacing, FacingComponent);
    if (test.overrideUv) {
        attributes.Bind(RenderRibbonAttribute::U0Override, U0Component);
        attributes.Bind(RenderRibbonAttribute::V0RangeOverride, V0RangeComponent);
    }

    render::RenderRibbonSettings& settings = ribbon.settings;
    settings.facing = test.facing;
    settings.drawDirection = test.drawDirection;
    settings.localSpace = test.localSpace;
    settings.accurateMotion = test.accurateMotion;
    settings.dynamicParameterMask = 0x000F;
    settings.worldOrigin = WorldOrigin;
    settings.uvs[0].distribution = test.distribution;
    ribbon.tessellation.automatic = false;
    ribbon.tessellation.constantFactor = true;
    ribbon.tessellation.maxFactor = test.divisions;
}

// 묶음을 더한다. 입자 끝에 빈 칸 하나를 둬 간격이 입자 수와 다르게 한다.
bool AppendRibbon(ParticleSceneFrame& frame, const RibbonCase& test,
                  render::RenderMaterialId material, bool castShadow) noexcept {
    RibbonSceneBatch* const data = frame.AddRibbon();
    const uint32 stride = test.pointCount + 1;
    RenderParticleBatch batch;
    const RibbonSceneObject object =
        test.localSpace ? RibbonSceneObject::RibbonLocal : RibbonSceneObject::RibbonWorld;
    batch.object = render::RenderInstanceId{SlotHandle{static_cast<uint32>(object), 1}};
    batch.material = material;
    batch.shape = render::RenderParticleShape::Ribbon;
    batch.castShadow = castShadow;
    batch.deltaSeconds = DeltaSeconds;
    batch.count = test.pointCount;
    batch.firstValue = static_cast<uint32>(frame.values.Size());
    batch.floatStride = stride;
    if (data == nullptr ||
        !frame.values.TryResize(batch.firstValue + static_cast<usize>(stride) * RibbonFloatCount)) {
        return false;
    }

    const Mat4d worldToSimulation = test.localSpace ? LocalTransform().TryInverse().Value()
                                                    : Mat4d::Translation(WorldOrigin * -1.0);
    for (uint32 point = 0; point < test.pointCount; ++point) {
        const RibbonPoint& value = test.points[point];
        const uint32 particle = test.pointCount - 1 - point;
        WriteComponents(frame, batch, particle, PositionComponent,
                        worldToSimulation.TransformPoint(value.position));
        WriteComponents(frame, batch, particle, VelocityComponent,
                        worldToSimulation.TransformVector(value.velocity));
        WriteComponents(frame, batch, particle, FacingComponent,
                        worldToSimulation.TransformVector(value.facing));
        WriteComponents(frame, batch, particle, PreviousPositionComponent,
                        worldToSimulation.TransformPoint(value.previousPosition));
        const float color[] = {value.color.x, value.color.y, value.color.z,
                               value.color.w, value.width,   value.twist};
        WriteComponents(frame, batch, particle, ColorComponent, Span<const float>(color));
        const float uv[] = {value.u0, value.v0Range.x, value.v0Range.y};
        WriteComponents(frame, batch, particle, U0Component, Span<const float>(uv));
        const float select[] = {value.select.x, value.select.y, value.select.z, value.select.w};
        WriteComponents(frame, batch, particle, SelectComponent, Span<const float>(select));
    }

    for (uint32 component = 0; component < RibbonFloatCount; ++component) {
        frame.values[batch.firstValue + static_cast<usize>(component) * stride + test.pointCount] =
            1.0e6f;
    }

    BindRibbon(test, data->ribbon);
    FillRibbon(test, worldToSimulation, *data);
    batch.ribbon = &data->ribbon;
    return frame.batches.TryPushBack(batch).IsOk();
}

// ---- 기준 모양(UE NiagaraRibbonVertexFactory.ush) ----

// 중심선의 한 점과 단면 x축 × 폭이다.
struct RibbonStation {
    Vec3d center;
    Vec3d right;
};

RibbonStation StationOf(const RibbonCase& test, uint32 point, double alpha) noexcept {
    const RibbonPoint& a = test.points[point];
    const RibbonPoint& b = test.points[alpha > 0.0 ? point + 1 : point];
    const Vec3d tangentA = SafeNormal(a.tangent);
    const Vec3d tangentB = SafeNormal(b.tangent);
    const double scale = (b.position - a.position).Length();
    const double rest = 1.0 - alpha;
    RibbonStation station;
    station.center = a.position * ((1.0 + 2.0 * alpha) * rest * rest) +
                     tangentA * (scale * alpha * rest * rest) +
                     b.position * (alpha * alpha * (3.0 - 2.0 * alpha)) -
                     tangentB * (scale * alpha * alpha * rest);
    const Vec3d direction = SafeNormal(tangentA * rest + tangentB * alpha);
    const Vec3d custom = SafeNormal(a.facing * rest + b.facing * alpha);
    const Vec3d facing =
        test.facing == RenderRibbonFacing::Screen ? SafeNormal(station.center * -1.0) : custom;
    const Vec3d side = SafeNormal(Cross(facing, direction));
    const bool customSide = test.facing == RenderRibbonFacing::CustomSideVector;
    const Vec3d right = customSide ? facing * -1.0 : side;
    const Vec3d front = customSide ? side : facing;
    const double twist = static_cast<double>(a.twist) * rest + static_cast<double>(b.twist) * alpha;
    const double width = static_cast<double>(a.width) * rest + static_cast<double>(b.width) * alpha;
    station.right =
        (right * platform::PlatformMath::Cos(twist) + front * platform::PlatformMath::Sin(twist)) *
        width;
    return station;
}

struct RibbonQuads {
    static constexpr uint32 MaxQuads = 16;

    WorldQuad quads[MaxQuads];
    uint32 count = 0;

    Span<const WorldQuad> View() const noexcept {
        return Span<const WorldQuad>(quads, count);
    }
};

RibbonQuads QuadsOf(const RibbonCase& test) noexcept {
    const Span<const double> slice =
        test.strips ? Span<const double>(StripPositions) : Span<const double>(SlicePositions);
    RibbonQuads result;
    for (uint32 point = 0; point + 1 < test.pointCount; ++point) {
        if ((point + 1) % test.PointsPerRibbon() == 0) {
            continue;
        }

        for (uint32 division = 0; division < test.divisions; ++division) {
            const double step = 1.0 / test.divisions;
            const RibbonStation start = StationOf(test, point, division * step);
            const RibbonStation end = StationOf(test, point, (division + 1) * step);
            for (usize pair = 0; pair + 1 < slice.Size(); pair += 2) {
                if (result.count == RibbonQuads::MaxQuads) {
                    return result;
                }

                WorldQuad& quad = result.quads[result.count++];
                quad.corners[0] = start.center + start.right * slice[pair];
                quad.corners[1] = end.center + end.right * slice[pair];
                quad.corners[2] = end.center + end.right * slice[pair + 1];
                quad.corners[3] = start.center + start.right * slice[pair + 1];
            }
        }
    }

    return result;
}

// ---- 0줄: 모양 ----

constexpr uint32 MovingColumn = 0;
constexpr uint32 AccurateColumn = 2;
constexpr Vec3d MovingVelocity(0.0, 100.0, 100.0);
constexpr Vec3d AccurateMove(0.0, -6.0, 4.0);

// 칸 가운데에서 offset만큼 떨어진 두 점의 곧은 리본이다.
RibbonCase StraightCase(uint32 column, uint32 row, const Vec3d& offset) noexcept {
    RibbonCase result;
    const Vec3d center = CellCenter(column, row);
    result.points[0].position = center - offset;
    result.points[1].position = center + offset;
    for (RibbonPoint& point : result.points) {
        point.tangent = offset;
    }

    return result;
}

RibbonCase ShapeCase(uint32 column) noexcept {
    RibbonCase result = StraightCase(column, 0, Vec3d(0.0, 20.0, 0.0));
    switch (column) {
    case MovingColumn:
        break;
    case 1:
        result = StraightCase(column, 0, Vec3d(0.0, 20.0, 10.0));
        result.facing = RenderRibbonFacing::Screen;
        break;
    case AccurateColumn:
        result.facing = RenderRibbonFacing::CustomSideVector;
        result.accurateMotion = true;
        break;
    case 3:
        result.points[0].twist = 0.3f;
        result.points[1].twist = 0.8f;
        break;
    case 4:
        result.points[0].width = 10.0f;
        result.points[1].width = 34.0f;
        break;
    case 5:
        result = StraightCase(column, 0, Vec3d(-20.0, 12.0, 0.0));
        result.facing = RenderRibbonFacing::Screen;
        break;
    case 6:
        result.localSpace = true;
        break;
    default:
        result.strips = true;
        break;
    }

    const Vec4 color(0.9f - 0.1f * static_cast<float>(column), 0.5f,
                     0.2f + 0.1f * static_cast<float>(column % 4), 1.0f);
    for (RibbonPoint& point : result.points) {
        point.color = color;
        point.velocity = column == MovingColumn ? MovingVelocity : Vec3d(0.0, 0.0, 0.0);
        point.previousPosition = point.position + AccurateMove;
        switch (column) {
        case AccurateColumn:
            // 리본의 옆 방향이다.
            point.facing = Vec3d(0.3, 0.2, 1.0);
            break;
        case 4:
            point.facing = Vec3d(-1.0, 0.4, 0.2);
            break;
        case 6:
            point.facing = Vec3d(-1.0, 0.2, 0.3);
            break;
        case 7:
            point.width = 50.0f;
            break;
        default:
            break;
        }
    }

    return result;
}

// ---- 1줄: 값 ----

constexpr uint32 UniformColumn = 0;
constexpr uint32 InterpolationColumn = 1;
constexpr uint32 LengthColumn = 2;
constexpr uint32 OverrideColumn = 3;
// 마지막 칸은 위아래 리본 둘이다.
constexpr uint32 ValueColumnCount = 5;
constexpr uint32 CurveColumn = 5;
constexpr uint32 CurveColumnCount = 3;
constexpr uint32 CurveDivisions = 8;
constexpr double HalfLength = 24.0;
constexpr double UniformScale = 0.5;
constexpr double UniformOffset = 0.1;
constexpr double PairHeight = 14.0;
constexpr double PairOffset = 0.4;
constexpr Vec4 HeadColor(0.1f, 0.6f, 0.0f, 1.0f);
constexpr Vec4 TailColor(0.7f, 0.2f, 0.4f, 1.0f);
constexpr Vec4 CurveColor(0.2f, 0.7f, 0.9f, 1.0f);

RibbonCase ValueCase(uint32 column) noexcept {
    RibbonCase result = StraightCase(column, 1, Vec3d(0.0, HalfLength, 0.0));
    for (RibbonPoint& point : result.points) {
        point.select = column == InterpolationColumn ? Vec4(0.0f, 1.0f, 0.0f, 0.0f)
                                                     : Vec4(0.0f, 0.0f, 0.0f, 1.0f);
    }

    switch (column) {
    case UniformColumn:
        result.uScale = static_cast<float>(UniformScale);
        result.uOffset[0] = static_cast<float>(UniformOffset);
        break;
    case InterpolationColumn:
        result.points[0].color = HeadColor;
        result.points[1].color = TailColor;
        break;
    case LengthColumn:
        // 가운데 점이 한쪽에 치우쳐도 U는 길이를 따라 고르다.
        result.pointCount = 3;
        result.points[2].position = result.points[1].position;
        result.points[1].position = result.points[0].position + Vec3d(0.0, HalfLength * 0.5, 0.0);
        result.distribution = RenderRibbonUvDistribution::ScaledUsingRibbonLength;
        result.uDistribution = static_cast<float>(1.0 / (2.0 * HalfLength));
        break;
    case OverrideColumn:
        result.overrideUv = true;
        result.points[0].u0 = 0.9f;
        result.points[1].u0 = 0.2f;
        result.points[0].v0Range = Vec2(0.25f, 0.75f);
        result.points[1].v0Range = Vec2(0.25f, 0.75f);
        break;
    default:
        // 위아래 리본이다.
        result.pointCount = 4;
        result.ribbonCount = 2;
        result.points[2].position = result.points[0].position - Vec3d(0.0, 0.0, PairHeight);
        result.points[3].position = result.points[1].position - Vec3d(0.0, 0.0, PairHeight);
        result.points[0].position.z += PairHeight;
        result.points[1].position.z += PairHeight;
        result.uScale = static_cast<float>(UniformScale);
        result.uOffset[1] = static_cast<float>(PairOffset);
        break;
    }

    return result;
}

// M_ParticleValues가 그 칸에서 내는 값이다. along은 리본을 따라, across는 단면을 따라 0–1이다.
Vec3d RibbonValueColor(uint32 column, const Vec2d& fromCenter) noexcept {
    const double along = fromCenter.x / (2.0 * HalfLength) + 0.5;
    const double across = 0.5 - fromCenter.y / 20.0;
    switch (column) {
    case UniformColumn:
        return Vec3d(UniformOffset + UniformScale * along, across, 0.0);
    case InterpolationColumn:
        return Rgb(HeadColor) * (1.0 - along) + Rgb(TailColor) * along + Vec3d(0.2, 0.2, 0.0);
    case LengthColumn:
        return Vec3d(along, across, 0.0);
    case OverrideColumn:
        return Vec3d(0.9 - 0.7 * along, 0.25 + 0.5 * across, 0.0);
    default: {
        const bool upper = fromCenter.y > 0.0;
        const double local = fromCenter.y + (upper ? -PairHeight : PairHeight);
        return Vec3d((upper ? 0.0 : PairOffset) + UniformScale * along, 0.5 - local / 20.0, 0.0);
    }
    }
}

// 세 칸에 걸친 곡선이다. 나누지 않으면 두 점을 잇는 직선이 된다.
RibbonCase CurveCase() noexcept {
    RibbonCase result = StraightCase(CurveColumn + 1, 1, Vec3d(0.0, 50.0, 0.0));
    result.divisions = CurveDivisions;
    for (RibbonPoint& point : result.points) {
        point.position.z -= 20.0;
        point.width = 14.0f;
        point.color = CurveColor;
    }

    result.points[0].tangent = Vec3d(0.0, 1.0, 1.5);
    result.points[1].tangent = Vec3d(0.0, 1.0, -1.5);
    return result;
}

// ---- 2줄: 순서 ----

constexpr uint32 OverlapColumn = 0;
constexpr uint32 FirstFoldColumn = 1;
constexpr uint32 FoldColumnCount = 2;
constexpr double RibbonOpacity = 0.5;
constexpr Vec3d OverlapColors[2] = {Vec3d(0.8, 0.2, 0.1), Vec3d(0.1, 0.3, 0.9)};
constexpr Vec3d FoldColors[3] = {Vec3d(0.8, 0.1, 0.0), Vec3d(0.0, 0.0, 0.0), Vec3d(0.1, 0.2, 0.9)};
constexpr double FoldDepthScales[3] = {0.9, 0.95, 1.0};

Vec4 WithOpacity(const Vec3d& color) noexcept {
    return Vec4(ToFloat(color), static_cast<float>(RibbonOpacity));
}

// 앞에 있는 리본을 먼저 넣는다. 리본끼리는 넣은 순서대로 그린다.
RibbonCase OverlapCase() noexcept {
    RibbonCase result = StraightCase(OverlapColumn, 2, Vec3d(0.0, 20.0, 0.0));
    result.pointCount = 4;
    result.ribbonCount = 2;
    for (uint32 index = 0; index < 2; ++index) {
        result.points[index + 2].position = result.points[index].position;
        result.points[index].position = result.points[index].position * 0.9;
    }

    for (uint32 index = 0; index < 4; ++index) {
        result.points[index].color = WithOpacity(OverlapColors[index / 2]);
    }

    return result;
}

// 멀어지며 한 번 접힌 리본이다. 첫 구간이 가깝다.
RibbonCase FoldCase(uint32 index) noexcept {
    const Vec3d offset(0.0, 20.0, 0.0);
    RibbonCase result = StraightCase(FirstFoldColumn + index, 2, offset);
    result.pointCount = 3;
    result.points[2].position = result.points[0].position;
    for (uint32 point = 0; point < 3; ++point) {
        result.points[point].position = result.points[point].position * FoldDepthScales[point];
        result.points[point].color = WithOpacity(FoldColors[point]);
    }

    result.drawDirection = index == 0 ? RenderRibbonDrawDirection::FrontToBack
                                      : RenderRibbonDrawDirection::BackToFront;
    return result;
}

// 칸 가운데 화소에서 본 구간의 색이다(point부터 다음 점까지 선형 보간).
Vec3d FoldColorAt(const RibbonCase& test, uint32 point, const IntVec2& pixel) noexcept {
    const Vec3d& a = test.points[point].position;
    const Vec3d& b = test.points[point + 1].position;
    const double slope = (pixel.x + 0.5) / (ParticleSceneSize.x * 0.5) - 1.0;
    const double distanceA = a.y - slope * a.x;
    const double distanceB = b.y - slope * b.x;
    const double alpha = distanceA / (distanceA - distanceB);
    return FoldColors[point] * (1.0 - alpha) + FoldColors[point + 1] * alpha;
}

// ---- 판정 ----

void CheckShapeRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    uint32 wrong = 0;
    bool covered = true;
    for (uint32 column = 0; column < Columns; ++column) {
        const RibbonCase test = ShapeCase(column);
        const RibbonQuads quads = QuadsOf(test);
        const Vec3d color = Rgb(test.points[0].color);
        const QuadMeasure measured = MeasureQuads(image, column, 0, 1, quads.View(),
                                                  [&](const Vec2d&) noexcept { return color; });
        covered = covered && measured.covered > 40;
        wrong += measured.wrong;
    }

    check(covered && wrong == 0,
          "scene PB ribbon corners match every facing, twist, width and slice");
}

void CheckRibbonValueRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    uint32 wrong = 0;
    bool covered = true;
    for (uint32 column = 0; column < ValueColumnCount; ++column) {
        const RibbonQuads quads = QuadsOf(ValueCase(column));
        const IntVec2 middle = CellMiddle(column, 1);
        constexpr double CmPerPixel = CellCm / CellPixels;
        const QuadMeasure measured =
            MeasureQuads(image, column, 1, 1, quads.View(), [&](const Vec2d& pixel) noexcept {
                return RibbonValueColor(column, Vec2d((pixel.x - middle.x) * CmPerPixel,
                                                      (middle.y - pixel.y) * CmPerPixel));
            });
        covered = covered && measured.covered > 40;
        wrong += measured.wrong;
    }

    check(covered && wrong == 0, "scene PB ribbon UVs and values interpolate along the ribbon");

    const RibbonQuads quads = QuadsOf(CurveCase());
    const QuadMeasure curve = MeasureQuads(image, CurveColumn, 1, CurveColumnCount, quads.View(),
                                           [](const Vec2d&) noexcept { return Rgb(CurveColor); });
    check(curve.covered > 80 && curve.wrong == 0,
          "scene PB a tessellated ribbon follows its tangents");
}

void CheckOrderRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    const Vec3d black(0.0, 0.0, 0.0);
    const Vec3d overlapExpected =
        Blend(Blend(black, OverlapColors[0], RibbonOpacity), OverlapColors[1], RibbonOpacity);
    const Vec3d overlap = ColorAt(image, CellMiddle(OverlapColumn, 2));
    printf("    ribbon overlap: (%.3f, %.3f, %.3f), expected (%.3f, %.3f, %.3f)\n", overlap.x,
           overlap.y, overlap.z, overlapExpected.x, overlapExpected.y, overlapExpected.z);
    check(ColorError(overlap, overlapExpected) <= ColorTolerance,
          "scene PB translucent ribbons blend in batch order");

    double error = 0.0;
    for (uint32 index = 0; index < FoldColumnCount; ++index) {
        const RibbonCase test = FoldCase(index);
        const IntVec2 pixel = CellMiddle(FirstFoldColumn + index, 2);
        const Vec3d colors[2] = {FoldColorAt(test, 0, pixel), FoldColorAt(test, 1, pixel)};
        // 머리가 가까울 때 FrontToBack은 구간을 거꾸로 그린다(UE UseInvertOrder).
        const uint32 first = test.drawDirection == RenderRibbonDrawDirection::FrontToBack ? 1u : 0u;
        const Vec3d expected =
            Blend(Blend(black, colors[first], RibbonOpacity), colors[1 - first], RibbonOpacity);
        const Vec3d got = ColorAt(image, pixel);
        printf("    ribbon fold %u: (%.3f, %.3f, %.3f), expected (%.3f, %.3f, %.3f)\n", index,
               got.x, got.y, got.z, expected.x, expected.y, expected.z);
        error = math::Max(error, ColorError(got, expected));
    }

    check(error <= ColorTolerance, "scene PB a folded ribbon draws its segments in its direction");
}

void CheckRibbonVelocity(const Array<uint8>& velocity, ParticleSceneCheck check) noexcept {
    const Vec3d moving = CellCenter(MovingColumn, 0);
    const Vec3d step = MovingVelocity * static_cast<double>(DeltaSeconds);
    check(VelocityError(velocity, MovingColumn, 0, moving, moving - step) <= VelocityTolerance,
          "scene PB ribbon velocity moves back by its speed");
    const Vec3d accurate = CellCenter(AccurateColumn, 0);
    check(VelocityError(velocity, AccurateColumn, 0, accurate, accurate + AccurateMove) <=
              VelocityTolerance,
          "scene PB accurate ribbon velocity uses the previous points");
}

void CheckRibbonScene(const Array<uint8> (&colors)[ParticleSceneFrames],
                      const Array<uint8>& velocity, ParticleSceneCheck check) noexcept {
    if (!CheckImageSizes(colors, velocity, check)) {
        return;
    }

    CheckShapeRow(colors[1], check);
    CheckRibbonValueRow(colors[1], check);
    CheckOrderRow(colors[1], check);
    CheckMaskedParticle(colors, check);
    CheckRibbonVelocity(velocity, check);
}

// ---- 장면 ----

render::RenderInstanceDesc RibbonSceneObjectDesc(uint32 index) noexcept {
    render::RenderInstanceDesc desc;
    switch (static_cast<RibbonSceneObject>(index)) {
    case RibbonSceneObject::RibbonWorld:
        desc = ParticleObject(Vec3d(PlaneDistance, 0.0, 0.0), 400.0);
        break;
    case RibbonSceneObject::RibbonLocal:
        desc = ParticleObject(Vec3d(0.0, 0.0, 0.0), 200.0);
        desc.localToWorld = LocalTransform();
        break;
    default:
        desc = WallObject();
        break;
    }

    desc.actorWorldPosition = desc.localToWorld.GetTranslation();
    return desc;
}

bool BuildRibbonFrame(uint32 step, const ParticleSceneMaterials& materials,
                      ParticleSceneFrame& frame) noexcept {
    bool ok = true;
    for (uint32 column = 0; column < Columns; ++column) {
        ok = ok && AppendRibbon(frame, ShapeCase(column), materials.values, false);
    }

    for (uint32 column = 0; column < ValueColumnCount; ++column) {
        ok = ok && AppendRibbon(frame, ValueCase(column), materials.values, false);
    }

    ok = ok && AppendRibbon(frame, CurveCase(), materials.values, false) &&
         AppendRibbon(frame, OverlapCase(), materials.translucent, false);
    for (uint32 index = 0; index < FoldColumnCount; ++index) {
        ok = ok && AppendRibbon(frame, FoldCase(index), materials.translucent, false);
    }

    // U는 +Y로 0–1이라 +Y 절반이 남는다.
    RibbonCase masked;
    masked.points[0].position = MaskedPosition - Vec3d(0.0, MaskedWidth * 0.5, 0.0);
    masked.points[1].position = MaskedPosition + Vec3d(0.0, MaskedWidth * 0.5, 0.0);
    for (RibbonPoint& point : masked.points) {
        point.width = static_cast<float>(MaskedHeight);
        point.color = MaskedColor;
    }

    return ok && AppendRibbon(frame, masked, materials.masked, step != 0);
}

} // namespace

ParticleSceneCase RibbonSceneCase() noexcept {
    ParticleSceneCase result;
    result.name = "PB (ribbon particles)";
    result.id = render::RenderSceneId{68, 1, 0};
    result.objectCount = RibbonSceneObjectCount;
    result.object = &RibbonSceneObjectDesc;
    result.wall = static_cast<uint32>(RibbonSceneObject::Wall);
    result.build = &BuildRibbonFrame;
    result.check = &CheckRibbonScene;
    return result;
}

} // namespace sandbox
