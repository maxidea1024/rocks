#include "MaterialSceneRadiaCards.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <Renderer/InstanceChunk.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

// cube 메시의 반 폭, 카드의 평면 반 폭, 카드 상자의 앞면까지의 거리와 깊이 반 크기(메시 공간
// cm)다.
constexpr double RadiaSceneCubeHalf = 50.0;
constexpr float RadiaSceneCardHalf = 60.0f;
constexpr float RadiaSceneCardFront = 60.0f;
constexpr float RadiaSceneCardDepthHalf = 15.0f;
// 카메라가 카드 앞면에서 물러나는 거리다(RDD48).
constexpr double RadiaScenePaddingRatio = 1.0e-4;
constexpr double RadiaSceneMinPadding = 0.01;

// M_RadiaCard의 값이다: 색 = 메시 공간 자리 ÷ 120 + 0.5, world 법선, 자체 발광.
constexpr double RadiaScenePositionScale = 1.0 / 120.0;
const Vec3d RadiaSceneNormal(0.36, 0.48, 0.8);
const Vec3d RadiaSceneEmissive(0.5, 0.25, 1.0);
// 기본 specular(0.5)의 F0가 확산에 더하는 양이다.
constexpr double RadiaSceneRoughSpecular = 0.45;
constexpr double RadiaSceneDielectricF0 = 0.04;
// 기본 cached exposure 4 EV의 배율이다.
constexpr double RadiaScenePreExposure = 1.0 / 16.0;

// 묶음 컴포넌트의 변환이다. 배율이 균일해서 회전한 자식에 shear가 없다. 앞의 두 물체는 서로 다른
// chunk의 자리에 있다.
constexpr double RadiaSceneComponentScale = 2.0;
constexpr uint32 RadiaSceneSharedGroup = 0;
constexpr uint32 RadiaSceneMirroredSlot = render::InstanceChunkSlots + 1;

Mat4d RadiaSceneComponent() noexcept {
    return Mat4d::Scale(Vec3d::Splat(RadiaSceneComponentScale)) *
           MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.6, 0.8), 0.4)) *
           Mat4d::Translation(Vec3d(250.0, -40.0, 30.0));
}

// 가장자리에서 이만큼(texel) 안의 texel은 대조하지 않는다.
constexpr double RadiaSceneEdgeMargin = 0.05;
constexpr double RadiaSceneDepthTolerance = 1.0e-4;
// 8 bit 제곱근 부호화의 오차다. 채운 texel은 한 번 더 반올림한다.
constexpr double RadiaSceneColorTolerance = 0.006;
constexpr double RadiaSceneFilledColorTolerance = 0.010;
// 자리가 texel의 반만큼 밀리면 평균이 이보다 크다.
constexpr double RadiaSceneMeanTolerance = 0.0015;
constexpr double RadiaSceneNormalTolerance = 0.006;
// 11·10 bit float의 가장 거친 간격(가수 5 bit)이다.
constexpr double RadiaSceneEmissiveTolerance = 1.0 / 31.0;

// 물체 하나의 기대값이다.
struct ExpectedSurface {
    // 색이 메시 공간의 자리다. 거짓이면 color다.
    bool positionColor = false;
    bool checksColor = true;
    Vec3d color;
    // 법선이 고정된 world 방향이다. 거짓이면 면의 법선이다.
    bool worldNormal = false;
    Vec3d emissive;
};

ExpectedSurface ExpectedSurfaceOf(RadiaCardSceneObject object) noexcept {
    ExpectedSurface result;
    switch (object) {
    case RadiaCardSceneObject::Position:
    case RadiaCardSceneObject::MirroredPosition:
        result.positionColor = true;
        result.worldNormal = true;
        result.emissive = RadiaSceneEmissive;
        break;
    case RadiaCardSceneObject::Metallic: {
        const Vec3d base(0.8, 0.5, 0.3);
        constexpr double Metallic = 0.25;
        const Vec3d f0 = Vec3d::Splat(RadiaSceneDielectricF0 * (1.0 - Metallic)) + base * Metallic;
        result.color = base * (1.0 - Metallic) + f0 * RadiaSceneRoughSpecular;
        result.emissive = Vec3d::Splat(0.01);
        break;
    }

    case RadiaCardSceneObject::Masked:
    case RadiaCardSceneObject::Count:
        // Unlit의 색은 뜻이 없다.
        result.checksColor = false;
        result.emissive = Vec3d(0.9, 0.3, 0.1);
        break;
    }

    return result;
}

// 표면이 있어야 하는가다. 가장자리에 가까우면 판정하지 않는다.
enum class TexelCoverage : uint8 {
    Surface,
    Filled,
    Empty,
    Unknown
};

// 가장자리 밖으로 나간 거리(texel, 안쪽은 음수)로 정한다.
TexelCoverage CoverageOf(double outside, bool dilated) noexcept {
    if (outside < -RadiaSceneEdgeMargin) {
        return TexelCoverage::Surface;
    }

    if (math::Abs(outside) <= RadiaSceneEdgeMargin ||
        (dilated && math::Abs(outside - 1.0) <= RadiaSceneEdgeMargin)) {
        return TexelCoverage::Unknown;
    }

    return dilated && outside < 1.0 ? TexelCoverage::Filled : TexelCoverage::Empty;
}

// 지수 5 bit, 가수 mantissaBits의 부호 없는 float다.
double SmallFloat(uint32 bits, uint32 mantissaBits) noexcept {
    const uint32 mantissa = bits & ((1u << mantissaBits) - 1u);
    const uint32 exponent = (bits >> mantissaBits) & 31u;
    const double fraction = static_cast<double>(mantissa) / static_cast<double>(1u << mantissaBits);
    const double power =
        platform::PlatformMath::Pow(2.0, static_cast<double>(math::Max(exponent, 1u)) - 15.0);
    return (exponent != 0 ? 1.0 + fraction : fraction) * power;
}

double LargestDifference(const Vec3d& left, const Vec3d& right) noexcept {
    return math::Max(math::Max(math::Abs(left.x - right.x), math::Abs(left.y - right.y)),
                     math::Abs(left.z - right.z));
}

// 물체 하나의 대조 결과다.
struct RadiaObjectResult {
    uint32 cards = 0;
    uint32 pages = 0;
    // 자리가 없는 페이지다.
    uint32 unmapped = 0;
    uint32 surface = 0;
    uint32 filled = 0;
    uint32 empty = 0;
    uint32 wrongCoverage = 0;
    double depthError = 0.0;
    double colorError = 0.0;
    double filledColorError = 0.0;
    // 카드마다 평균한 색 차이의 가장 큰 값이다.
    double meanError = 0.0;
    double normalError = 0.0;
    double emissiveError = 0.0;
};

// 카드 평면의 자리(카드 축마다 cm)를 지나는 카드 방향의 선이 cube 면과 만나는 점을 찾는다.
struct CardRay {
    CardRay(const render::RadiaCard& card, const Mat4d& localToWorld) noexcept
        : axes(render::RenderMeshCardAxesOf(card.direction)),
          face((card.direction & 1u) != 0 ? RadiaSceneCubeHalf : -RadiaSceneCubeHalf) {
        const Vec3d rows[] = {ScaledRow(localToWorld, 0), ScaledRow(localToWorld, 1),
                              ScaledRow(localToWorld, 2)};
        const auto toMesh = [&](const Vec3d& world) noexcept {
            return Vec3d(Dot(world, rows[0]), Dot(world, rows[1]), Dot(world, rows[2]));
        };
        center = toMesh(card.origin - localToWorld.GetTranslation());
        stepX = toMesh(Vec3d(card.axisX));
        stepY = toMesh(Vec3d(card.axisY));
        stepZ = toMesh(Vec3d(card.axisZ));
    }

    // 배율을 되돌리는 축이다(축끼리 직각인 변환만).
    static Vec3d ScaledRow(const Mat4d& localToWorld, uint32 axis) noexcept {
        const Vec3d row = localToWorld.GetScaledAxis(axis);
        return row * (1.0 / row.LengthSquared());
    }

    // 메시 공간의 점과, 카드 가운데에서 그 점까지의 z(cm)다.
    Vec3d Hit(double x, double y, double& outZ) const noexcept {
        const Vec3d onPlane = center + stepX * x + stepY * y;
        outZ = (face - onPlane[axes.z]) / stepZ[axes.z];
        return onPlane + stepZ * outZ;
    }

    render::RenderMeshCardAxes axes;
    double face = 0.0;
    Vec3d center;
    // 카드 축으로 1 cm 갈 때 메시 공간의 변화다.
    Vec3d stepX;
    Vec3d stepY;
    Vec3d stepZ;
};

void CompareCard(const render::RadiaScene& radia, const RadiaCardSceneReadback& read, bool dilated,
                 uint32 cardIndex, const ExpectedSurface& expected, const Mat4d& localToWorld,
                 RadiaObjectResult& out) noexcept {
    const render::RadiaCard& card = radia.Card(cardIndex);
    const render::RadiaSurfaceCache& surface = radia.SurfaceCache();
    ++out.cards;
    const uint32 level = surface.BaseLevel(cardIndex);
    if (level == 0) {
        ++out.unmapped;
        return;
    }

    const CardRay ray(card, localToWorld);
    const Vec3d extent(card.halfExtent);
    const double padding = math::Max(extent.z * RadiaScenePaddingRatio, RadiaSceneMinPadding);
    const Vec3d normal = expected.worldNormal ? RadiaSceneNormal : Vec3d(card.axisZ);
    const double normalX = Dot(normal, Vec3d(card.axisX));
    const double normalY = Dot(normal, Vec3d(card.axisY));
    Vec3d differences;
    uint32 texels = 0;
    const render::RadiaResidentLevel& resident = surface.Level(cardIndex, level);
    for (uint32 index = 0; index < resident.pageCount; ++index) {
        const render::RadiaSurfacePage& page = surface.Page(resident.firstPage + index);
        ++out.pages;
        const bool inside = page.mapped && page.atlas.width > 0 && page.atlas.height > 0 &&
                            page.atlas.x + page.atlas.width <= read.size &&
                            page.atlas.y + page.atlas.height <= read.size;
        if (!inside) {
            ++out.unmapped;
            continue;
        }

        // texel 하나의 카드 평면 크기(cm)다.
        const double texelX = (static_cast<double>(page.cardRect.maxX) - page.cardRect.minX) * 2.0 *
                              extent.x / page.atlas.width;
        const double texelY = (static_cast<double>(page.cardRect.maxY) - page.cardRect.minY) * 2.0 *
                              extent.y / page.atlas.height;
        for (uint32 y = 0; y < page.atlas.height; ++y) {
            const double cardY = extent.y * (1.0 - 2.0 * page.cardRect.minY) - (y + 0.5) * texelY;
            for (uint32 x = 0; x < page.atlas.width; ++x) {
                const double cardX =
                    extent.x * (2.0 * page.cardRect.minX - 1.0) + (x + 0.5) * texelX;
                double hitZ = 0.0;
                const Vec3d local = ray.Hit(cardX, cardY, hitZ);
                const double outsideX = (math::Abs(local[ray.axes.x]) - RadiaSceneCubeHalf) /
                                        (math::Abs(ray.stepX[ray.axes.x]) * texelX);
                const double outsideY = (math::Abs(local[ray.axes.y]) - RadiaSceneCubeHalf) /
                                        (math::Abs(ray.stepY[ray.axes.y]) * texelY);
                const TexelCoverage coverage = CoverageOf(math::Max(outsideX, outsideY), dilated);
                if (coverage == TexelCoverage::Unknown) {
                    continue;
                }

                const RadiaCardTexelValue value = RadiaCardTexelAt(
                    read, static_cast<usize>(page.atlas.y + y) * read.size + page.atlas.x + x);
                if (value.valid != (coverage != TexelCoverage::Empty)) {
                    ++out.wrongCoverage;
                    continue;
                }

                // 표면이 없던 texel의 자체 발광은 채우지 않는다.
                const Vec3d emissive = coverage == TexelCoverage::Surface
                                           ? expected.emissive * RadiaScenePreExposure
                                           : Vec3d();
                out.emissiveError =
                    math::Max(out.emissiveError,
                              LargestDifference(value.emissive, emissive) /
                                  (expected.emissive.MinComponent() * RadiaScenePreExposure));
                if (coverage == TexelCoverage::Empty) {
                    ++out.empty;
                    continue;
                }

                const double depth = (extent.z - hitZ + padding) / (2.0 * (extent.z + padding));
                out.depthError = math::Max(out.depthError, math::Abs(value.depth - depth));
                out.normalError =
                    math::Max(out.normalError, math::Max(math::Abs(value.normalX - normalX),
                                                         math::Abs(value.normalY - normalY)));
                if (coverage == TexelCoverage::Filled) {
                    ++out.filled;
                    if (expected.checksColor && !expected.positionColor) {
                        out.filledColorError = math::Max(
                            out.filledColorError, LargestDifference(value.color, expected.color));
                    }

                    continue;
                }

                ++out.surface;
                if (!expected.checksColor) {
                    continue;
                }

                const Vec3d color =
                    expected.positionColor
                        ? local * RadiaScenePositionScale +
                              Vec3d::Splat(0.5 + RadiaSceneDielectricF0 * RadiaSceneRoughSpecular)
                        : expected.color;
                out.colorError = math::Max(out.colorError, LargestDifference(value.color, color));
                differences = differences + (value.color - color);
                ++texels;
            }
        }
    }

    // 카드 평면의 두 축은 색이 고르게 변해 반올림이 평균에서 사라진다.
    if (expected.positionColor && texels > 0) {
        const double scale = 1.0 / static_cast<double>(texels);
        out.meanError = math::Max(out.meanError, math::Abs(differences[ray.axes.x]) * scale);
        out.meanError = math::Max(out.meanError, math::Abs(differences[ray.axes.y]) * scale);
    }
}

} // namespace

RadiaCardTexelValue RadiaCardTexelAt(const RadiaCardSceneReadback& read, usize index) noexcept {
    RadiaCardTexelValue result;
    uint16 depth = 0;
    platform::MemoryCopy(&depth, read.depth.Data() + index * sizeof(depth), sizeof(depth));
    result.valid = depth != 65535;
    result.depth = static_cast<double>(depth) / 65535.0;
    const uint8* albedo = read.albedo.Data() + index * 4;
    result.color = Vec3d(math::Square(static_cast<double>(albedo[0]) / 255.0),
                         math::Square(static_cast<double>(albedo[1]) / 255.0),
                         math::Square(static_cast<double>(albedo[2]) / 255.0));
    const uint8* normal = read.normal.Data() + index * 2;
    result.normalX = static_cast<double>(normal[0]) / 255.0 * 2.0 - 1.0;
    result.normalY = static_cast<double>(normal[1]) / 255.0 * 2.0 - 1.0;
    uint32 emissive = 0;
    platform::MemoryCopy(&emissive, read.emissive.Data() + index * sizeof(emissive),
                         sizeof(emissive));
    result.emissive =
        Vec3d(SmallFloat(emissive & 0x7FFu, 6), SmallFloat((emissive >> 11u) & 0x7FFu, 6),
              SmallFloat(emissive >> 22u, 5));
    return result;
}

RadiaCardSceneCards::RadiaCardSceneCards() noexcept
    : RadiaCardSceneCards(static_cast<float>(RadiaSceneCubeHalf), RadiaSceneCardHalf,
                          RadiaSceneCardFront, RadiaSceneCardDepthHalf) {
}

RadiaCardSceneCards::RadiaCardSceneCards(float meshHalf, float cardHalf, float front,
                                         float depthHalf) noexcept {
    const float center = front - depthHalf;
    for (uint32 direction = 0; direction < render::RenderMeshCardDirections; ++direction) {
        const float side = (direction & 1u) != 0 ? center : -center;
        render::RenderMeshCard& card = cards[direction];
        card.center = direction / 2 == 0   ? Vec3(side, 0.0f, 0.0f)
                      : direction / 2 == 1 ? Vec3(0.0f, side, 0.0f)
                                           : Vec3(0.0f, 0.0f, side);
        card.halfExtent = Vec3(cardHalf, cardHalf, depthHalf);
        card.direction = direction;
    }

    desc.boundsMin = Vec3(-meshHalf, -meshHalf, -meshHalf);
    desc.boundsMax = Vec3(meshHalf, meshHalf, meshHalf);
    desc.cards = cards;
}

Mat4d RadiaCardSceneTransform(RadiaCardSceneObject object) noexcept {
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.7);
    const Quatd other = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.8, -0.6), 2.1);
    switch (object) {
    case RadiaCardSceneObject::Position:
        // 페이지를 여럿 쓸 만큼 크다.
        return Mat4d::Scale(Vec3d(2.5, 1.0, 1.5)) * MakeRotation(turn) *
               Mat4d::Translation(Vec3d(600.0, -300.0, 40.0));
    case RadiaCardSceneObject::MirroredPosition:
        return Mat4d::Scale(Vec3d(-1.5, 1.2, 0.8)) * MakeRotation(other) *
               Mat4d::Translation(Vec3d(500.0, 100.0, -60.0));
    case RadiaCardSceneObject::Metallic:
        return MakeRotation(other) * Mat4d::Translation(Vec3d(500.0, 350.0, 0.0));
    case RadiaCardSceneObject::Masked:
    case RadiaCardSceneObject::Count:
        break;
    }

    return MakeRotation(turn) * Mat4d::Translation(Vec3d(700.0, 0.0, 200.0));
}

render::SceneInstance RadiaCardSceneInstance(RadiaCardSceneMode mode,
                                             RadiaCardSceneObject object) noexcept {
    const uint32 index = static_cast<uint32>(object);
    if (mode != RadiaCardSceneMode::Groups) {
        return render::SceneInstance{index, 0};
    }

    if (object == RadiaCardSceneObject::Position) {
        return render::SceneInstance{RadiaSceneSharedGroup, 0};
    }

    return object == RadiaCardSceneObject::MirroredPosition
               ? render::SceneInstance{RadiaSceneSharedGroup, RadiaSceneMirroredSlot}
               : render::SceneInstance{index - 1, 0};
}

RadiaCardSceneGroups::RadiaCardSceneGroups(
    render::RenderMeshId mesh, Span<const render::RenderMaterialId> materials) noexcept {
    const Mat4d component = RadiaSceneComponent();
    const Mat4d toComponent = component.TryInverse().Value();
    for (uint32 index = 0; index < RadiaCardSceneObjectCount; ++index) {
        const RadiaCardSceneObject object = static_cast<RadiaCardSceneObject>(index);
        const render::SceneInstance instance =
            RadiaCardSceneInstance(RadiaCardSceneMode::Groups, object);
        const Mat4d local = RadiaCardSceneTransform(object) * toComponent;
        for (int column = 0; column < 3; ++column) {
            for (int row = 0; row < 4; ++row) {
                locals[index].columns[column][row] = static_cast<float>(local.At(row, column));
            }
        }

        slots[index] = instance.slot;
        flags[index] = static_cast<uint8>(render::RenderInstanceSlotReset);
        generations[index] = 1;
        render::RenderInstanceAdd& add = adds[instance.row];
        add.id = render::RenderInstanceId{SlotHandle{instance.row, 1}};
        add.desc.kind = render::RenderInstanceKind::InstancedStaticMesh;
        add.desc.mesh = mesh;
        add.desc.localToWorld = component;
        add.desc.actorWorldPosition = component.GetTranslation();
        add.desc.sectionMaterials = materials.Slice(index, 1);
        render::RenderInstanceGroupUpdate& update = updates[instance.row];
        update.id = add.id;
        update.values.slotCount = instance.slot + 1;
        // 묶음의 물체는 이어져 있다.
        const usize count = update.transformSlots.Size() + 1;
        const usize first = index + 1 - count;
        update.transformSlots = Span<const uint32>(slots + first, count);
        update.transforms = Span<const render::RenderInstanceMatrix>(locals + first, count);
        update.transformFlags = Span<const uint8>(flags + first, count);
        update.generations = Span<const uint32>(generations + first, count);
        update.randomSlots = update.transformSlots;
        update.randoms = Span<const float>(randoms + first, count);
    }
}

render::ViewDesc MakeRadiaCardSceneView() noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

render::RendererSystemSettings RadiaCardSceneSettings(uint32 frame) noexcept {
    render::RendererSystemSettings settings;
    settings.radia.keepScene = true;
    settings.radia.atlasSize = 2048;
    // 한 프레임에 모두 찍는다. 둘째 프레임에는 다시 찍지 않는다.
    settings.radia.captureFactor = 1.0f;
    settings.radia.refreshFraction = 0.0f;
    // 카드 크기 1 cm마다 1 texel이라 큰 카드는 페이지를 여럿 쓴다.
    settings.radia.texelDensityScale = 1000.0f;
    settings.radia.maxTexelDensity = 1.0f;
    settings.radia.dilation =
        RadiaCardSceneDilates(frame) ? render::RadiaDilation::All : render::RadiaDilation::None;
    return settings;
}

void CheckRadiaCardScene(const render::RadiaScene& radia, RadiaCardSceneMode mode,
                         const RadiaCardSceneReadback& read, bool dilated,
                         RadiaCardSceneCheck check) noexcept {
    const usize texels = static_cast<usize>(read.size) * read.size;
    const bool sized = texels > 0 && read.depth.Size() == texels * 2 &&
                       read.albedo.Size() == texels * 4 && read.normal.Size() == texels * 2 &&
                       read.emissive.Size() == texels * 4;
    check(sized, "scene RD the atlases have their size");
    if (!sized) {
        return;
    }

    for (uint32 index = 0; index < RadiaCardSceneObjectCount; ++index) {
        const RadiaCardSceneObject object = static_cast<RadiaCardSceneObject>(index);
        const render::SceneInstance instance = RadiaCardSceneInstance(mode, object);
        const uint32 placed = radia.MeshCardsOf(instance.row, instance.slot);
        check(placed != render::NoRadiaMeshCards, "scene RD the object has cards");
        if (placed == render::NoRadiaMeshCards) {
            continue;
        }

        const render::RadiaMeshCards& meshCards = radia.MeshCards(placed);
        check(meshCards.mirrored == (object == RadiaCardSceneObject::MirroredPosition),
              "scene RD only the mirrored object is mirrored");
        const ExpectedSurface expected = ExpectedSurfaceOf(object);
        const Mat4d localToWorld = RadiaCardSceneTransform(object);
        RadiaObjectResult result;
        for (uint32 card = 0; card < meshCards.cardCount; ++card) {
            CompareCard(radia, read, dilated, meshCards.firstCard + card, expected, localToWorld,
                        result);
        }

        printf(
            "    scene RD %s object %u, dilation %u: %u cards, %u pages (%u unmapped), %u surface, "
            "%u filled, %u empty and %u wrong texels, depth %.6f, color %.4f (mean %.4f, filled "
            "%.4f), normal %.4f, emissive %.4f\n",
            mode == RadiaCardSceneMode::Groups ? "groups," : "meshes,", index, dilated ? 1u : 0u,
            result.cards, result.pages, result.unmapped, result.surface, result.filled,
            result.empty, result.wrongCoverage, result.depthError, result.colorError,
            result.meanError, result.filledColorError, result.normalError, result.emissiveError);
        check(result.cards == render::RenderMeshCardDirections && result.unmapped == 0,
              "scene RD every card of the object is captured");
        check(result.surface > 0 && result.empty > 0 && (result.filled > 0) == dilated &&
                  result.wrongCoverage == 0,
              "scene RD the texels with a surface follow the mesh");
        check(result.depthError <= RadiaSceneDepthTolerance,
              "scene RD the card depth follows the mesh");
        check(result.colorError <= RadiaSceneColorTolerance &&
                  result.meanError <= RadiaSceneMeanTolerance &&
                  result.filledColorError <= RadiaSceneFilledColorTolerance,
              "scene RD the card color follows the material");
        check(result.normalError <= RadiaSceneNormalTolerance,
              "scene RD the card normal is in the space of the card");
        check(result.emissiveError <=
                  RadiaSceneEmissiveTolerance *
                      (expected.emissive.MaxComponent() / expected.emissive.MinComponent()),
              "scene RD the card emissive has the cached exposure");
    }
}

} // namespace sandbox
