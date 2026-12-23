#include "MaterialSceneParticles.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

using render::RenderParticleBatch;
using render::RenderParticleSortMode;
using render::RenderSpriteAlignment;
using render::RenderSpriteAttribute;
using render::RenderSpriteFacing;

// 칸 하나는 32화소이고 이 거리에서 64 cm다.
constexpr double PlaneDistance = 256.0;
constexpr double CellCm = 64.0;
constexpr int32 CellPixels = 32;
constexpr uint32 Columns = 8;
// world 공간 묶음의 기준점이다. 입자 값은 이 점에서 잰다.
constexpr Vec3d WorldOrigin(200.0, 16.0, -8.0);
// 가장자리에서 이만큼(화소) 안은 비교하지 않는다.
constexpr double EdgePixels = 1.5;
constexpr double ColorTolerance = 0.01;
constexpr double VelocityTolerance = 2.0e-3;
constexpr float DeltaSeconds = 0.1f;
constexpr usize ColorChannels = 4;

// 마스크 입자와 벽이다. 빛이 45°로 내려가 그림자는 입자보다 벽까지 거리만큼 아래에 진다.
constexpr double MaskedDistance = 300.0;
constexpr double WallDistance = 400.0;
constexpr Vec3d MaskedPosition(MaskedDistance, -120.0, -90.0);
constexpr double MaskedWidth = 120.0;
constexpr double MaskedHeight = 30.0;

// 메시와 섞인 투명의 cube 앞면 거리(평면 거리에 대한 비)와 M_Translucent의 색·불투명도다.
constexpr double MeshDepthScale = 0.8;
constexpr Vec3d MeshColor(0.9, 0.2, 0.1);
constexpr double MeshOpacity = 0.35;
constexpr double SpriteOpacity = 0.5;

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

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

Vec3d ToDouble(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

// 칸 가운데의 평면 위 world 위치다.
Vec3d CellCenter(uint32 column, uint32 row) noexcept {
    return Vec3d(PlaneDistance, (column + 0.5) * CellCm - Columns * CellCm * 0.5,
                 CellCm * 2.0 - (row + 0.5) * CellCm);
}

IntVec2 CellMiddle(uint32 column, uint32 row) noexcept {
    return IntVec2(static_cast<int32>(column) * CellPixels + CellPixels / 2,
                   static_cast<int32>(row) * CellPixels + CellPixels / 2);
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

Mat4d LocalTransform() noexcept {
    return MakeRotation(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion()) *
           Mat4d::Translation(Vec3d(240.0, 100.0, 20.0));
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

Vec3d SafeNormal(const Vec3d& value) noexcept {
    return value * (1.0 / math::Max(value.Length(), 1.0e-6));
}

// sprite 네 모서리의 world 위치다(카메라는 원점, 앞 +X·오른쪽 +Y·위 +Z — UE GetTangents).
void SpriteCorners(const BasisCase& test, const Vec3d& position, Vec3d (&corners)[4]) noexcept {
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
    for (uint32 corner = 0; corner < 4; ++corner) {
        corners[corner] =
            center + turnedRight * (width * (U[corner] - static_cast<double>(sprite.pivot.x))) +
            turnedUp * (height * (V[corner] - static_cast<double>(sprite.pivot.y)));
    }
}

// world 위치의 화소 좌표다(수평 화각 90°).
Vec2d PixelOf(const Vec3d& position) noexcept {
    const double half = ParticleSceneSize.x * 0.5;
    return Vec2d(half + position.y / position.x * half,
                 ParticleSceneSize.y * 0.5 - position.z / position.x * half);
}

// 볼록 사각형 안쪽으로 들어온 깊이(화소)다. 음수면 밖이다.
double PixelsInside(const Vec3d (&corners)[4], const Vec2d& pixel) noexcept {
    Vec2d points[4];
    double area = 0.0;
    for (uint32 index = 0; index < 4; ++index) {
        points[index] = PixelOf(corners[index]);
    }

    for (uint32 index = 0; index < 4; ++index) {
        const Vec2d& a = points[index];
        const Vec2d& b = points[(index + 1) % 4];
        area += a.x * b.y - a.y * b.x;
    }

    const double side = area >= 0.0 ? 1.0 : -1.0;
    double inside = 1.0e9;
    for (uint32 index = 0; index < 4; ++index) {
        const Vec2d& a = points[index];
        const Vec2d& b = points[(index + 1) % 4];
        const Vec2d edge = b - a;
        const double length = math::Max(edge.Length(), 1.0e-6);
        inside = math::Min(inside,
                           side * (edge.x * (pixel.y - a.y) - edge.y * (pixel.x - a.x)) / length);
    }

    return inside;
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

Vec3d Blend(const Vec3d& below, const Vec3d& color, double opacity) noexcept {
    return color * opacity + below * (1.0 - opacity);
}

// ---- 읽기 ----

Vec3d ColorAt(const Array<uint8>& image, const IntVec2& pixel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data());
    const usize at = (static_cast<usize>(pixel.y) * static_cast<usize>(ParticleSceneSize.x) +
                      static_cast<usize>(pixel.x)) *
                     ColorChannels;
    return Vec3d(static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at + 1])),
                 static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at + 2])));
}

struct VelocitySample {
    double x = 0.0;
    double y = 0.0;
    bool written = false;
};

VelocitySample VelocityAt(const Array<uint8>& image, const IntVec2& pixel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data());
    const usize at = (static_cast<usize>(pixel.y) * static_cast<usize>(ParticleSceneSize.x) +
                      static_cast<usize>(pixel.x)) *
                     2;
    VelocitySample sample;
    sample.x = static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at]));
    sample.y = static_cast<double>(platform::PlatformMath::HalfToFloat(halves[at + 1]));
    sample.written = sample.x < static_cast<double>(render::RendererVelocityNotWrittenMarker);
    return sample;
}

double ColorError(const Vec3d& got, const Vec3d& expected) noexcept {
    return math::Max(math::Max(math::Abs(got.x - expected.x), math::Abs(got.y - expected.y)),
                     math::Abs(got.z - expected.z));
}

// 칸 하나를 사각형 하나와 대조한 결과다.
struct QuadMeasure {
    uint32 covered = 0;
    uint32 wrong = 0;
};

// 칸 안 화소마다 사각형 안이면 color(화소), 밖이면 검정이어야 한다.
template <typename ColorOf>
QuadMeasure MeasureQuad(const Array<uint8>& image, uint32 column, uint32 row,
                        const Vec3d (&corners)[4], const ColorOf& colorOf) noexcept {
    QuadMeasure result;
    const IntVec2 first(static_cast<int32>(column) * CellPixels,
                        static_cast<int32>(row) * CellPixels);
    for (int32 y = first.y; y < first.y + CellPixels; ++y) {
        for (int32 x = first.x; x < first.x + CellPixels; ++x) {
            const Vec2d center(x + 0.5, y + 0.5);
            const double inside = PixelsInside(corners, center);
            if (math::Abs(inside) < EdgePixels) {
                continue;
            }

            const Vec3d expected = inside > 0.0 ? colorOf(center) : Vec3d(0.0, 0.0, 0.0);
            const Vec3d got = ColorAt(image, IntVec2(x, y));
            result.covered += inside > 0.0 ? 1u : 0u;
            if (ColorError(got, expected) > ColorTolerance && result.wrong++ == 0) {
                printf("    scene PT cell (%u, %u) pixel (%d, %d): (%.3f, %.3f, %.3f), expected "
                       "(%.3f, %.3f, %.3f)\n",
                       column, row, x, y, got.x, got.y, got.z, expected.x, expected.y, expected.z);
            }
        }
    }

    return result;
}

Vec3d Rgb(const Vec4& color) noexcept {
    return Vec3d(static_cast<double>(color.x), static_cast<double>(color.y),
                 static_cast<double>(color.z));
}

void CheckBasisRow(const Array<uint8>& image, ParticleSceneCheck check) noexcept {
    uint32 wrong = 0;
    bool covered = true;
    for (uint32 column = 0; column < Columns; ++column) {
        const BasisCase test = BasisCaseOf(column);
        Vec3d corners[4];
        SpriteCorners(test, CellCenter(column, 0), corners);
        const Vec3d color = Rgb(test.sprite.color);
        const QuadMeasure measured =
            MeasureQuad(image, column, 0, corners, [&](const Vec2d&) noexcept { return color; });
        printf("    scene PT basis %u: covered %u, wrong %u\n", column, measured.covered,
               measured.wrong);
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
        Vec3d corners[4];
        SpriteCorners(test, CellCenter(column, 1), corners);
        const IntVec2 middle = CellMiddle(column, 1);
        const double width = static_cast<double>(test.sprite.size.x) * CellPixels / CellCm;
        const double height = static_cast<double>(test.sprite.size.y) * CellPixels / CellCm;
        const QuadMeasure measured =
            MeasureQuad(image, column, 1, corners, [&](const Vec2d& pixel) noexcept {
                return ValueColor(column, Vec2d((pixel.x - middle.x) / width + 0.5,
                                                (pixel.y - middle.y) / height + 0.5));
            });
        printf("    scene PT value %u: covered %u, wrong %u\n", column, measured.covered,
               measured.wrong);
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
    Vec3d corners[4];
    SpriteCorners(local, CellCenter(LocalColumn, 1), corners);
    const QuadMeasure measured = MeasureQuad(image, LocalColumn, 1, corners,
                                             [](const Vec2d&) noexcept { return Rgb(LocalColor); });
    printf("    scene PT local space: covered %u, wrong %u\n", measured.covered, measured.wrong);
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

void CheckMaskedRow(const Array<uint8> (&colors)[ParticleSceneFrames],
                    ParticleSceneCheck check) noexcept {
    const auto pixelAt = [](const Vec3d& position) noexcept {
        const Vec2d pixel = PixelOf(position);
        return IntVec2(static_cast<int32>(pixel.x), static_cast<int32>(pixel.y));
    };
    const Vec3d quarter(0.0, MaskedWidth * 0.25, 0.0);
    const Vec3d kept = ColorAt(colors[0], pixelAt(MaskedPosition + quarter));
    const Vec3d clipped = ColorAt(colors[0], pixelAt(MaskedPosition - quarter));
    const Vec3d maskedColor(0.4, 0.2, 0.7);
    check(ColorError(kept, maskedColor) <= ColorTolerance &&
              ColorError(clipped, maskedColor) > 0.05 && clipped.y > 0.0,
          "scene PT a masked particle shows the wall through its clipped half");

    // 벽에 드리운 그림자의 가운데와 잘린 쪽이다.
    const double fall = WallDistance - MaskedDistance;
    const Vec3d onWall(WallDistance, MaskedPosition.y, MaskedPosition.z - fall);
    const IntVec2 shadowed = pixelAt(onWall + quarter);
    const IntVec2 lit = pixelAt(onWall - quarter);
    const double shadowRatio =
        ColorAt(colors[1], shadowed).y / math::Max(ColorAt(colors[0], shadowed).y, 1.0e-6);
    const double litRatio =
        ColorAt(colors[1], lit).y / math::Max(ColorAt(colors[0], lit).y, 1.0e-6);
    printf("    scene PT shadow: kept half %.3f, clipped half %.3f\n", shadowRatio, litRatio);
    check(shadowRatio < 0.2 && math::Abs(litRatio - 1.0) < 0.02,
          "scene PT a masked particle casts the shadow of its kept half");
}

void CheckVelocityCells(const Array<uint8>& velocity, ParticleSceneCheck check) noexcept {
    // 화면 이동 = 이전 UV − 현재 UV다.
    const auto expectedOf = [](const Vec3d& current, const Vec3d& previous) noexcept {
        const Vec2d move = PixelOf(previous) - PixelOf(current);
        return Vec2d(move.x / ParticleSceneSize.x, move.y / ParticleSceneSize.y);
    };
    const auto errorAt = [&](uint32 column, uint32 row, const Vec2d& expected) noexcept {
        const VelocitySample sample = VelocityAt(velocity, CellMiddle(column, row));
        printf("    scene PT velocity (%u, %u): %s (%.5f, %.5f), expected (%.5f, %.5f)\n", column,
               row, sample.written ? "written" : "empty", sample.x, sample.y, expected.x,
               expected.y);
        return sample.written
                   ? math::Max(math::Abs(sample.x - expected.x), math::Abs(sample.y - expected.y))
                   : 1.0;
    };
    const Vec3d moving = CellCenter(5, 0);
    const Vec3d step = ToDouble(BasisCaseOf(5).sprite.velocity) * static_cast<double>(DeltaSeconds);
    check(errorAt(5, 0, expectedOf(moving, moving - step)) <= VelocityTolerance,
          "scene PT particle velocity moves back by its speed");
    const BasisCase accurate = BasisCaseOf(0);
    const Vec3d previous = WorldOrigin + ToDouble(accurate.sprite.previousPosition);
    check(errorAt(0, 0, expectedOf(CellCenter(0, 0), previous)) <= VelocityTolerance,
          "scene PT accurate particle velocity uses the previous position");
    check(!VelocityAt(velocity, CellMiddle(1, 0)).written,
          "scene PT a batch without motion vectors writes no velocity");
}

} // namespace

render::RenderParticleFrame ParticleSceneFrame::Packet() const noexcept {
    render::RenderParticleFrame packet;
    packet.values = values.View();
    packet.halfValues = halfValues.View();
    packet.intValues = intValues.View();
    packet.materialOverrides = overrides.View();
    packet.batches = batches.View();
    return packet;
}

render::ViewDesc MakeParticleSceneView(render::RenderPath path) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = ParticleSceneSize;
    view.bufferSize = ParticleSceneSize;
    view.renderPath = path;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

render::RenderLightDesc ParticleSceneSun() noexcept {
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = Vec3d(-1.0, 0.0, 1.0).TryNormalize().Value();
    light.tangent = Vec3d(0.0, 1.0, 0.0);
    light.color = Vec3d(3.0, 3.0, 3.0);
    light.castShadows = true;
    light.dynamicShadowDistance = 600.0;
    return light;
}

render::RenderInstanceDesc ParticleSceneObjectDesc(ParticleSceneObject object) noexcept {
    // cube는 한 변 100 cm이고 벽과 판은 얇게 줄인다.
    constexpr double Thin = 0.01;
    render::RenderInstanceDesc desc;
    desc.localToWorld = Mat4d::Identity();
    const auto particles = [&desc](const Vec3d& center, double extent) noexcept {
        desc.kind = render::RenderInstanceKind::Particles;
        desc.localBounds.center = center;
        desc.localBounds.extent = Vec3d(extent, extent, extent);
        desc.localBounds.sphereRadius = extent * 1.75;
    };
    switch (object) {
    case ParticleSceneObject::ParticleWorld:
        particles(Vec3d(PlaneDistance, 0.0, 0.0), 400.0);
        break;
    case ParticleSceneObject::ParticleLocal:
        particles(Vec3d(0.0, 0.0, 0.0), 200.0);
        desc.localToWorld = LocalTransform();
        break;
    case ParticleSceneObject::ParticleFirst:
        particles(CellCenter(PriorityColumn, 2), 40.0);
        desc.translucencySortPriority = 1;
        break;
    case ParticleSceneObject::ParticleEqual:
        particles(CellCenter(EqualColumn, 2), 40.0);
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
        desc.localToWorld = Mat4d::Scale(Vec3d(Thin, 8.0, 1.9)) *
                            Mat4d::Translation(Vec3d(WallDistance + Thin * 50.0, 0.0, -200.0));
        break;
    }

    desc.actorWorldPosition = desc.localToWorld.GetTranslation();
    return desc;
}

bool BuildParticleSceneFrame(uint32 step, const ParticleSceneMaterials& materials,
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

    Sprite masked;
    masked.position = ToFloat(MaskedPosition - WorldOrigin);
    masked.size = Vec2(static_cast<float>(MaskedWidth), static_cast<float>(MaskedHeight));
    masked.color = Vec4(0.4f, 0.2f, 0.7f, 1.0f);
    RenderParticleBatch maskedBatch =
        WorldBatch(ParticleSceneObject::ParticleWorld, materials.masked);
    maskedBatch.castShadow = step != 0;
    return ok && AppendBatch(frame, maskedBatch, Span<const Sprite>(&masked, 1));
}

void CheckParticleScene(const Array<uint8> (&colors)[ParticleSceneFrames],
                        const Array<uint8>& velocity, ParticleSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(ParticleSceneSize.x) * static_cast<usize>(ParticleSceneSize.y);
    const bool sized = colors[0].Size() == pixels * ColorChannels * sizeof(uint16) &&
                       colors[1].Size() == colors[0].Size() &&
                       velocity.Size() == pixels * 2 * sizeof(uint16);
    check(sized, "scene PT images have the view size");
    if (!sized) {
        return;
    }

    CheckBasisRow(colors[1], check);
    CheckValueRow(colors[1], check);
    CheckSortRow(colors[1], check);
    CheckMaskedRow(colors, check);
    CheckVelocityCells(velocity, check);
}

} // namespace sandbox
