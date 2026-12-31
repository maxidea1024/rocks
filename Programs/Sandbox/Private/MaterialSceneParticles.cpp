#include "MaterialSceneParticles.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

using namespace particle_scene;
using render::RenderParticleBatch;
using render::RenderParticleSortMode;
using render::RenderSpriteAlignment;
using render::RenderSpriteAttribute;
using render::RenderSpriteFacing;

// 메시와 섞인 투명의 cube 앞면 거리(평면 거리에 대한 비)와 M_Translucent의 색·불투명도다.
constexpr double MeshDepthScale = 0.8;
constexpr Vec3d MeshColor(0.9, 0.2, 0.1);
constexpr double MeshOpacity = 0.35;
constexpr double SpriteOpacity = 0.5;

// 장면 행이다. 앞의 Particle*은 입자 물체, 뒤 셋은 cube 메시다.
enum class ParticleSceneObject : uint8 {
    ParticleWorld,
    ParticleLocal,
    // 투명 정렬 우선순위가 메시보다 높은 물체와 같은 물체다.
    ParticleFirst,
    ParticleEqual,
    // bounds가 벽 뒤에 있는 물체 둘이다. 뒤의 것은 가림 판정을 끈다.
    ParticleOccluded,
    ParticleNeverOccluded,
    MeshFirst,
    MeshEqual,
    Wall,
    Count
};

constexpr uint32 ParticleSceneObjectCount = static_cast<uint32>(ParticleSceneObject::Count);

// 입자 하나의 값이다. 이 순서대로 값 배열에 성분을 둔다.
struct Sprite {
    Vec3 position{};
    Vec4 color{};
    Vec2 size = Vec2(40.0f, 24.0f);
    float rotation = 0.0f;
    Vec3 velocity{};
    Vec3 facing = Vec3(-1.0f, 0.0f, 0.0f);
    Vec3 alignment = Vec3(0.0f, 0.0f, 1.0f);
    float cameraOffset = 0.0f;
    Vec2 pivot = Vec2(0.5f, 0.5f);
    float subImage = 0.0f;
    float random = 0.0f;
    Vec4 select{};
    Vec3 previousPosition{};
    float sortKey = 0.0f;
    // half 값과 정수 값이다.
    float age = 0.0f;
    int32 tag = 0;
};

constexpr uint32 SpriteFloatCount = 32;
constexpr uint32 SortKeyComponent = 31;

void WriteSprite(const Sprite& sprite, float (&out)[SpriteFloatCount]) noexcept {
    const float values[SpriteFloatCount] = {sprite.position.x,
                                            sprite.position.y,
                                            sprite.position.z,
                                            sprite.color.x,
                                            sprite.color.y,
                                            sprite.color.z,
                                            sprite.color.w,
                                            sprite.size.x,
                                            sprite.size.y,
                                            sprite.rotation,
                                            sprite.velocity.x,
                                            sprite.velocity.y,
                                            sprite.velocity.z,
                                            sprite.facing.x,
                                            sprite.facing.y,
                                            sprite.facing.z,
                                            sprite.alignment.x,
                                            sprite.alignment.y,
                                            sprite.alignment.z,
                                            sprite.cameraOffset,
                                            sprite.pivot.x,
                                            sprite.pivot.y,
                                            sprite.subImage,
                                            sprite.random,
                                            sprite.select.x,
                                            sprite.select.y,
                                            sprite.select.z,
                                            sprite.select.w,
                                            sprite.previousPosition.x,
                                            sprite.previousPosition.y,
                                            sprite.previousPosition.z,
                                            sprite.sortKey};
    for (uint32 index = 0; index < SpriteFloatCount; ++index) {
        out[index] = values[index];
    }
}

// 묶음 끝에 빈 칸 하나를 둬 간격이 입자 수와 다르게 한다.
bool AppendBatch(ParticleSceneFrame& frame, RenderParticleBatch batch,
                 Span<const Sprite> sprites) noexcept {
    const uint32 count = static_cast<uint32>(sprites.Size());
    const uint32 stride = count + 1;
    batch.count = count;
    batch.firstValue = static_cast<uint32>(frame.values.Size());
    batch.floatStride = stride;
    batch.firstHalf = static_cast<uint32>(frame.halfValues.Size());
    batch.halfStride = stride;
    batch.firstInt = static_cast<uint32>(frame.intValues.Size());
    batch.intStride = stride;
    if (!frame.values.TryResize(batch.firstValue + static_cast<usize>(stride) * SpriteFloatCount) ||
        !frame.halfValues.TryResize(batch.firstHalf + stride) ||
        !frame.intValues.TryResize(batch.firstInt + stride)) {
        return false;
    }

    for (uint32 index = 0; index < stride; ++index) {
        float values[SpriteFloatCount];
        const Sprite& sprite = sprites[index < count ? index : 0];
        WriteSprite(sprite, values);
        for (uint32 component = 0; component < SpriteFloatCount; ++component) {
            frame.values[batch.firstValue + static_cast<usize>(component) * stride + index] =
                index < count ? values[component] : 1.0e6f;
        }

        frame.halfValues[batch.firstHalf + index] = platform::PlatformMath::FloatToHalf(sprite.age);
        frame.intValues[batch.firstInt + index] = sprite.tag;
    }

    render::RenderSpriteAttributes& attributes = batch.attributes;
    attributes.Bind(RenderSpriteAttribute::Position, 0);
    attributes.Bind(RenderSpriteAttribute::Color, 3);
    attributes.Bind(RenderSpriteAttribute::Size, 7);
    attributes.Bind(RenderSpriteAttribute::Rotation, 9);
    attributes.Bind(RenderSpriteAttribute::Velocity, 10);
    attributes.Bind(RenderSpriteAttribute::Facing, 13);
    attributes.Bind(RenderSpriteAttribute::Alignment, 16);
    attributes.Bind(RenderSpriteAttribute::CameraOffset, 19);
    attributes.Bind(RenderSpriteAttribute::Pivot, 20);
    attributes.Bind(RenderSpriteAttribute::SubImage, 22);
    attributes.Bind(RenderSpriteAttribute::MaterialRandom, 23);
    attributes.Bind(RenderSpriteAttribute::DynamicParameter0, 24);
    attributes.Bind(RenderSpriteAttribute::PreviousPosition, 28);
    attributes.Bind(RenderSpriteAttribute::NormalizedAge, 0, true);
    return frame.batches.TryPushBack(batch).IsOk();
}

RenderParticleBatch WorldBatch(ParticleSceneObject object,
                               render::RenderMaterialId material) noexcept {
    RenderParticleBatch batch;
    batch.object = render::RenderInstanceId{SlotHandle{static_cast<uint32>(object), 1}};
    batch.material = material;
    batch.castShadow = false;
    batch.sprite.worldOrigin = WorldOrigin;
    return batch;
}

// ---- 0줄: 모서리 ----

struct BasisCase {
    RenderSpriteFacing facing = RenderSpriteFacing::FaceCamera;
    RenderSpriteAlignment alignment = RenderSpriteAlignment::Unaligned;
    Sprite sprite;
    float minimumBlend = 0.0f;
    float maximumBlend = 0.0f;
};

Vec4 BasisColor(uint32 column) noexcept {
    return Vec4(0.2f + 0.1f * static_cast<float>(column % 4), 0.5f,
                0.9f - 0.1f * static_cast<float>(column), 1.0f);
}

BasisCase BasisCaseOf(uint32 column) noexcept {
    BasisCase result;
    Sprite& sprite = result.sprite;
    sprite.position = ToFloat(CellCenter(column, 0) - WorldOrigin);
    sprite.color = BasisColor(column);
    // 정밀 이전 위치(0번 칸)다.
    sprite.previousPosition = sprite.position + Vec3(0.0f, -6.0f, 4.0f);
    switch (column) {
    case 0:
        sprite.rotation = 20.0f;
        break;
    case 1:
        result.facing = RenderSpriteFacing::FaceCameraPlane;
        sprite.size = Vec2(-36.0f, 28.0f);
        break;
    case 2:
        result.facing = RenderSpriteFacing::FaceCameraPosition;
        sprite.rotation = -30.0f;
        break;
    case 3:
        result.facing = RenderSpriteFacing::CustomFacingVector;
        sprite.facing = Vec3(-1.0f, 0.7f, 0.3f);
        break;
    case 4:
        result.facing = RenderSpriteFacing::FaceCameraDistanceBlend;
        result.minimumBlend = 100.0f;
        result.maximumBlend = 400.0f;
        break;
    case 5:
        result.alignment = RenderSpriteAlignment::VelocityAligned;
        sprite.velocity = Vec3(0.0f, 100.0f, 100.0f);
        // 속도 정렬은 회전을 쓰지 않는다.
        sprite.rotation = 45.0f;
        break;
    case 6:
        result.facing = RenderSpriteFacing::CustomFacingVector;
        result.alignment = RenderSpriteAlignment::CustomAlignment;
        sprite.facing = Vec3(-1.0f, -0.4f, 0.0f);
        sprite.alignment = Vec3(0.0f, -0.5f, 1.0f);
        break;
    default:
        sprite.size = Vec2(30.0f, 20.0f);
        sprite.pivot = Vec2(0.25f, 0.25f);
        sprite.cameraOffset = 40.0f;
        break;
    }

    return result;
}

// sprite 네 모서리의 world 위치다(카메라는 원점, 앞 +X·오른쪽 +Y·위 +Z — UE GetTangents).
WorldQuad SpriteCorners(const BasisCase& test, const Vec3d& position) noexcept {
    const Sprite& sprite = test.sprite;
    const Vec3d viewUp(0.0, 0.0, 1.0);
    const Vec3d toCamera = SafeNormal(position * -1.0);
    const Vec3d customFacing = SafeNormal(ToDouble(sprite.facing));
    const bool custom = test.facing == RenderSpriteFacing::CustomFacingVector;
    const Vec3d facing = custom ? customFacing : toCamera;
    Vec3d right(0.0, 1.0, 0.0);
    Vec3d up(0.0, 0.0, -1.0);
    double rotation = static_cast<double>(sprite.rotation) * math::Pi<double> / 180.0;
    if (test.alignment != RenderSpriteAlignment::Unaligned) {
        const bool byVelocity = test.alignment == RenderSpriteAlignment::VelocityAligned;
        const Vec3d aligned = SafeNormal(ToDouble(byVelocity ? sprite.velocity : sprite.alignment));
        right = SafeNormal(Cross(facing, aligned));
        up = custom ? Cross(facing, right) : aligned * -1.0;
        rotation = byVelocity ? 0.0 : rotation;
    } else if (custom) {
        right = SafeNormal(Cross(facing, viewUp));
        up = Cross(facing, right);
    } else if (test.facing == RenderSpriteFacing::FaceCameraPosition) {
        right = SafeNormal(Cross(toCamera, viewUp));
        up = Cross(toCamera, right);
    } else if (test.facing == RenderSpriteFacing::FaceCameraDistanceBlend) {
        const double low = math::Square(static_cast<double>(test.minimumBlend));
        const double high = math::Square(static_cast<double>(test.maximumBlend));
        const double blend =
            math::Min(math::Max((Dot(position, position) - low) / (high - low), 0.0), 1.0);
        const Vec3d near = Cross(toCamera, viewUp);
        const Vec3d nearUp = Cross(toCamera, near);
        right = near * (1.0 - blend) + right * blend;
        up = nearUp * (1.0 - blend) + up * blend;
    }

    const double sine = platform::PlatformMath::Sin(rotation);
    const double cosine = platform::PlatformMath::Cos(rotation);
    const Vec3d turnedRight = up * sine + right * cosine;
    const Vec3d turnedUp = up * cosine - right * sine;
    const Vec3d center = position + toCamera * static_cast<double>(sprite.cameraOffset);
    const double width = math::Abs(static_cast<double>(sprite.size.x));
    const double height = math::Abs(static_cast<double>(sprite.size.y));
    constexpr double U[4] = {0.0, 0.0, 1.0, 1.0};
    constexpr double V[4] = {0.0, 1.0, 1.0, 0.0};
    WorldQuad quad;
    for (uint32 corner = 0; corner < 4; ++corner) {
        quad.corners[corner] =
            center + turnedRight * (width * (U[corner] - static_cast<double>(sprite.pivot.x))) +
            turnedUp * (height * (V[corner] - static_cast<double>(sprite.pivot.y)));
    }

    return quad;
}

// ---- 1줄: 값 ----

constexpr uint32 ValueSpriteCount = 4;
constexpr float SubImage = 5.25f;
constexpr Vec2 SubImageSize(4.0f, 2.0f);
constexpr uint32 TintColumn = 4;
constexpr Vec4 TintColors[2] = {Vec4(0.7f, 0.1f, 0.3f, 0.0f), Vec4(0.1f, 0.6f, 0.2f, 0.0f)};
constexpr uint32 LocalColumn = 6;
constexpr uint32 CullColumn = 7;

Sprite ValueSprite(uint32 column) noexcept {
    Sprite sprite;
    sprite.position = ToFloat(CellCenter(column, 1) - WorldOrigin);
    sprite.size = Vec2(40.0f, 20.0f + 4.0f * static_cast<float>(column));
    sprite.velocity = Vec3(300.0f, 0.0f, 400.0f);
    sprite.subImage = SubImage;
    sprite.random = 0.6f;
    sprite.age = 0.25f;
    sprite.select = Vec4(column == 0 ? 1.0f : 0.0f, column == 1 ? 1.0f : 0.0f,
                         column == 2 ? 1.0f : 0.0f, column == 3 ? 1.0f : 0.0f);
    sprite.rotation = column == 1 ? 30.0f : 0.0f;
    return sprite;
}

// M_ParticleValues가 그 칸에서 내는 값이다. uv는 sprite 안 위치다.
Vec3d ValueColor(uint32 column, const Vec2d& uv) noexcept {
    const Sprite sprite = ValueSprite(column);
    switch (column) {
    case 0:
        return Vec3d(0.25, 0.6, 0.5);
    case 1:
        return Vec3d(static_cast<double>(sprite.size.x) / 100.0,
                     static_cast<double>(sprite.size.y) / 100.0, math::Pi<double> / 6.0);
    case 2:
        return Vec3d(static_cast<double>(sprite.size.y) * 0.5 / 100.0, 0.25, 0.75);
    default:
        // SubUV 5번 프레임은 둘째 줄의 둘째 칸이다.
        return Vec3d((1.0 + uv.x) / 4.0, (1.0 + uv.y) / 2.0, 0.0);
    }
}

constexpr Vec4 LocalColor(0.3f, 0.8f, 0.4f, 1.0f);
constexpr Vec4 CullKeptColor(0.2f, 0.4f, 0.9f, 1.0f);

// local 공간 묶음의 입자다(물체 행렬을 거치면 칸 가운데에 온다).
BasisCase LocalCase() noexcept {
    BasisCase result;
    result.facing = RenderSpriteFacing::CustomFacingVector;
    result.sprite.position =
        ToFloat(LocalTransform().TryInverse().Value().TransformPoint(CellCenter(LocalColumn, 1)));
    result.sprite.color = LocalColor;
    result.sprite.facing = Vec3(-1.0f, 0.2f, 0.0f);
    return result;
}

// ---- 2줄: 정렬 ----

constexpr uint32 SortColumnCount = 5;
constexpr RenderParticleSortMode SortModes[SortColumnCount] = {
    RenderParticleSortMode::None, RenderParticleSortMode::ViewDepth,
    RenderParticleSortMode::ViewDistance, RenderParticleSortMode::CustomAscending,
    RenderParticleSortMode::CustomDescending};
// 방식마다 그리는 입자 순서다.
constexpr uint32 SortOrders[SortColumnCount][3] = {
    {0, 1, 2}, {2, 0, 1}, {2, 0, 1}, {0, 2, 1}, {1, 2, 0}};
constexpr double SortDepthScales[3] = {0.95, 0.9, 1.0};
constexpr float SortKeys[3] = {1.0f, 3.0f, 2.0f};
constexpr Vec3d SortColors[3] = {Vec3d(0.8, 0.1, 0.1), Vec3d(0.1, 0.8, 0.1), Vec3d(0.1, 0.1, 0.8)};
constexpr uint32 PriorityColumn = 5;
constexpr uint32 EqualColumn = 6;
constexpr Vec3d MixedSpriteColor(0.1, 0.3, 0.9);

// ---- 3줄: 가림 판정 ----

// 칸마다 불투명 입자와 반투명 입자가 번갈아 온다. 앞의 두 칸이 판정하는 물체다.
constexpr uint32 OcclusionRow = 3;
constexpr uint32 OcclusionFirstColumn = 4;
constexpr uint32 OcclusionColumnCount = 4;
constexpr Vec4 OcclusionColor(0.9f, 0.05f, 0.8f, static_cast<float>(SpriteOpacity));
// bounds의 중심과 반크기다. 화면에서 벽 안에 들고 벽보다 멀다.
constexpr Vec3d OccludedCenter(600.0, 0.0, -220.0);
constexpr double OccludedExtent = 10.0;
// 벽의 밝기는 화면 자리마다 조금 다르다.
constexpr double OcclusionTolerance = 0.03;

ParticleSceneObject OcclusionObject(uint32 index) noexcept {
    return index < 2 ? ParticleSceneObject::ParticleOccluded
                     : ParticleSceneObject::ParticleNeverOccluded;
}

void CheckBasisRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    uint32 wrong = 0;
    bool covered = true;
    for (uint32 column = 0; column < Columns; ++column) {
        const BasisCase test = BasisCaseOf(column);
        const WorldQuad quad = SpriteCorners(test, CellCenter(column, 0));
        const Vec3d color = Rgb(test.sprite.color);
        const QuadMeasure measured =
            MeasureQuads(image, column, 0, 1, Span<const WorldQuad>(&quad, 1),
                         [&](const Vec2d&) noexcept { return color; });
        covered = covered && measured.covered > 40;
        wrong += measured.wrong;
    }

    check(covered && wrong == 0,
          "scene PT sprite corners match every facing, alignment, rotation and pivot");
}

void CheckValueRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    uint32 wrong = 0;
    bool covered = true;
    for (uint32 column = 0; column < ValueSpriteCount; ++column) {
        BasisCase test;
        test.sprite = ValueSprite(column);
        const WorldQuad quad = SpriteCorners(test, CellCenter(column, 1));
        const IntVec2 middle = CellMiddle(column, 1);
        const double width = static_cast<double>(test.sprite.size.x) * CellPixels / CellCm;
        const double height = static_cast<double>(test.sprite.size.y) * CellPixels / CellCm;
        const QuadMeasure measured = MeasureQuads(
            image, column, 1, 1, Span<const WorldQuad>(&quad, 1), [&](const Vec2d& pixel) noexcept {
                return ValueColor(column, Vec2d((pixel.x - middle.x) / width + 0.5,
                                                (pixel.y - middle.y) / height + 0.5));
            });
        covered = covered && measured.covered > 40;
        wrong += measured.wrong;
    }

    check(covered && wrong == 0, "scene PT materials read the particle values");

    double tintError = 0.0;
    for (uint32 index = 0; index < 2; ++index) {
        tintError =
            math::Max(tintError, ColorError(ColorAt(image, CellMiddle(TintColumn + index, 1)),
                                            Rgb(TintColors[index])));
    }

    check(tintError <= ColorTolerance,
          "scene PT batches of one material draw their own parameter values");

    BasisCase local = LocalCase();
    local.sprite.facing =
        ToFloat(LocalTransform().TransformVector(SafeNormal(ToDouble(local.sprite.facing))));
    const WorldQuad quad = SpriteCorners(local, CellCenter(LocalColumn, 1));
    const QuadMeasure measured =
        MeasureQuads(image, LocalColumn, 1, 1, Span<const WorldQuad>(&quad, 1),
                     [](const Vec2d&) noexcept { return Rgb(LocalColor); });
    check(measured.covered > 40 && measured.wrong == 0,
          "scene PT local space particles follow the object transform");

    check(ColorError(ColorAt(image, CellMiddle(CullColumn, 1)), Rgb(CullKeptColor)) <=
              ColorTolerance,
          "scene PT particles with another visibility tag are not drawn");
}

void CheckSortRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    const Vec3d black(0.0, 0.0, 0.0);
    double error = 0.0;
    for (uint32 column = 0; column < SortColumnCount; ++column) {
        Vec3d expected = black;
        for (const uint32 particle : SortOrders[column]) {
            expected = Blend(expected, SortColors[particle], SpriteOpacity);
        }

        const Vec3d got = ColorAt(image, CellMiddle(column, 2));
        printf("    scene PT sort %u: (%.3f, %.3f, %.3f), expected (%.3f, %.3f, %.3f)\n", column,
               got.x, got.y, got.z, expected.x, expected.y, expected.z);
        error = math::Max(error, ColorError(got, expected));
    }

    check(error <= ColorTolerance, "scene PT translucent particles blend in their sort order");

    const Vec3d meshBelow =
        Blend(Blend(black, MeshColor, MeshOpacity), MixedSpriteColor, SpriteOpacity);
    const Vec3d spriteBelow =
        Blend(Blend(black, MixedSpriteColor, SpriteOpacity), MeshColor, MeshOpacity);
    const Vec3d priority = ColorAt(image, CellMiddle(PriorityColumn, 2));
    const Vec3d equal = ColorAt(image, CellMiddle(EqualColumn, 2));
    printf("    scene PT mixed: priority (%.3f, %.3f, %.3f), distance (%.3f, %.3f, %.3f)\n",
           priority.x, priority.y, priority.z, equal.x, equal.y, equal.z);
    check(ColorError(priority, meshBelow) <= ColorTolerance &&
              ColorError(equal, spriteBelow) <= ColorTolerance,
          "scene PT the object sort priority beats the distance between meshes and particles");
}

// 첫 프레임은 지난 HZB가 없어 넷 다 그린다. 둘째 프레임은 판정하는 물체의 둘이 사라져 벽이
// 보인다.
void CheckOcclusionCells(const Array<uint8> (&colors)[ParticleSceneFrames],
                         ParticleSceneCheck check) noexcept {
    bool isDrawn = true;
    bool isCulled = true;
    bool isKept = true;
    for (uint32 index = 0; index < OcclusionColumnCount; ++index) {
        const uint32 column = OcclusionFirstColumn + index;
        const IntVec2 middle = CellMiddle(column, OcclusionRow);
        // 입자 옆의 벽이다.
        const IntVec2 beside(middle.x + CellPixels / 2 - 1, middle.y);
        const Vec3d first = ColorAt(colors[0], middle);
        const Vec3d second = ColorAt(colors[1], middle);
        const Vec3d wall = ColorAt(colors[1], beside);
        const Vec3d color = Rgb(OcclusionColor);
        const Vec3d expected = index % 2 == 0 ? color : Blend(wall, color, SpriteOpacity);
        printf("    scene PT occlusion %u: first (%.3f, %.3f, %.3f), second (%.3f, %.3f, %.3f), "
               "wall (%.3f, %.3f, %.3f)\n",
               index, first.x, first.y, first.z, second.x, second.y, second.z, wall.x, wall.y,
               wall.z);
        isDrawn = isDrawn && ColorError(first, expected) <= OcclusionTolerance &&
                  ColorError(wall, expected) > 0.1;
        if (index < 2) {
            isCulled = isCulled && ColorError(second, wall) <= OcclusionTolerance;
        } else {
            isKept = isKept && ColorError(second, expected) <= OcclusionTolerance;
        }
    }

    check(isDrawn, "scene PT draws every particle before there is an HZB to test");
    check(isCulled, "scene PT culls opaque and translucent particles whose bounds are occluded");
    check(isKept, "scene PT keeps occluded particles that never take the occlusion test");
}

void CheckVelocityCells(const Array<uint8>& velocity, ParticleSceneCheck check) noexcept {
    const Vec3d moving = CellCenter(5, 0);
    const Vec3d step = ToDouble(BasisCaseOf(5).sprite.velocity) * static_cast<double>(DeltaSeconds);
    check(VelocityError(velocity, 5, 0, moving, moving - step) <= VelocityTolerance,
          "scene PT particle velocity moves back by its speed");
    const BasisCase accurate = BasisCaseOf(0);
    const Vec3d previous = WorldOrigin + ToDouble(accurate.sprite.previousPosition);
    check(VelocityError(velocity, 0, 0, CellCenter(0, 0), previous) <= VelocityTolerance,
          "scene PT accurate particle velocity uses the previous position");
    check(!VelocityWritten(velocity, 1, 0),
          "scene PT a batch without motion vectors writes no velocity");
}

// 물체 설명이다.
render::RenderInstanceDesc SpriteSceneObject(uint32 index) noexcept {
    const ParticleSceneObject object = static_cast<ParticleSceneObject>(index);
    // cube는 한 변 100 cm이고 판은 얇게 줄인다.
    constexpr double Thin = 0.01;
    render::RenderInstanceDesc desc;
    switch (object) {
    case ParticleSceneObject::ParticleWorld:
        desc = ParticleObject(Vec3d(PlaneDistance, 0.0, 0.0), 400.0);
        break;
    case ParticleSceneObject::ParticleLocal:
        desc = ParticleObject(Vec3d(0.0, 0.0, 0.0), 200.0);
        desc.localToWorld = LocalTransform();
        break;
    case ParticleSceneObject::ParticleFirst:
        desc = ParticleObject(CellCenter(PriorityColumn, 2), 40.0);
        desc.translucencySortPriority = 1;
        break;
    case ParticleSceneObject::ParticleEqual:
        desc = ParticleObject(CellCenter(EqualColumn, 2), 40.0);
        break;
    case ParticleSceneObject::ParticleOccluded:
        desc = ParticleObject(OccludedCenter, OccludedExtent);
        break;
    case ParticleSceneObject::ParticleNeverOccluded:
        desc = ParticleObject(OccludedCenter, OccludedExtent);
        desc.occlusionTest = render::RenderOcclusionTest::Never;
        break;
    case ParticleSceneObject::MeshFirst:
    case ParticleSceneObject::MeshEqual: {
        const uint32 column =
            object == ParticleSceneObject::MeshFirst ? PriorityColumn : EqualColumn;
        desc.localToWorld = Mat4d::Scale(Vec3d(Thin, 0.2, 0.2)) *
                            Mat4d::Translation(CellCenter(column, 2) * MeshDepthScale);
        break;
    }

    default:
        desc = WallObject();
        break;
    }

    desc.actorWorldPosition = desc.localToWorld.GetTranslation();
    return desc;
}

bool BuildSpriteFrame(uint32 step, const ParticleSceneMaterials& materials,
                      ParticleSceneFrame& frame) noexcept {
    bool ok = true;
    for (uint32 column = 0; column < Columns; ++column) {
        const BasisCase test = BasisCaseOf(column);
        RenderParticleBatch batch =
            WorldBatch(ParticleSceneObject::ParticleWorld, materials.values);
        batch.deltaSeconds = DeltaSeconds;
        batch.velocity = column != 1;
        batch.sprite.facing = test.facing;
        batch.sprite.alignment = test.alignment;
        batch.sprite.minFacingBlendDistance = test.minimumBlend;
        batch.sprite.maxFacingBlendDistance = test.maximumBlend;
        batch.sprite.accurateMotion = column == 0;
        ok = ok && AppendBatch(frame, batch, Span<const Sprite>(&test.sprite, 1));
    }

    Sprite sprites[ValueSpriteCount];
    for (uint32 column = 0; column < ValueSpriteCount; ++column) {
        sprites[column] = ValueSprite(column);
    }

    // dynamic parameter는 0번만 준다(1번은 머티리얼 기본값).
    RenderParticleBatch values = WorldBatch(ParticleSceneObject::ParticleWorld, materials.values);
    values.sprite.subImageSize = SubImageSize;
    values.sprite.subImageBlend = true;
    values.sprite.dynamicParameterMask = 0x000F;
    ok = ok && AppendBatch(frame, values, sprites);

    for (uint32 index = 0; index < 2; ++index) {
        Sprite tinted;
        tinted.position = ToFloat(CellCenter(TintColumn + index, 1) - WorldOrigin);
        RenderParticleBatch batch =
            WorldBatch(ParticleSceneObject::ParticleWorld, materials.values);
        batch.firstOverride = static_cast<uint32>(frame.overrides.Size());
        batch.overrideCount = 1;
        render::RenderParticleMaterialOverride tint;
        tint.parameter = materials.tintParameter;
        tint.value = TintColors[index];
        ok = ok && frame.overrides.TryPushBack(tint).IsOk() &&
             AppendBatch(frame, batch, Span<const Sprite>(&tinted, 1));
    }

    const BasisCase local = LocalCase();
    RenderParticleBatch localBatch =
        WorldBatch(ParticleSceneObject::ParticleLocal, materials.values);
    localBatch.sprite.localSpace = true;
    localBatch.sprite.facing = local.facing;
    ok = ok && AppendBatch(frame, localBatch, Span<const Sprite>(&local.sprite, 1));

    // 앞에 있는 입자의 tag가 달라 뒤 입자가 보인다.
    Sprite tagged[2];
    tagged[0].position = ToFloat(CellCenter(CullColumn, 1) * 0.9 - WorldOrigin);
    tagged[0].color = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
    tagged[0].tag = 1;
    tagged[1].position = ToFloat(CellCenter(CullColumn, 1) - WorldOrigin);
    tagged[1].color = CullKeptColor;
    tagged[1].tag = 2;
    RenderParticleBatch culled = WorldBatch(ParticleSceneObject::ParticleWorld, materials.values);
    culled.cull.visibilityTagAttribute = 0;
    culled.cull.visibilityTag = 2;
    ok = ok && AppendBatch(frame, culled, tagged);

    for (uint32 column = 0; column < SortColumnCount; ++column) {
        Sprite overlapped[3];
        for (uint32 index = 0; index < 3; ++index) {
            const Vec3d color = SortColors[index];
            overlapped[index].position =
                ToFloat(CellCenter(column, 2) * SortDepthScales[index] - WorldOrigin);
            overlapped[index].color = Vec4(ToFloat(color), static_cast<float>(SpriteOpacity));
            overlapped[index].sortKey = SortKeys[index];
        }

        RenderParticleBatch batch =
            WorldBatch(ParticleSceneObject::ParticleWorld, materials.translucent);
        batch.sort.mode = SortModes[column];
        batch.sort.customAttribute = SortKeyComponent;
        ok = ok && AppendBatch(frame, batch, overlapped);
    }

    for (const uint32 column : {PriorityColumn, EqualColumn}) {
        Sprite mixed;
        mixed.position = ToFloat(CellCenter(column, 2) - WorldOrigin);
        mixed.color = Vec4(ToFloat(MixedSpriteColor), static_cast<float>(SpriteOpacity));
        const RenderParticleBatch batch =
            WorldBatch(column == PriorityColumn ? ParticleSceneObject::ParticleFirst
                                                : ParticleSceneObject::ParticleEqual,
                       materials.translucent);
        ok = ok && AppendBatch(frame, batch, Span<const Sprite>(&mixed, 1));
    }

    for (uint32 index = 0; index < OcclusionColumnCount; ++index) {
        Sprite sprite;
        sprite.position =
            ToFloat(CellCenter(OcclusionFirstColumn + index, OcclusionRow) - WorldOrigin);
        sprite.color = OcclusionColor;
        const RenderParticleBatch batch = WorldBatch(
            OcclusionObject(index), index % 2 == 0 ? materials.values : materials.translucent);
        ok = ok && AppendBatch(frame, batch, Span<const Sprite>(&sprite, 1));
    }

    Sprite masked;
    masked.position = ToFloat(MaskedPosition - WorldOrigin);
    masked.size = Vec2(static_cast<float>(MaskedWidth), static_cast<float>(MaskedHeight));
    masked.color = MaskedColor;
    RenderParticleBatch maskedBatch =
        WorldBatch(ParticleSceneObject::ParticleWorld, materials.masked);
    maskedBatch.castShadow = step != 0;
    return ok && AppendBatch(frame, maskedBatch, Span<const Sprite>(&masked, 1));
}

void CheckSpriteScene(const Array<uint8> (&colors)[ParticleSceneFrames],
                      const Array<uint8>& velocity, ParticleSceneCheck check) noexcept {
    if (!CheckImageSizes(colors, velocity, check)) {
        return;
    }

    CheckBasisRow(colors[1], check);
    CheckValueRow(colors[1], check);
    CheckSortRow(colors[1], check);
    CheckMaskedParticle(colors, check);
    CheckOcclusionCells(colors, check);
    CheckVelocityCells(velocity, check);
}

} // namespace

ParticleSceneCase SpriteSceneCase() noexcept {
    ParticleSceneCase result;
    result.name = "PT (sprite particles)";
    result.id = render::RenderSceneId{67, 1, 0};
    result.objectCount = ParticleSceneObjectCount;
    result.object = &SpriteSceneObject;
    result.wall = static_cast<uint32>(ParticleSceneObject::Wall);
    result.build = &BuildSpriteFrame;
    result.check = &CheckSpriteScene;
    return result;
}

bool AppendMaskedSceneSprite(render::RenderInstanceId object, render::RenderMaterialId material,
                             const Vec3d& center, float size, ParticleSceneFrame& frame) noexcept {
    Sprite sprite;
    sprite.size = Vec2(size, size);
    sprite.color = MaskedColor;
    // 남는 반쪽은 u가 0.5 이상인 쪽이다.
    sprite.pivot = Vec2(0.75f, 0.5f);
    RenderParticleBatch batch;
    batch.object = object;
    batch.material = material;
    batch.castShadow = true;
    batch.sprite.worldOrigin = center;
    return AppendBatch(frame, batch, Span<const Sprite>(&sprite, 1));
}

} // namespace sandbox
