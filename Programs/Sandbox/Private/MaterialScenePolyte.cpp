#include "MaterialScenePolyte.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>
#include <string.h>

using namespace rocks;

namespace sandbox {

namespace {

// 두 삼각형의 경계가 1/256 픽셀까지 달라 가장자리 픽셀은 한쪽에만 있을 수 있다.
constexpr double MaxEdgeRatio = 0.02;
// 값이 크게 다른 픽셀이다. 섹션의 경계와 가장자리에서만 난다.
constexpr double OutlierRatio = 0.02;
// motion vector offset이 가리키는 자리도 가장자리일 수 있다.
constexpr double VelocityOutlierRatio = 0.04;
// 보통 메시의 미분은 삼각형 밖으로 이은 값을 2 × 2 묶음에서 뺀 것이라, 삼각형의 경계마다 다를 수
// 있다.
constexpr double DerivativeOutlierRatio = 0.03;
// 조립 메시의 부품은 반지름이 보통 구의 0.18–0.28배라 UV가 픽셀마다 3.6–5.6배 빨리 변하고, 위의
// 차이도 그만큼 커서 한도를 넘는 픽셀이 많다. 같은 장면을 CPU로 그려 두 미분을 견주면 4.3%다(보통
// 구는 2.5%). WARP에서는 4.4%와 2.3%였다.
constexpr double AssemblyDerivativeOutlierRatio = 0.05;
// 왼쪽 구의 한 프레임 이동(cm)이다.
constexpr double SceneMoveStep = 4.0;
constexpr float SceneFrameTime = 0.1f;
// 카메라가 움직이는 그림에서 한 프레임에 가는 거리(cm)다.
constexpr double CameraMoveSide = 3.0;
constexpr double CameraMoveUp = 1.5;
// 스킨 그림에서 굽힌 각(라디안), 프레임마다 더하는 각, 들어 올린 거리(cm)다.
constexpr double PoseBend = 0.45;
constexpr double PoseBendStep = 0.03;
constexpr double PoseLift = 25.0;
static_assert(PoseLift < PolyteScenePoseReach, "the bounds of a skinned mesh hold every pose");
// 한쪽만 velocity를 쓴 픽셀의 차이다.
constexpr double MissingVelocity = 10.0;

// 묶음 그림의 끝 거리와, 그 밖에 놓는 자리 1의 위치(cm)다. 화면 안의 빈 곳이라 버리지 않으면
// 그림이 달라진다.
constexpr float GroupEndDistance = 700.0f;
constexpr double FarSlotAhead = 900.0;
constexpr double FarSlotSide = 250.0;
constexpr double FarSlotUp = 330.0;

// 묶음 그림에서 자리 0의 변환이다. 배율이 고르므로 물체의 변환이 기울지 않는다.
Mat4d PolyteSceneSlotLocal() noexcept {
    return Mat4d::Scale(Vec3d::Splat(0.5)) *
           MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.0, 0.8), 0.9)) *
           Mat4d::Translation(Vec3d(30.0, -20.0, 10.0));
}

// 값 하나(또는 셋)의 견주는 방법이다.
struct ValueRule {
    const char* what = "";
    // 이보다 큰 차이는 outlierRatio만큼의 픽셀에서만 난다.
    double outlier = 0.0;
    // outlier를 넘지 않은 픽셀의 평균이다.
    double mean = 0.0;
    double outlierRatio = OutlierRatio;
};

enum class PolyteSceneValue : uint8 {
    Normal,
    Material,
    BaseColor,
    Emissive,
    Velocity,
    VelocityFlags,
    Count
};

constexpr uint32 PolyteSceneValueCount = static_cast<uint32>(PolyteSceneValue::Count);

// 법선은 두 쪽의 저장 정밀도(8 bit)가 다르다. 자체발광은 화면 미분이라 한쪽이 앞쪽 픽셀, 다른 쪽이
// 2 × 2 묶음의 차이다. velocity는 화면 UV의 이동과 깊이 비다.
constexpr ValueRule ValueRules[PolyteSceneValueCount] = {
    {"scene PY Polyte writes the normals of the ordinary mesh", 0.03, 0.006},
    {"scene PY Polyte writes the material values of the ordinary mesh", 0.02, 0.004},
    {"scene PY Polyte writes the base color of the ordinary mesh", 0.03, 0.005},
    {"scene PY Polyte writes the emissive derivatives of the ordinary mesh", 0.05, 0.01,
     DerivativeOutlierRatio},
    {"scene PY Polyte writes the velocity of the ordinary mesh", 0.001, 0.0002,
     VelocityOutlierRatio},
    {"scene PY Polyte writes the velocity flags of the ordinary mesh", 0.5, 0.001}};

// 굽히지도 밀지도 않은 메시의 법선이다. 두 쪽이 같은 정점을 그리므로 섹션의 경계에서만 크게
// 다르다. tangent의 축을 잘못 고른 정점은 가는 줄로만 드러나 다른 메시의 한도에 묻힌다(그 결함은
// 픽셀의 0.24%였고, 고친 뒤에는 0.01%를 넘지 않는다).
constexpr ValueRule StaticNormalRule = {"scene PY Polyte writes the normals of the ordinary mesh",
                                        0.03, 0.006, 0.001};
// 광원이 있는 그림에서 자체발광 대신 보는 값이다. 그림자의 경계에서만 크게 다를 수 있다.
constexpr ValueRule ShadowedColorRule = {"scene PY Polyte casts the shadows of the ordinary mesh",
                                         0.15, 0.02, 0.03};
// 캡처 그림의 색이다. 두 길은 표면을 GBuffer에 담는가만 다르므로 그 정밀도만큼 다르다.
constexpr ValueRule CaptureColorRule = {
    "scene PY the Polyte capture has the colors of the mesh capture", 0.1, 0.01, 0.03};
constexpr ValueRule AssemblyEmissiveRule = {
    "scene PY Polyte writes the emissive derivatives of the ordinary mesh", 0.05, 0.01,
    AssemblyDerivativeOutlierRatio};
constexpr ValueRule BakedColorRule = {
    "scene PY Polyte adds the baked lighting of the ordinary mesh", 0.15, 0.02, 0.03};
constexpr ValueRule IndirectIrradianceRule = {
    "scene PY Polyte writes the indirect irradiance of the ordinary mesh", 0.03, 0.006};
// GBufferShadingModel.rsh의 정적 조명 표지다: 라이트맵, 볼륨 라이트맵, 한 점 그림자.
constexpr uint32 LightmapMark = 0x20;
constexpr uint32 VolumeLightmapMark = 0x40;
constexpr uint32 SingleSampleMark = 0x80;
constexpr uint32 StaticLightingMarks = LightmapMark | VolumeLightmapMark | SingleSampleMark;
// 편집 그림의 장치 깊이다. 큰 쪽에 대한 비로 견준다.
constexpr ValueRule CustomDepthRule = {
    "scene PY Polyte writes the custom depth of the ordinary mesh", 0.002, 0.0005};
// 카드 atlas의 값이다. 구의 가장자리에서는 깊이와 법선이 가파르다.
constexpr ValueRule CardRules[] = {
    {"scene PY Polyte writes the card depth of the ordinary mesh", 0.01, 0.001},
    {"scene PY Polyte writes the card color of the ordinary mesh", 0.03, 0.005},
    {"scene PY Polyte writes the card normals of the ordinary mesh", 0.03, 0.006},
    {"scene PY Polyte writes the card emissive of the ordinary mesh", 0.01, 0.001}};
constexpr uint32 CardRuleCount = sizeof(CardRules) / sizeof(CardRules[0]);
// 구의 반지름, 카드의 평면 반 폭, 앞면까지의 거리, 깊이 반 크기(cm)다. 깊이는 앞쪽 반구의
// 대부분이고 카드의 모서리에는 표면이 없다.
constexpr float CardSphereRadius = 100.0f;
constexpr float CardPlaneHalf = 90.0f;
constexpr float CardFront = 105.0f;
constexpr float CardDepthHalf = 45.0f;
// 스텐실이 mask로 남기는 bit다.
constexpr uint8 PolyteSceneStencils[PolyteSceneObjects] = {37, 255};
constexpr uint8 PolyteSceneStencilKept[PolyteSceneObjects] = {37, 16};
// 계수 atlas의 texel이다. 밝기는 알파에 있다(PolyteSceneLighting의 배율로 한 단계가 log2 0.47).
// 작으면 GBuffer C의 알파(log2 / 16)에서 mip 차이가 평균 한도에 묻힌다.
constexpr uint32 AtlasBrightness = 100;
constexpr uint32 AtlasBrightnessPerMip = 15;
constexpr uint32 AtlasChannelBase = 140;
constexpr uint32 AtlasChannelRange = 96;
constexpr uint8 AtlasDirection[4] = {80, 128, 180, 0};
// 정적 그림자의 반그림자 폭의 역수다.
constexpr float AtlasInvPenumbra = 2.0f;
// 그림자가 이보다 많은 픽셀을 어둡게 해야 한다.
constexpr double MinShadowRatio = 0.05;
// 변위를 끄면 이보다 많은 픽셀의 법선이 크게 달라야 한다. 대조가 허용하는 OutlierRatio보다 크다.
constexpr double MinDisplacedRatio = 0.05;
static_assert(MinDisplacedRatio > OutlierRatio, "a flat image fails the comparison");
// 더 성기게 나눈 윤곽은 조금 안으로 들어간다. 빠진 픽셀이 이보다 많으면 버린 patch가 있다.
constexpr double MaxRefitLostRatio = 0.02;
// 변위 그림에서 작은 삼각형의 변 길이(픽셀)다. 그림자 지도에서는 구가 화면보다 훨씬 커서 더 성기게
// 나눈다: 견줄 메시보다는 잘고, 삼각형 수는 기본 목록에 든다.
constexpr float DisplacedPixels = 1.0f;
constexpr float DisplacedShadowPixels = 8.0f;

// 원래 삼각형을 그대로 고르는 값과, 잎 다발이 모두 voxel이 되는 값이다. 첫 voxel 단계의 오차는
// 5.2 cm다. 고를 때는 cluster의 LOD 구(반지름 120–133 cm)에서 가장 가깝고 비스듬한 자리로 재므로 이
// 거리에서 9.1–10.6픽셀이고, 둘째 단계는 17–19픽셀이다. 첫 단계보다 작은 값이면 삼각형을 고른다.
constexpr float FinestPixelsPerEdge = 0.01f;
constexpr float LeavesPixelsPerEdge = 14.0f;
// 잎 다발을 찍을 카드의 한 변(texel)이다. 카드 180 cm에서 texel 하나가 5.6 cm라 첫 voxel 단계의
// 오차가 1 texel 안이다. 더 고운 카드에는 삼각형을 찍는다.
constexpr uint32 LeavesCardResolution = 32;
// 잎 다발의 voxel과 원본에서 다를 수 있는 폭이다: 덮은 넓이의 비, 평균값, 밝기와 거리의 비다.
constexpr double LeavesAreaTolerance = 0.15;
constexpr double LeavesValueTolerance = 0.05;
constexpr double LeavesBrightnessTolerance = 0.15;
constexpr double LeavesDepthTolerance = 0.03;
// velocity의 평균이 다를 수 있는 비와 그 바닥(화면 UV와 깊이 비)이다.
constexpr double LeavesVelocityTolerance = 0.1;
constexpr double LeavesVelocityFloor = 5.0e-4;
// 물체 하나가 덮어야 하는 화면의 비율의 역수다.
constexpr usize LeavesMinArea = 32;

struct ValueSum {
    double total = 0.0;
    double largest = 0.0;
    uint32 outliers = 0;
};

double ByteOf(const Array<uint8>& image, usize index) noexcept {
    return static_cast<double>(image[index]) / 255.0;
}

Vec3d ByteColor(const Array<uint8>& image, usize pixel) noexcept {
    return Vec3d(ByteOf(image, pixel * 4), ByteOf(image, pixel * 4 + 1),
                 ByteOf(image, pixel * 4 + 2));
}

Vec3d PackedNormal(const Array<uint8>& image, usize pixel) noexcept {
    uint32 word = 0;
    platform::MemoryCopy(&word, image.Data() + pixel * sizeof(word), sizeof(word));
    constexpr uint32 Mask = 1023u;
    return Vec3d(static_cast<double>(word & Mask), static_cast<double>((word >> 10) & Mask),
                 static_cast<double>((word >> 20) & Mask)) /
           static_cast<double>(Mask);
}

double HalfOf(const Array<uint8>& image, usize pixel, usize channel) noexcept {
    uint16 half = 0;
    platform::MemoryCopy(&half, image.Data() + (pixel * 4 + channel) * sizeof(half), sizeof(half));
    return static_cast<double>(platform::PlatformMath::HalfToFloat(half));
}

Vec3d HalfColor(const Array<uint8>& image, usize pixel) noexcept {
    return Vec3d(HalfOf(image, pixel, 0), HalfOf(image, pixel, 1), HalfOf(image, pixel, 2));
}

bool WritesVelocityAt(const PolyteSceneImages& images, usize pixel) noexcept {
    return HalfOf(images.velocity, pixel, 0) <
           static_cast<double>(render::RendererVelocityNotWrittenMarker);
}

Vec3d ValueOf(const PolyteSceneImages& images, PolyteSceneValue value, usize pixel) noexcept {
    switch (value) {
    case PolyteSceneValue::Normal:
        return PackedNormal(images.gbufferA, pixel);
    case PolyteSceneValue::Material:
        return ByteColor(images.gbufferB, pixel);
    case PolyteSceneValue::BaseColor:
        return ByteColor(images.gbufferC, pixel);
    case PolyteSceneValue::Emissive:
        return HalfColor(images.sceneColor, pixel);
    case PolyteSceneValue::Velocity:
        return WritesVelocityAt(images, pixel) ? HalfColor(images.velocity, pixel)
                                               : Vec3d(MissingVelocity, 0.0, 0.0);
    default:
        return Vec3d(HalfOf(images.velocity, pixel, 3), 0.0, 0.0);
    }
}

double LargestValueDifference(const Vec3d& left, const Vec3d& right) noexcept {
    const Vec3d difference = left - right;
    return math::Max(math::Abs(difference.x),
                     math::Max(math::Abs(difference.y), math::Abs(difference.z)));
}

// 표면이 있는 픽셀이다(shading model이 0이 아니다).
bool IsCovered(const PolyteSceneImages& images, usize pixel) noexcept {
    return images.gbufferB[pixel * 4 + 3] != 0;
}

// 표면 사이에 낀 좁은 빈틈의 픽셀 수다: 가로나 세로로 두 픽셀 안의 양쪽이 모두 표면이다.
uint32 CountNarrowGaps(const PolyteSceneImages& images) noexcept {
    constexpr int32 Reach = 2;
    uint32 gaps = 0;
    for (int32 y = Reach; y < PolyteSceneSize.y - Reach; ++y) {
        for (int32 x = Reach; x < PolyteSceneSize.x - Reach; ++x) {
            const auto covered = [&](int32 right, int32 down) noexcept {
                return IsCovered(images, static_cast<usize>(y + down) * PolyteSceneSize.x +
                                             static_cast<usize>(x + right));
            };
            const bool across =
                (covered(-1, 0) || covered(-2, 0)) && (covered(1, 0) || covered(2, 0));
            const bool along =
                (covered(0, -1) || covered(0, -2)) && (covered(0, 1) || covered(0, 2));
            gaps += !covered(0, 0) && (across || along) ? 1u : 0u;
        }
    }

    return gaps;
}

// 윤곽이 조금 달라 생기는 차이의 한도다.
constexpr uint32 MaxBoundaryGaps = 4;

const ValueRule& RuleOf(const PolyteSceneRun& run, uint32 value) noexcept {
    if (value == static_cast<uint32>(PolyteSceneValue::Normal) &&
        (run.meshes == PolyteSceneMeshKind::Static || run.meshes == PolyteSceneMeshKind::Coarse)) {
        return StaticNormalRule;
    }

    if (value == static_cast<uint32>(PolyteSceneValue::Emissive)) {
        if (PolyteSceneIsLit(run.scene)) {
            return ShadowedColorRule;
        }

        if (PolyteSceneIsBaked(run.scene)) {
            return BakedColorRule;
        }

        if (PolyteSceneIsAssembly(run.meshes)) {
            return AssemblyEmissiveRule;
        }
    }

    return ValueRules[value];
}

uint32 ProxyWordOf(const Array<uint8>& image, usize pixel) noexcept {
    uint32 word = 0;
    platform::MemoryCopy(&word, image.Data() + pixel * sizeof(word), sizeof(word));
    return word;
}

// 값이 0이 아닌 픽셀 수다.
uint32 PixelsWritten(const Array<uint8>& image, usize pixels) noexcept {
    uint32 written = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        written += ProxyWordOf(image, pixel) != 0 ? 1u : 0u;
    }

    return written;
}

// 그림에 있는 모든 표면이 WPO 머티리얼이라 모두 velocity를 쓴다. 거리로 꺼진 구도 쓰고, 인스턴스의
// 설정으로 꺼진 구(Stopped의 오른쪽)는 쓰지 않는다. 그림자를 받는 바닥에는 WPO가 없다.
bool HasOnlyOffsets(const PolyteSceneRun& run) noexcept {
    return (run.scene == PolyteSceneCase::Still || run.scene == PolyteSceneCase::Editor) &&
           (run.offsets == PolyteSceneOffsets::Moving || run.offsets == PolyteSceneOffsets::Mixed ||
            run.offsets == PolyteSceneOffsets::Always);
}

// WPO 머티리얼을 쓰는 표면과 쓰지 않는 표면이 함께 있고 움직이지 않는 그림이다.
bool HasStillOffsets(const PolyteSceneRun& run) noexcept {
    return run.scene == PolyteSceneCase::Shadowed || run.scene == PolyteSceneCase::Editor ||
           run.scene == PolyteSceneCase::Cards ||
           (run.scene == PolyteSceneCase::Still &&
            (PolyteSceneIsDisplaced(run.meshes) || run.offsets != PolyteSceneOffsets::None));
}

Vec3d DirectionToLight(const Vec3d& position, const Vec3d& target) noexcept {
    return (position - target).TryNormalize().Value();
}

// 한 영역에서 센 픽셀과 값의 합이다.
struct AreaSum {
    uint32 count = 0;
    Vec3d total{};

    void Add(const Vec3d& value) noexcept {
        ++count;
        total = total + value;
    }

    Vec3d Mean() const noexcept {
        return total / static_cast<double>(math::Max(count, 1u));
    }
};

// 두 넓이가 LeavesAreaTolerance 안에서 같고 least 이상인가다.
bool AreAreasAlike(const AreaSum& left, const AreaSum& right, usize least) noexcept {
    const double difference =
        math::Abs(static_cast<double>(left.count) - static_cast<double>(right.count));
    return left.count >= least && right.count >= least &&
           difference <= static_cast<double>(right.count) * LeavesAreaTolerance;
}

void PrintAreas(const PolyteSceneRun& run, uint32 part, const char* what, const AreaSum& polyte,
                const AreaSum& meshes) noexcept {
    const Vec3d left = polyte.Mean();
    const Vec3d right = meshes.Mean();
    printf("    scene PY %s part %u %s: %u and %u pixels, mean (%.4f, %.4f, %.4f) and (%.4f, "
           "%.4f, %.4f)\n",
           run.name, part, what, polyte.count, meshes.count, left.x, left.y, left.z, right.x,
           right.y, right.z);
}

bool HasSize(const PolyteSceneImages& images, usize pixels) noexcept {
    return images.gbufferA.Size() == pixels * 4 && images.gbufferB.Size() == pixels * 4 &&
           images.gbufferC.Size() == pixels * 4 && images.sceneColor.Size() == pixels * 8 &&
           images.velocity.Size() == pixels * 8;
}

} // namespace

Mat4d PolyteSceneTransform(PolyteSceneCase scene, uint32 object, uint32 phase) noexcept {
    if (object >= PolyteSceneObjects) {
        return Mat4d::Scale(Vec3d(0.05, 7.0, 4.0)) * Mat4d::Translation(Vec3d(520.0, 0.0, 0.0));
    }

    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.6, 0.8), object == 0 ? 0.7 : -1.1);
    const Vec3d scale = object == 0 ? Vec3d(1.0, 1.0, 1.0) : Vec3d(-1.0, 1.2, 0.8);
    const double moved =
        scene == PolyteSceneCase::Moving && object == 0 ? SceneMoveStep * phase : 0.0;
    const Vec3d place(320.0, object == 0 ? moved - 140.0 : 140.0, moved * 0.5);
    return Mat4d::Scale(scale) * MakeRotation(turn) * Mat4d::Translation(place);
}

PolyteScenePose PolyteScenePoseOf(PolyteSceneCase scene, uint32 object, uint32 phase) noexcept {
    Mat4d lower;
    Mat4d upper;
    Mat4d top;
    if (object < PolyteSceneObjects) {
        const double moved = scene == PolyteSceneCase::Moving ? PoseBendStep * phase : 0.0;
        const double angle = (PoseBend + moved) * (object == 0 ? 1.0 : -1.0);
        upper = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.6, 0.8, 0.0), angle)) *
                Mat4d::Translation(Vec3d(0.0, 0.0, PoseLift));
        // 맨 위 두 본은 제 축으로도 돈다.
        top = MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), angle * 0.5)) * upper;
    }

    PolyteScenePose pose;
    for (uint32 bone = 0; bone < PolyteTestShape::BoneCount; ++bone) {
        const Mat4d matrix = bone < PolyteTestShape::BoneCount / 2   ? lower
                             : bone < PolyteTestShape::BoneCount - 2 ? upper
                                                                     : top;
        for (int32 axis = 0; axis < 3; ++axis) {
            for (int32 row = 0; row < 4; ++row) {
                pose.bones[bone].columns[axis][row] = static_cast<float>(matrix.At(row, axis));
            }
        }
    }

    return pose;
}

bool FillPolyteSceneAtlas(Array<uint8>& bytes, PolyteSceneAtlasTexture texture) noexcept {
    usize texels = 0;
    for (uint32 mip = 0; mip < PolyteSceneAtlasMips; ++mip) {
        const usize side = PolyteSceneAtlasSize >> mip;
        texels += side * side;
    }

    bytes.Clear();
    if (!bytes.TryReserve(texels * 4)) {
        return false;
    }

    for (uint32 mip = 0; mip < PolyteSceneAtlasMips; ++mip) {
        const uint32 side = PolyteSceneAtlasSize >> mip;
        // 계수 atlas는 위 절반이 색과 밝기, 아래 절반이 방향이다.
        const uint32 half = side / 2;
        for (uint32 y = 0; y < side; ++y) {
            for (uint32 x = 0; x < side; ++x) {
                uint8 texel[4] = {};
                if (texture == PolyteSceneAtlasTexture::StaticShadow) {
                    const uint8 distance = static_cast<uint8>((x * 2 + 1) * 255 / (side * 2));
                    platform::MemorySet(texel, distance, sizeof(texel));
                } else if (y < half) {
                    const uint32 across = (x * 2 + 1) * AtlasChannelRange / (side * 2);
                    const uint32 down = (y * 2 + 1) * AtlasChannelRange / (half * 2);
                    texel[0] = static_cast<uint8>(AtlasChannelBase + across);
                    texel[1] = static_cast<uint8>(AtlasChannelBase + down);
                    texel[2] = static_cast<uint8>(AtlasChannelBase + AtlasChannelRange - across);
                    // 다른 atlas는 빨강과 초록을 바꾼다(엉뚱한 atlas를 읽으면 색이 다르다).
                    if (texture == PolyteSceneAtlasTexture::OtherCoefficients) {
                        const uint8 red = texel[0];
                        texel[0] = texel[1];
                        texel[1] = red;
                    }

                    texel[3] = static_cast<uint8>(AtlasBrightness + mip * AtlasBrightnessPerMip);
                } else {
                    platform::MemoryCopy(texel, AtlasDirection, sizeof(texel));
                }

                if (!bytes.TryAppend(Span<const uint8>(texel, sizeof(texel)))) {
                    return false;
                }
            }
        }
    }

    return true;
}

render::RenderStaticLightingDesc PolyteSceneLighting(uint32 object) noexcept {
    render::RenderStaticLightingDesc lighting;
    lighting.texCoordIndex = object == 0 ? 1u : 0u;
    lighting.coordinateScaleBias = Vec4(0.8f, 0.8f, 0.1f, 0.1f);
    lighting.scaleVectors[0] = Vec4(1.0f, 1.0f, 1.0f, 8.0f);
    lighting.addVectors[0] = Vec4(0.0f, 0.0f, 0.0f, -4.0f);
    lighting.scaleVectors[1] = Vec4(2.0f, 2.0f, 2.0f, 0.0f);
    lighting.addVectors[1] = Vec4(-1.0f, -1.0f, -1.0f, 0.6f);
    // 정적 그림자가 없는 atlas의 구는 채널이 없다. 태양은 완전히 가린 것이다.
    lighting.shadowChannelMask = object == 0 ? 1u : 0u;
    lighting.invUniformPenumbraSize =
        Vec4(AtlasInvPenumbra, AtlasInvPenumbra, AtlasInvPenumbra, AtlasInvPenumbra);
    return lighting;
}

Mat4d PolyteSceneGroupTransform(PolyteSceneCase scene, uint32 object, uint32 phase) noexcept {
    return PolyteSceneSlotLocal().TryInverse().Value() * PolyteSceneTransform(scene, object, phase);
}

PolyteSceneGroups::PolyteSceneGroups(PolyteSceneCase scene) noexcept {
    for (uint32 slot = 0; slot < PolyteSceneGroupSlots; ++slot) {
        slots[slot] = slot;
        flags[slot] = static_cast<uint8>(render::RenderInstanceSlotReset);
        generations[slot] = 1;
    }

    for (uint32 object = 0; object < PolyteSceneMaxInstances; ++object) {
        const Mat4d toGroup = PolyteSceneGroupTransform(scene, object, 0).TryInverse().Value();
        const Mat4d culled =
            Mat4d::Translation(
                Vec3d(FarSlotAhead, object == 0 ? -FarSlotSide : FarSlotSide, FarSlotUp)) *
            toGroup;
        const Mat4d places[PolyteSceneGroupSlots] = {PolyteSceneSlotLocal(), culled};
        for (uint32 slot = 0; slot < PolyteSceneGroupSlots; ++slot) {
            for (int column = 0; column < 3; ++column) {
                for (int row = 0; row < 4; ++row) {
                    locals[object][slot].columns[column][row] =
                        static_cast<float>(places[slot].At(row, column));
                }
            }
        }

        render::RenderInstanceGroupUpdate& update = updates[object];
        update.id = render::RenderInstanceId{SlotHandle{object, 1}};
        update.values.slotCount = PolyteSceneGroupSlots;
        update.values.fadeEndDistance = GroupEndDistance;
        update.transformSlots = slots;
        update.transforms = locals[object];
        update.transformFlags = flags;
        update.generations = generations;
        update.randomSlots = slots;
        update.randoms = randoms;
    }
}

render::RenderLightDesc PolyteSceneLight(uint32 index, bool shadows) noexcept {
    const Vec3d target(420.0, 0.0, 0.0);
    render::RenderLightDesc light;
    light.castShadows = shadows;
    switch (index) {
    case 0:
        light.kind = render::RenderLightKind::Directional;
        light.direction = DirectionToLight(Vec3d(-0.8, 0.4, 0.35), Vec3d());
        light.color = Vec3d(2.0, 1.8, 1.6);
        light.dynamicShadowDistance = 2000.0;
        break;
    case 1:
        light.kind = render::RenderLightKind::Spot;
        light.position = Vec3d(60.0, 320.0, 160.0);
        light.direction = DirectionToLight(light.position, target);
        light.attenuationRadius = 1200.0;
        light.cosOuterCone = 0.76f;
        light.invCosConeDifference = 10.0f;
        light.color = Vec3d(300000.0, 360000.0, 300000.0);
        break;
    default:
        light.kind = render::RenderLightKind::Point;
        light.position = Vec3d(180.0, 0.0, 60.0);
        light.attenuationRadius = 900.0;
        light.color = Vec3d(120000.0, 120000.0, 160000.0);
        break;
    }

    if (light.kind != render::RenderLightKind::Point) {
        const Vec3d up(0.0, 0.0, 1.0);
        light.tangent = (up - light.direction * Dot(up, light.direction)).TryNormalize().Value();
    }

    return light;
}

render::RenderCustomDepthDesc PolyteSceneCustomDepth(PolyteSceneCase scene,
                                                     uint32 object) noexcept {
    render::RenderCustomDepthDesc desc;
    if (scene == PolyteSceneCase::Editor && object < PolyteSceneObjects) {
        desc.enabled = true;
        desc.stencilValue = PolyteSceneStencils[object];
        desc.stencilMask =
            object == 0 ? render::RenderStencilMask::Default : render::RenderStencilMask::Mask16;
    }

    return desc;
}

uint32 PolyteSceneEditorFlags(PolyteSceneCase scene, uint32 object) noexcept {
    if (scene != PolyteSceneCase::Editor) {
        return 0;
    }

    return object == 0 ? render::RenderInstanceEditorSelected
                       : render::RenderInstanceEditorSelected | render::RenderInstanceEditorSubdued;
}

Span<const uint8> PolyteSceneSectionStates(const PolyteSceneRun& run, uint32 object) noexcept {
    // 위 반구는 두 구 모두 머티리얼 셰이더로 깊이를 그리고 아래 반구는 고정 기능으로 그린다. 두
    // 길에서 외곽선을 빼 보고, 왼쪽 구의 위 반구는 숨긴다.
    static constexpr uint8 States[PolyteSceneObjects][PolyteTestShape::SectionCount] = {
        {render::RenderSectionHidden, render::RenderSectionNotOutlined},
        {render::RenderSectionNotOutlined, 0}};
    return run.sectionStates && object < PolyteSceneObjects
               ? Span<const uint8>(States[object], PolyteTestShape::SectionCount)
               : Span<const uint8>();
}

render::ViewDesc MakePolyteSceneView(const PolyteSceneRun& run, uint32 phase,
                                     bool showsObjects) noexcept {
    render::ViewDesc view;
    if (run.cameraMoves) {
        view.cameraLocation = Vec3d(0.0, CameraMoveSide * phase, CameraMoveUp * phase);
    }

    if (!showsObjects) {
        view.cameraLocation = Vec3d(1.0e5, 0.0, 0.0);
    }

    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = PolyteSceneSize;
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.renderPath = render::RenderPath::Deferred;
    view.realtimeUpdate = true;
    view.time = SceneFrameTime * static_cast<float>(phase + 1);
    if (run.offsets != PolyteSceneOffsets::None) {
        // WPO가 시간에 비례하므로 구가 눈에 띄게 옮겨진다. 잘못 고른 cluster는 제자리에 남는다.
        constexpr float OffsetTime = 2.0f;
        constexpr float AlwaysTime = 5.0f;
        constexpr double AlwaysCameraSide = 280.0;
        const bool always = run.offsets == PolyteSceneOffsets::Always;
        view.time += always ? AlwaysTime : OffsetTime;
        view.cameraLocation.y += always ? AlwaysCameraSide : 0.0;
    }

    view.realTime = view.time;
    view.deltaTime = SceneFrameTime;
    view.realDeltaTime = SceneFrameTime;
    view.motionBlur = false;
    if (run.scene == PolyteSceneCase::Editor) {
        view.editorView = true;
        // 스텐실도 쓴다.
        view.customDepthSettings.mode = 3;
    }

    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

render::RendererSystemSettings PolyteSceneSettings(const PolyteSceneRun& run,
                                                   bool polyte) noexcept {
    render::RendererSystemSettings settings;
    settings.polyte.enabled = polyte;
    settings.polyte.maxPixelsPerEdge =
        PolyteSceneHasLeaves(run.meshes) ? LeavesPixelsPerEdge : FinestPixelsPerEdge;
    settings.polyte.loadAllPages = !run.streamed;
    settings.polyte.tessellation = run.tessellation;
    settings.polyte.dicingStatistics = run.countsHiddenTriangles;
    if (run.cutMicroTriangles != 0) {
        settings.polyte.maxMicroTriangles = run.cutMicroTriangles;
    }

    if (PolyteSceneIsDisplaced(run.meshes)) {
        // 두 값의 곱이 작은 삼각형의 변 길이다.
        const float pixels =
            run.scene == PolyteSceneCase::Shadowed ? DisplacedShadowPixels : DisplacedPixels;
        settings.polyte.dicingRate = pixels / settings.polyte.maxPixelsPerEdge;
    }

    if (run.raster == PolyteSceneRaster::Software) {
        // 모서리가 이만큼 긴 cluster는 없다.
        settings.polyte.minPixelsPerEdgeHardware = 1.0e6f;
    } else if (run.raster == PolyteSceneRaster::Hardware) {
        settings.polyte.minPixelsPerEdgeHardware = 0.0f;
    }

    if (run.scene == PolyteSceneCase::Cards) {
        settings.radia.keepScene = true;
        settings.radia.atlasSize = 2048;
        // page가 다 올라온 뒤의 카드를 읽는다.
        settings.radia.recaptureEveryFrame = true;
        // 카드 크기 1 cm마다 1 texel이라 카드 하나가 페이지 넷을 쓴다.
        settings.radia.texelDensityScale = 1000.0f;
        settings.radia.maxTexelDensity = 1.0f;
        settings.radia.fixedResolution =
            PolyteSceneHasLeaves(run.meshes) ? LeavesCardResolution : 0u;
        settings.radia.dilation = render::RadiaDilation::None;
    }

    return settings;
}

PolyteSceneCards::PolyteSceneCards() noexcept
    : RadiaCardSceneCards(CardSphereRadius, CardPlaneHalf, CardFront, CardDepthHalf) {
}

void CheckPolyteScene(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                      const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    const bool sized = HasSize(polyte, pixels) && HasSize(meshes, pixels);
    check(sized, "scene PY images have the view size");
    if (!sized) {
        return;
    }

    uint32 covered = 0;
    uint32 edges = 0;
    uint32 moving = 0;
    ValueSum sums[PolyteSceneValueCount];
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const bool drawn = IsCovered(meshes, pixel);
        if (drawn != IsCovered(polyte, pixel)) {
            ++edges;
            continue;
        }

        if (!drawn) {
            continue;
        }

        ++covered;
        moving += WritesVelocityAt(meshes, pixel) ? 1u : 0u;
        for (uint32 index = 0; index < PolyteSceneValueCount; ++index) {
            const PolyteSceneValue value = static_cast<PolyteSceneValue>(index);
            const double difference = LargestValueDifference(ValueOf(polyte, value, pixel),
                                                             ValueOf(meshes, value, pixel));
            ValueSum& sum = sums[index];
            const bool outlier = difference > RuleOf(run, index).outlier;
            sum.total += outlier ? 0.0 : difference;
            sum.largest = math::Max(sum.largest, difference);
            sum.outliers += outlier ? 1u : 0u;
        }
    }

    printf("    scene PY %s: %u pixels compared, %u edge pixels, %u with velocity\n", run.name,
           covered, edges, moving);
    check(covered > pixels / 8 && edges <= covered * MaxEdgeRatio,
          "scene PY Polyte covers the pixels of the ordinary mesh");
    // 서 있는 그림에서는 WPO 머티리얼만 velocity를 쓴다.
    const bool allMoving = run.scene == PolyteSceneCase::Moving || HasOnlyOffsets(run);
    check(!allMoving && HasStillOffsets(run) ? moving != 0 && moving < covered
                                             : moving == (allMoving ? covered : 0u),
          "scene PY only the moving surfaces have a velocity");
    const double count = static_cast<double>(math::Max(covered, 1u));
    for (uint32 index = 0; index < PolyteSceneValueCount; ++index) {
        const ValueSum& sum = sums[index];
        const ValueRule& rule = RuleOf(run, index);
        printf("    scene PY %s value %u: mean %.5f, largest %.4f, outliers %u\n", run.name, index,
               sum.total / count, sum.largest, sum.outliers);
        check(sum.total / count <= rule.mean && sum.outliers <= count * rule.outlierRatio,
              rule.what);
    }
}

void CheckPolyteSceneEditor(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                            const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    const PolyteSceneImages* const both[] = {&polyte, &meshes};
    for (const PolyteSceneImages* const images : both) {
        if (images->customDepth.Size() != pixels || images->customStencil.Size() != pixels ||
            images->hitProxy.Size() != pixels * 4 || images->hitProxySection.Size() != pixels * 4 ||
            images->selection.Size() != pixels) {
            check(false, "scene PY editor images have the view size");
            return;
        }
    }

    struct Coverage {
        const char* name = "";
        const char* what = "";
        uint32 covered = 0;
        // 두 그림이 다른 픽셀이다. 가장자리에서만 난다.
        uint32 different = 0;
    };
    Coverage stencil{"stencil", "scene PY Polyte writes the custom stencil of the ordinary mesh"};
    Coverage proxy{"hit proxy", "scene PY Polyte writes the hit proxies of the ordinary mesh"};
    Coverage section{"hit proxy section",
                     "scene PY Polyte writes the picked sections of the ordinary mesh"};
    Coverage selection{"selection", "scene PY Polyte writes the selection of the ordinary mesh"};
    const auto count = [](Coverage& coverage, uint32 left, uint32 right) noexcept {
        coverage.covered += right != 0 ? 1u : 0u;
        coverage.different += left != right ? 1u : 0u;
    };
    uint32 objects[PolyteSceneObjects] = {};
    uint32 sections[PolyteTestShape::SectionCount] = {};
    uint32 depthPixels = 0;
    uint32 depthEdges = 0;
    ValueSum depth;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        count(stencil, polyte.customStencil[pixel], meshes.customStencil[pixel]);
        count(proxy, ProxyWordOf(polyte.hitProxy, pixel), ProxyWordOf(meshes.hitProxy, pixel));
        const uint32 sectionValue = ProxyWordOf(polyte.hitProxySection, pixel);
        count(section, sectionValue, ProxyWordOf(meshes.hitProxySection, pixel));
        if (sectionValue != 0 && sectionValue <= PolyteTestShape::SectionCount) {
            ++sections[sectionValue - 1];
        }

        count(selection, polyte.selection[pixel], meshes.selection[pixel]);
        for (uint32 object = 0; object < PolyteSceneObjects; ++object) {
            objects[object] +=
                polyte.customStencil[pixel] == PolyteSceneStencilKept[object] ? 1u : 0u;
        }

        const double left = static_cast<double>(polyte.customDepth[pixel]);
        const double right = static_cast<double>(meshes.customDepth[pixel]);
        // reversed-Z에서 0은 빈 자리다.
        if ((left > 0.0) != (right > 0.0)) {
            ++depthEdges;
            continue;
        }

        if (right <= 0.0) {
            continue;
        }

        ++depthPixels;
        const double difference = math::Abs(left - right) / math::Max(left, right);
        const bool outlier = difference > CustomDepthRule.outlier;
        depth.total += outlier ? 0.0 : difference;
        depth.largest = math::Max(depth.largest, difference);
        depth.outliers += outlier ? 1u : 0u;
    }

    const Coverage* const coverages[] = {&stencil, &proxy, &section, &selection};
    for (const Coverage* const coverage : coverages) {
        printf("    scene PY %s: %u pixels, %u differ\n", coverage->name, coverage->covered,
               coverage->different);
        // 외곽선에서 뺀 섹션이 있으면 선택은 반구 하나만 남는다.
        const usize least = coverage == &selection && run.sectionStates ? pixels / 32 : pixels / 8;
        check(coverage->covered > least && coverage->different <= coverage->covered * MaxEdgeRatio,
              coverage->what);
    }

    check(objects[0] > pixels / 32 && objects[1] > pixels / 32,
          "scene PY both objects write their own custom stencil");
    check(sections[0] > pixels / 32 && sections[1] > pixels / 32 &&
              sections[0] + sections[1] == PixelsWritten(polyte.hitProxy, pixels),
          "scene PY every picked pixel names one of the two sections");
    const double drawn = static_cast<double>(math::Max(depthPixels, 1u));
    printf("    scene PY custom depth: %u pixels, %u edge pixels, mean %.6f, largest %.4f, "
           "outliers %u\n",
           depthPixels, depthEdges, depth.total / drawn, depth.largest, depth.outliers);
    check(depthPixels > pixels / 8 && depthEdges <= depthPixels * MaxEdgeRatio &&
              depth.total / drawn <= CustomDepthRule.mean &&
              depth.outliers <= drawn * CustomDepthRule.outlierRatio,
          CustomDepthRule.what);
}

bool CollectPolyteSceneCards(const render::RadiaScene& radia, const RadiaCardSceneReadback& read,
                             PolyteSceneImages& images) noexcept {
    const render::RadiaSurfaceCache& surface = radia.SurfaceCache();
    images.cards.Clear();
    for (uint32 object = 0; object < PolyteSceneObjects; ++object) {
        const uint32 placed = radia.MeshCardsOf(object);
        if (placed == render::NoRadiaMeshCards) {
            return false;
        }

        const render::RadiaMeshCards& owner = radia.MeshCards(placed);
        for (uint32 card = owner.firstCard; card < owner.firstCard + owner.cardCount; ++card) {
            const uint32 level = surface.BaseLevel(card);
            if (level == 0) {
                return false;
            }

            const render::RadiaResidentLevel& resident = surface.Level(card, level);
            for (uint32 index = 0; index < resident.pageCount; ++index) {
                const render::RadiaSurfacePage& page = surface.Page(resident.firstPage + index);
                if (!page.mapped || page.atlas.x + page.atlas.width > read.size ||
                    page.atlas.y + page.atlas.height > read.size) {
                    return false;
                }

                const usize first =
                    static_cast<usize>(page.atlas.y) * read.size + static_cast<usize>(page.atlas.x);
                for (uint32 texel = 0; texel < page.atlas.width * page.atlas.height; ++texel) {
                    const usize row = texel / page.atlas.width;
                    const usize place = first + row * read.size + texel % page.atlas.width;
                    if (!images.cards.TryPushBack(RadiaCardTexelAt(read, place))) {
                        return false;
                    }
                }
            }
        }
    }

    return true;
}

void CheckPolyteSceneCards(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                           PolyteSceneCheck check) noexcept {
    const usize texels = meshes.cards.Size();
    check(texels != 0 && polyte.cards.Size() == texels, "scene PY both images have the same cards");
    if (texels == 0 || polyte.cards.Size() != texels) {
        return;
    }

    uint32 surface = 0;
    uint32 edges = 0;
    ValueSum sums[CardRuleCount];
    for (usize index = 0; index < texels; ++index) {
        const RadiaCardTexelValue& left = polyte.cards[index];
        const RadiaCardTexelValue& right = meshes.cards[index];
        if (left.valid != right.valid) {
            ++edges;
            continue;
        }

        if (!left.valid) {
            continue;
        }

        ++surface;
        const double differences[CardRuleCount] = {
            math::Abs(left.depth - right.depth), LargestValueDifference(left.color, right.color),
            math::Max(math::Abs(left.normalX - right.normalX),
                      math::Abs(left.normalY - right.normalY)),
            LargestValueDifference(left.emissive, right.emissive)};
        for (uint32 rule = 0; rule < CardRuleCount; ++rule) {
            const bool outlier = differences[rule] > CardRules[rule].outlier;
            sums[rule].total += outlier ? 0.0 : differences[rule];
            sums[rule].largest = math::Max(sums[rule].largest, differences[rule]);
            sums[rule].outliers += outlier ? 1u : 0u;
        }
    }

    printf("    scene PY cards: %u of %u texels have a surface, %u edge texels\n", surface,
           static_cast<uint32>(texels), edges);
    check(surface > texels / 2 && surface < texels && edges <= surface * MaxEdgeRatio,
          "scene PY Polyte covers the card texels of the ordinary mesh");
    const double count = static_cast<double>(math::Max(surface, 1u));
    for (uint32 rule = 0; rule < CardRuleCount; ++rule) {
        printf("    scene PY card value %u: mean %.5f, largest %.4f, outliers %u\n", rule,
               sums[rule].total / count, sums[rule].largest, sums[rule].outliers);
        check(sums[rule].total / count <= CardRules[rule].mean &&
                  sums[rule].outliers <= count * CardRules[rule].outlierRatio,
              CardRules[rule].what);
    }
}

namespace {

void CheckLeavesEditor(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                       const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    // 물체마다의 custom depth, 섹션마다의 집기, 선택이다. 앞의 번호는 0이 Polyte다.
    AreaSum depths[2][PolyteSceneObjects];
    AreaSum sections[2][PolyteTestShape::SectionCount];
    AreaSum selected[2];
    bool isNamed = true;
    for (uint32 side = 0; side < 2; ++side) {
        const PolyteSceneImages& images = side == 0 ? polyte : meshes;
        if (images.customDepth.Size() != pixels || images.customStencil.Size() != pixels ||
            images.hitProxy.Size() != pixels * 4 || images.hitProxySection.Size() != pixels * 4 ||
            images.selection.Size() != pixels) {
            check(false, "scene PY editor images have the view size");
            return;
        }

        for (usize pixel = 0; pixel < pixels; ++pixel) {
            for (uint32 object = 0; object < PolyteSceneObjects; ++object) {
                if (images.customStencil[pixel] == PolyteSceneStencilKept[object]) {
                    depths[side][object].Add(
                        Vec3d(static_cast<double>(images.customDepth[pixel]), 0.0, 0.0));
                }
            }

            const uint32 section = ProxyWordOf(images.hitProxySection, pixel);
            isNamed = isNamed && section <= PolyteTestShape::SectionCount &&
                      (section != 0) == (ProxyWordOf(images.hitProxy, pixel) != 0);
            if (section != 0 && section <= PolyteTestShape::SectionCount) {
                sections[side][section - 1].Add(Vec3d());
            }

            if (images.selection[pixel] != 0) {
                selected[side].Add(Vec3d());
            }
        }
    }

    const usize least = pixels / LeavesMinArea;
    check(isNamed, "scene PY every picked pixel names one of the two sections");
    for (uint32 object = 0; object < PolyteSceneObjects; ++object) {
        const AreaSum& left = depths[0][object];
        const AreaSum& right = depths[1][object];
        PrintAreas(run, object, "custom depth", left, right);
        check(AreAreasAlike(left, right, least) && math::Abs(left.Mean().x - right.Mean().x) <=
                                                       right.Mean().x * LeavesDepthTolerance,
              "scene PY the voxels write the custom depth and stencil of the leaves");
    }

    for (uint32 section = 0; section < PolyteTestShape::SectionCount; ++section) {
        PrintAreas(run, section, "picked section", sections[0][section], sections[1][section]);
        check(AreAreasAlike(sections[0][section], sections[1][section], least),
              "scene PY the voxels write the hit proxies of the leaves");
    }

    PrintAreas(run, 0, "selection", selected[0], selected[1]);
    check(AreAreasAlike(selected[0], selected[1], least),
          "scene PY the voxels write the selection of the leaves");
}

void CheckLeavesCards(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                      const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    const usize texels = meshes.cards.Size();
    check(texels != 0 && polyte.cards.Size() == texels, "scene PY both images have the same cards");
    constexpr uint32 Values = 3;
    static constexpr const char* Names[Values] = {"card depth", "card color", "card normal"};
    AreaSum sums[2][Values];
    for (uint32 side = 0; side < 2; ++side) {
        for (const RadiaCardTexelValue& texel : side == 0 ? polyte.cards : meshes.cards) {
            if (texel.valid) {
                sums[side][0].Add(Vec3d(texel.depth, 0.0, 0.0));
                sums[side][1].Add(texel.color);
                sums[side][2].Add(Vec3d(texel.normalX, texel.normalY, 0.0));
            }
        }
    }

    for (uint32 value = 0; value < Values; ++value) {
        const AreaSum& left = sums[0][value];
        const AreaSum& right = sums[1][value];
        PrintAreas(run, 0, Names[value], left, right);
        check(AreAreasAlike(left, right, texels / 4) &&
                  LargestValueDifference(left.Mean(), right.Mean()) <= LeavesValueTolerance,
              "scene PY the voxels write the cards of the leaves");
    }
}

} // namespace

void CheckPolyteSceneLeaves(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                            const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    const bool sized = HasSize(polyte, pixels) && HasSize(meshes, pixels);
    check(sized, "scene PY images have the view size");
    if (!sized) {
        return;
    }

    printf("    scene PY %s: %u voxel clusters\n", run.name, polyte.voxelClusters);
    check(polyte.voxelClusters != 0 && meshes.voxelClusters == 0,
          "scene PY only the Polyte image draws voxels");
    enum Part : uint8 {
        Normal,
        Material,
        BaseColor,
        Brightness,
        Velocity,
        PartCount
    };
    static constexpr const char* Names[PartCount] = {"normal", "material", "base color",
                                                     "brightness", "velocity"};
    // 물체는 화면의 절반마다 하나다. 앞의 번호는 0이 Polyte다.
    AreaSum sums[2][PolyteSceneObjects][PartCount];
    const usize width = static_cast<usize>(PolyteSceneSize.x);
    for (uint32 side = 0; side < 2; ++side) {
        const PolyteSceneImages& images = side == 0 ? polyte : meshes;
        for (usize pixel = 0; pixel < pixels; ++pixel) {
            if (!IsCovered(images, pixel)) {
                continue;
            }

            AreaSum(&object)[PartCount] = sums[side][pixel % width < width / 2 ? 0 : 1];
            object[Normal].Add(ValueOf(images, PolyteSceneValue::Normal, pixel));
            object[Material].Add(ValueOf(images, PolyteSceneValue::Material, pixel));
            object[BaseColor].Add(ValueOf(images, PolyteSceneValue::BaseColor, pixel));
            object[Brightness].Add(HalfColor(images.sceneColor, pixel));
            if (WritesVelocityAt(images, pixel)) {
                object[Velocity].Add(ValueOf(images, PolyteSceneValue::Velocity, pixel));
            }
        }
    }

    const bool lit = run.scene == PolyteSceneCase::Shadowed;
    const bool moves = run.scene == PolyteSceneCase::Moving;
    // 서 있는 그림의 머티리얼은 tangent 공간의 법선을 기울인다. voxel에는 tangent가 없어 아무
    // 축에나 기울이므로(Docs/Design/Polyte 10.7절) 법선의 평균을 견줄 수 없다. 기울이지 않은 법선은
    // 같은 잎을 그리는 다른 그림들이 견준다.
    const bool tilts = run.scene == PolyteSceneCase::Still;
    for (uint32 object = 0; object < PolyteSceneObjects; ++object) {
        const AreaSum(&left)[PartCount] = sums[0][object];
        const AreaSum(&right)[PartCount] = sums[1][object];
        for (uint32 part = 0; part < PartCount; ++part) {
            // 광원이 없는 그림의 장면 색은 화면 미분이라 삼각형이 다르면 견줄 수 없다.
            if ((part != Brightness || lit) && (part != Velocity || moves)) {
                PrintAreas(run, object, Names[part], left[part], right[part]);
            }
        }

        check(AreAreasAlike(left[Normal], right[Normal], pixels / LeavesMinArea),
              "scene PY the voxels cover the area of the leaves");
        static constexpr Part Averages[] = {Normal, Material, BaseColor};
        for (const Part part : Averages) {
            check((part == Normal && tilts) ||
                      LargestValueDifference(left[part].Mean(), right[part].Mean()) <=
                          LeavesValueTolerance,
                  "scene PY the voxels have the average values of the leaves");
        }

        const double brightness = right[Brightness].Mean().y;
        check(!lit || (brightness > 0.0 && math::Abs(left[Brightness].Mean().y - brightness) <=
                                               brightness * LeavesBrightnessTolerance),
              "scene PY the voxels are as bright as the leaves");
        // 서 있는 물체는 어느 쪽도 쓰지 않는다. 움직이는 물체는 모든 픽셀이 쓴다.
        const auto writesAll = [](const AreaSum(&values)[PartCount]) noexcept {
            return values[Velocity].count == values[Normal].count;
        };
        const auto writesNone = [](const AreaSum(&values)[PartCount]) noexcept {
            return values[Velocity].count == 0;
        };
        check((writesAll(left) && writesAll(right)) || (writesNone(left) && writesNone(right)),
              "scene PY the voxels write velocity where the leaves do");
        check(!moves || object != 0 || writesAll(left),
              "scene PY the moving leaves write velocity");
        const Vec3d expected = right[Velocity].Mean();
        const Vec3d difference = left[Velocity].Mean() - expected;
        const auto isClose = [](double error, double value) noexcept {
            return math::Abs(error) <=
                   LeavesVelocityFloor + math::Abs(value) * LeavesVelocityTolerance;
        };
        check(isClose(difference.x, expected.x) && isClose(difference.y, expected.y) &&
                  isClose(difference.z, expected.z),
              "scene PY the voxels move like the leaves");
    }

    if (run.scene == PolyteSceneCase::Editor) {
        CheckLeavesEditor(polyte, meshes, run, check);
    } else if (run.scene == PolyteSceneCase::Cards) {
        CheckLeavesCards(polyte, meshes, run, check);
    }
}

void CheckPolyteSceneBaked(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                           const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    if (!HasSize(polyte, pixels) || !HasSize(meshes, pixels)) {
        check(false, "scene PY images have the view size");
        return;
    }

    // 구마다의 표지다. 라이트맵이 볼륨보다 먼저이고, 한 점 그림자는 볼륨만 읽는 왼쪽 구에만 있다.
    uint32 expected[PolyteSceneObjects] = {};
    for (uint32 object = 0; object < PolyteSceneObjects; ++object) {
        const bool lightmap = PolyteSceneHasLightmap(run.scene, object);
        expected[object] = lightmap ? LightmapMark : VolumeLightmapMark;
        expected[object] |= !lightmap && object == 0 ? SingleSampleMark : 0u;
    }

    uint32 covered = 0;
    uint32 marked = 0;
    // 표지가 다른 픽셀과, 물체의 표지가 아닌 픽셀이다.
    uint32 different = 0;
    uint32 wrong = 0;
    ValueSum irradiance;
    const usize width = static_cast<usize>(PolyteSceneSize.x);
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        if (!IsCovered(polyte, pixel) || !IsCovered(meshes, pixel)) {
            continue;
        }

        ++covered;
        const uint32 marks = polyte.gbufferB[pixel * 4 + 3] & StaticLightingMarks;
        const bool isLeft = pixel % width < width / 2;
        different += marks != (meshes.gbufferB[pixel * 4 + 3] & StaticLightingMarks) ? 1u : 0u;
        wrong += marks != expected[isLeft ? 0 : 1] ? 1u : 0u;
        marked += (marks & SingleSampleMark) != 0 ? 1u : 0u;
        const double difference = math::Abs(ByteOf(polyte.gbufferC, pixel * 4 + 3) -
                                            ByteOf(meshes.gbufferC, pixel * 4 + 3));
        const bool outlier = difference > IndirectIrradianceRule.outlier;
        irradiance.total += outlier ? 0.0 : difference;
        irradiance.largest = math::Max(irradiance.largest, difference);
        irradiance.outliers += outlier ? 1u : 0u;
    }

    const double count = static_cast<double>(math::Max(covered, 1u));
    printf("    scene PY %s: %u pixels, %u with a single sample shadow, %u marks differ, %u "
           "wrong; irradiance mean %.5f, largest %.4f, outliers %u\n",
           run.name, covered, marked, different, wrong, irradiance.total / count,
           irradiance.largest, irradiance.outliers);
    check(covered > pixels / 8 && different == 0 && wrong == 0,
          "scene PY every baked pixel has the static lighting marks of its object");
    check(PolyteSceneHasLightmap(run.scene, 0) ? marked == 0
                                               : marked > pixels / 32 && marked < covered,
          "scene PY only the marked object reads the single sample shadow");
    check(irradiance.total / count <= IndirectIrradianceRule.mean &&
              irradiance.outliers <= count * IndirectIrradianceRule.outlierRatio,
          IndirectIrradianceRule.what);
}

void CheckPolyteSceneCapture(const PolyteSceneImages& polyte, const PolyteSceneImages& meshes,
                             const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    constexpr usize FaceTexels = usize{PolyteSceneCaptureSize} * PolyteSceneCaptureSize;
    constexpr usize Texels = FaceTexels * render::ReflectionCaptureFaceCount;
    // RGBA16F다. 알파는 표면이 있으면 1, 하늘이면 0이다.
    const auto isSized = [](const PolyteSceneImages& images) noexcept {
        return images.captureFaces.Size() == Texels * 4 * sizeof(uint16);
    };
    const auto isCovered = [](const PolyteSceneImages& images, usize texel) noexcept {
        return HalfOf(images.captureFaces, texel, 3) > 0.5;
    };
    check(isSized(polyte) && isSized(meshes), "scene PY the capture faces have the cube size");
    if (!isSized(polyte) || !isSized(meshes)) {
        return;
    }

    uint32 covered = 0;
    uint32 edges = 0;
    ValueSum sum;
    double brightness = 0.0;
    for (usize texel = 0; texel < Texels; ++texel) {
        const bool drawn = isCovered(meshes, texel);
        if (drawn != isCovered(polyte, texel)) {
            ++edges;
            continue;
        }

        if (!drawn) {
            continue;
        }

        ++covered;
        const Vec3d color = HalfColor(meshes.captureFaces, texel);
        brightness += color.y;
        const double difference =
            LargestValueDifference(HalfColor(polyte.captureFaces, texel), color);
        const bool outlier = difference > CaptureColorRule.outlier;
        sum.total += outlier ? 0.0 : difference;
        sum.largest = math::Max(sum.largest, difference);
        sum.outliers += outlier ? 1u : 0u;
    }

    const double count = static_cast<double>(math::Max(covered, 1u));
    printf("    scene PY %s: %u capture texels compared, %u edge texels, brightness %.4f; mean "
           "%.5f, largest %.4f, outliers %u\n",
           run.name, covered, edges, brightness / count, sum.total / count, sum.largest,
           sum.outliers);
    check(covered > FaceTexels / 16 && edges <= covered * MaxEdgeRatio,
          "scene PY the Polyte capture covers the texels of the mesh capture");
    check(brightness / count > CaptureColorRule.outlier, "scene PY the capture is lit");
    check(sum.total / count <= CaptureColorRule.mean &&
              sum.outliers <= count * CaptureColorRule.outlierRatio,
          CaptureColorRule.what);
}

void CheckPolyteSceneShadows(const PolyteSceneImages& shadowed, const PolyteSceneImages& unshadowed,
                             PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    if (!HasSize(shadowed, pixels) || !HasSize(unshadowed, pixels)) {
        check(false, "scene PY images have the view size");
        return;
    }

    uint32 covered = 0;
    uint32 darker = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        if (!IsCovered(shadowed, pixel) || !IsCovered(unshadowed, pixel)) {
            continue;
        }

        ++covered;
        const Vec3d lost =
            HalfColor(unshadowed.sceneColor, pixel) - HalfColor(shadowed.sceneColor, pixel);
        darker += lost.y > ShadowedColorRule.outlier ? 1u : 0u;
    }

    printf("    scene PY with shadows: %u of %u pixels are darker than without shadows\n", darker,
           covered);
    check(covered != 0 && darker >= covered * MinShadowRatio,
          "scene PY the shadows cover a visible part of the image");
}

void CheckPolyteSceneDisplacement(const PolyteSceneImages& flat, const PolyteSceneImages& meshes,
                                  PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    if (!HasSize(flat, pixels) || !HasSize(meshes, pixels)) {
        check(false, "scene PY images have the view size");
        return;
    }

    const double allowed = ValueRules[static_cast<uint32>(PolyteSceneValue::Normal)].outlier;
    uint32 covered = 0;
    uint32 different = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        if (!IsCovered(flat, pixel) || !IsCovered(meshes, pixel)) {
            continue;
        }

        ++covered;
        const double difference =
            LargestValueDifference(ValueOf(flat, PolyteSceneValue::Normal, pixel),
                                   ValueOf(meshes, PolyteSceneValue::Normal, pixel));
        different += difference > allowed ? 1u : 0u;
    }

    printf("    scene PY displaced: %u of %u pixels differ without tessellation\n", different,
           covered);
    check(covered != 0 && different >= covered * MinDisplacedRatio,
          "scene PY the displacement changes a visible part of the image");
}

void CheckPolyteSceneRefit(const PolyteSceneImages& cut, const PolyteSceneImages& reference,
                           const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    if (!HasSize(cut, pixels) || !HasSize(reference, pixels)) {
        check(false, "scene PY images have the view size");
        return;
    }

    uint32 covered = 0;
    uint32 lost = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const bool shown = IsCovered(reference, pixel);
        covered += shown ? 1u : 0u;
        lost += shown && !IsCovered(cut, pixel) ? 1u : 0u;
    }

    printf("    scene PY after a cut: %u triangles wanted, room for %u; %u of %u pixels lost\n",
           reference.microTriangles, run.cutMicroTriangles, lost, covered);
    // 앞의 프레임이 센 것이 있으면 CPU가 배율을 낮춰, 다시 나누는 길을 지나지 않는다.
    check(cut.patches == 0, "scene PY nothing was split before the camera moved at once");
    check(covered != 0 && lost <= covered * MaxRefitLostRatio,
          "scene PY a full displacement list is split again without losing surfaces");
}

void CountPolyteScenePatchSizes(const uint32 (&sizes)[4], PolyteSceneImages& images) noexcept {
    images.sizedPatches = 0;
    images.fewestTriangles = 0;
    images.mostTriangles = 0;
    // 가장 큰 factor가 n인 patch는 작은 삼각형이 n개부터 n²개까지다(나머지 두 변이 1일 때와 n일
    // 때).
    uint64 fewest = 1;
    for (uint32 size = 0; size < 4; ++size) {
        const uint64 most = uint64{1} << size;
        images.sizedPatches += sizes[size];
        images.fewestTriangles += sizes[size] * fewest;
        images.mostTriangles += sizes[size] * most * most;
        fewest = most + 1;
    }
}

void CheckPolyteSceneDicingStatistics(const PolyteSceneImages& counted,
                                      const PolyteSceneImages& reference,
                                      PolyteSceneCheck check) noexcept {
    const auto same = [](const Array<uint8>& left, const Array<uint8>& right) noexcept {
        return !left.IsEmpty() && left.Size() == right.Size() &&
               memcmp(left.Data(), right.Data(), left.Size()) == 0;
    };
    check(same(counted.gbufferA, reference.gbufferA) &&
              same(counted.gbufferB, reference.gbufferB) &&
              same(counted.sceneColor, reference.sceneColor),
          "scene PY counting hidden triangles does not change the image");
    printf("    scene PY displaced triangles: %u seen, %u hidden, %u without a pixel\n",
           counted.dicedTriangles, counted.hiddenMicroTriangles, counted.emptyMicroTriangles);
    check(reference.dicedTriangles == 0 && counted.dicedTriangles != 0 &&
              counted.dicedTriangles <= counted.microTriangles,
          "scene PY counts the displaced triangles of the first pass only when asked");
    check(counted.sizedPatches != 0 && counted.sizedPatches <= counted.patches &&
              counted.dicedTriangles >= counted.fewestTriangles &&
              counted.dicedTriangles <= counted.mostTriangles,
          "scene PY the sizes of the displaced patches match their triangles");
    // 구의 뒤쪽은 앞쪽에 가려지고, 위쪽은 보인다.
    check(counted.hiddenMicroTriangles != 0 &&
              uint64{counted.hiddenMicroTriangles} + counted.emptyMicroTriangles <
                  counted.dicedTriangles,
          "scene PY finds both hidden and visible displaced triangles");
}

void CheckPolyteSceneFadedDisplacement(const PolyteSceneImages& faded,
                                       const PolyteSceneImages& flat,
                                       const PolyteSceneImages& displaced,
                                       const PolyteSceneRun& run, PolyteSceneCheck check) noexcept {
    CheckPolyteScene(faded, flat, run, check);
    printf("    scene PY faded displacement: %u patches, %u without tessellation, %u displaced; "
           "shadow lists %u, %u, %u\n",
           faded.patches, flat.patches, displaced.patches, faded.shadowPatches, flat.shadowPatches,
           displaced.shadowPatches);
    // 오른쪽 구는 WPO를 함께 써서 변위가 없어도 나누는 길로 그린다.
    check(faded.patches != 0 && faded.patches < displaced.patches,
          "scene PY surfaces whose displacement faded out are not split");
    check(flat.patches != 0 && flat.patches < displaced.patches,
          "scene PY surfaces are not split without tessellation");
    if (run.scene == PolyteSceneCase::Shadowed) {
        check(faded.shadowPatches < displaced.shadowPatches,
              "scene PY shadows of surfaces whose displacement faded out are not split");
        check(flat.shadowPatches < displaced.shadowPatches,
              "scene PY shadows are not split without tessellation");
    }
}

double PolyteSceneOffsetDistance(PolyteSceneOffsets offsets, uint32 object) noexcept {
    // 카메라에서 두 구까지는 350 cm쯤이다.
    constexpr double Stops = 200.0;
    constexpr double Keeps = 600.0;
    if (object >= PolyteSceneObjects) {
        return 0.0;
    }

    switch (offsets) {
    case PolyteSceneOffsets::Mixed:
        return object == 0 ? Stops : Keeps;
    case PolyteSceneOffsets::Stopped:
    case PolyteSceneOffsets::Always:
        return object == 0 ? Stops : 0.0;
    case PolyteSceneOffsets::None:
    case PolyteSceneOffsets::Moving:
        break;
    }

    return 0.0;
}

bool PolyteSceneEvaluatesOffset(PolyteSceneOffsets offsets, uint32 object) noexcept {
    return (offsets != PolyteSceneOffsets::Stopped && offsets != PolyteSceneOffsets::Always) ||
           object != 1;
}

void CheckPolyteSceneOffsets(const PolyteSceneImages& moving, const PolyteSceneImages& mixed,
                             const PolyteSceneImages& stopped, const PolyteSceneRun& run,
                             PolyteSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    if (!HasSize(moving, pixels) || !HasSize(stopped, pixels)) {
        check(false, "scene PY images have the view size");
        return;
    }

    // 그림자를 받는 바닥은 화면을 다 덮으므로, 구가 옮겨진 것은 법선으로만 보인다.
    const bool hasFloor = run.scene == PolyteSceneCase::Shadowed;
    const double normalDifference =
        ValueRules[static_cast<uint32>(PolyteSceneValue::Normal)].outlier;
    uint32 different = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const bool moved =
            hasFloor ? LargestValueDifference(ValueOf(moving, PolyteSceneValue::Normal, pixel),
                                              ValueOf(stopped, PolyteSceneValue::Normal, pixel)) >
                           normalDifference
                     : IsCovered(moving, pixel) != IsCovered(stopped, pixel);
        different += moved ? 1u : 0u;
    }

    printf("    scene PY offsets: %u material clusters moving, %u mixed, %u stopped; %u pixels "
           "moved; %u, %u, %u software clusters\n",
           moving.materialClusters, mixed.materialClusters, stopped.materialClusters, different,
           moving.softwareClusters, mixed.softwareClusters, stopped.softwareClusters);
    check(different > pixels / 100, "scene PY the world position offset moves the surfaces");
    check(stopped.materialClusters == 0,
          "scene PY surfaces whose offset stopped are drawn without their material");
    // 머티리얼에 최대 변위가 없어, 흔들리는 구의 cluster는 모두 하드웨어로 간다.
    check(stopped.softwareClusters > mixed.softwareClusters &&
              mixed.softwareClusters > moving.softwareClusters,
          "scene PY surfaces whose offset stopped can use the software raster");
    check(mixed.materialClusters != 0 && mixed.materialClusters < moving.materialClusters,
          "scene PY only the surfaces whose offset stopped leave the material raster");
}

void FadePolyteSceneDisplacement(const PolyteSceneRun& run, bool displacesOnly,
                                 render::RenderMaterialDisplacement& displacement) noexcept {
    if (displacesOnly && run.fadeDepth > 0.0f) {
        // 수평 화각이 90도라, 거리 1 cm에 있는 1 cm가 화면 너비의 절반이다.
        const float pixels = 0.5f * static_cast<float>(PolyteSceneSize.x);
        displacement.fadeEndSizePixels =
            static_cast<float>(PolyteTestShape::DisplacementReach) * pixels / run.fadeDepth;
        displacement.fadeStartSizePixels = 1.5f * displacement.fadeEndSizePixels;
        return;
    }

    // 변위의 길이가 이 픽셀 수보다 길 때만 밀므로 어디서도 밀지 않는다.
    constexpr float FadedSizePixels = 1.0e7f;
    displacement.center = 0.0f;
    displacement.fadeStartSizePixels = 2.0f * FadedSizePixels;
    displacement.fadeEndSizePixels = FadedSizePixels;
}

void CheckPolyteSceneFadeBoundary(const PolyteSceneImages& partial,
                                  const PolyteSceneImages& reference, const PolyteSceneRun& run,
                                  PolyteSceneCheck check) noexcept {
    const uint32 gaps = CountNarrowGaps(partial);
    const uint32 expected = CountNarrowGaps(reference);
    printf("    scene PY fade boundary at %.0f cm: %u patches (%u without a fade), %u narrow gaps "
           "(%u without a fade)\n",
           static_cast<double>(run.fadeDepth), partial.patches, reference.patches, gaps, expected);
    check(gaps <= expected + MaxBoundaryGaps,
          "scene PY split and unsplit displaced clusters meet without a gap");
}

} // namespace sandbox
