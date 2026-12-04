#include "MaterialSceneSelfTest.h"

#include "CookedSelfTestShaders.h"
#include "SandboxGame.h"
#include "SelfTestEnvironment.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Collision/CollisionSettings.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <HostConfig/HostSettings.h>
#include <Material/Material.generated.h>
#include <Material/EngineMaterialIds.h>
#include <Material/Material.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <RenderBase/BuiltinResources.h>
#include <RenderBase/CookedTexture.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Task/WorkerScheduler.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Textures/PlatformTextureSource.h>
#include <stdio.h>
#include <string.h>

// 렌더러 RS0b3 self-test 4부다(Docs/Design/Renderer 23.5절 RS0b3c). 시험 콘텐츠 쿠킹의 머티리얼
// 8종을 엔진 에셋 런타임으로 읽어 렌더 lane 없이 그리고 CPU 참조와
// 대조한다(MaterialSceneSelfTest.h).
namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s material scene: %s\n", backendName, what);
    }
}

// 시험 머티리얼이다(Programs/Sandbox/TestContent/Sources/Materials — 23.5절 self-test 4부 목록).
enum class TestMaterial : uint8 {
    UnlitConstant,
    UnlitTexture,
    Masked,
    TwoSided,
    Wpo,
    Pdo,
    SharedSampler,
    SharedSamplerClamp,
    Count
};

constexpr uint32 TestMaterialCount = static_cast<uint32>(TestMaterial::Count);
constexpr const char* MaterialPaths[TestMaterialCount] = {
    "/Game/Materials/M_UnlitConstant", "/Game/Materials/M_UnlitTexture",
    "/Game/Materials/M_Masked",        "/Game/Materials/M_TwoSided",
    "/Game/Materials/M_Wpo",           "/Game/Materials/M_Pdo",
    "/Game/Materials/M_SharedSampler", "/Game/Materials/M_SharedSamplerClamp"};

// 원본(.rmaterial)의 상수 emissive다(선형). 텍스처 머티리얼은 쓰지 않는다.
constexpr float ConstantEmissive[TestMaterialCount][3] = {
    {0.25f, 0.5f, 0.75f}, {0.0f, 0.0f, 0.0f}, {0.9f, 0.3f, 0.1f}, {0.2f, 0.8f, 0.2f},
    {0.8f, 0.8f, 0.2f},   {0.5f, 0.2f, 0.8f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};

// M_Wpo의 world position offset(cm)이다.
constexpr double WpoOffsetZ = 20.0;
// M_Masked의 clip 값(UE 기본 OpacityMaskClipValue 0.3333)이다.
constexpr double MaskClip = 0.3333;
// 시험 텍스처(16 × 16 사분면 — Checker.png·AlphaMask.png)의 한 변 texel 수다.
constexpr double TestTextureTexels = 16.0;
// 사분면 색(왼쪽 위·오른쪽 위·왼쪽 아래·오른쪽 아래 — Checker.png, sRGB 0·255라 선형 값도
// 같다)이다.
constexpr float CheckerQuadrants[4][3] = {
    {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}};
// 교체 텍스처(CheckerAlt.png — 둘째 장면이 M_UnlitTexture에 바꿔 끼운다)의 사분면 색이다.
constexpr float CheckerAltQuadrants[4][3] = {
    {0.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
// 공유 샘플러 머티리얼의 UV 타일링(TextureCoordinate uTiling·vTiling)이다.
constexpr double SharedSamplerTiling = 2.0;
// 사분면 마스크 값(AlphaMask.png byte / 255 — 선형)이다.
constexpr double MaskQuadrants[4] = {40.0 / 255.0, 100.0 / 255.0, 170.0 / 255.0, 230.0 / 255.0};
// 장면 색 대조 허용 오차(선형 채널 — RGBA16Float와 래스터 보간 여유)다.
constexpr float ColorTolerance = 0.01f;
// 엔진 기본 머티리얼(M_DefaultSurface)의 격자다: 칸 parity(floor(x/100)+floor(y/100)+floor(z/100))
// 짝수 0.2, 홀수 0.5(선형 emissive — Engine/SourceArt/Materials/M_DefaultSurface.rmaterial).
constexpr double DefaultGridCell = 100.0;
constexpr float DefaultGridColors[2] = {0.2f, 0.5f};
// 격자선에서 이 거리(cm — 300~550 cm 앞에서 한두 픽셀) 안은 경계로 본다.
constexpr double DefaultGridMargin = 4.0;
// 장면 크기(정사각 — 원근 90°)다.
constexpr int32 SceneSize = 256;
// 카메라 위치다(원점 근처 — 큰 월드 정밀도는 1부가 본다).
constexpr double CameraX = 100.0;
// 시험 프레임 번호의 시작이다.
constexpr uint64 FirstFrame = 1;
constexpr uint32 NoHit = 0xFFFF'FFFFu;
constexpr usize MaxPathBytes = 4096;

enum class Shape : uint8 {
    Cube,
    Plane
};

// 장면 D 인스턴스다. material이 Count면 section 머티리얼이 없다(엔진 기본 머티리얼로 그린다 —
// Renderer 23.6절 RS0b5).
struct SceneInstance {
    Shape shape = Shape::Cube;
    TestMaterial material = TestMaterial::UnlitConstant;
    Mat4d localToWorld;
};

Mat4d Place(const Vec3d& scale, const Rotator<double>& rotation, const Vec3d& offset) noexcept {
    return Mat4d::Scale(scale) * MakeRotation(rotation.ToQuaternion()) *
           Mat4d::Translation(Vec3d(CameraX, 0.0, 0.0) + offset);
}

// 장면 D다(카메라 +X를 본다, 300 cm 앞 3 × 3 격자 — plane 한 변이 40 픽셀 남짓이라 타일링한
// 사분면도 경계를 빼고 대조할 픽셀이 남는다). Rotator(90, 0, 0) Plane은 앞면이 카메라를,
// Rotator(-90, 0, 0)은 뒷면이 카메라를 본다.
constexpr double Distance = 300.0;
constexpr double Column = 160.0;
constexpr double Row = 120.0;
const SceneInstance SceneD[] = {
    {Shape::Cube, TestMaterial::UnlitConstant,
     Place(Vec3d(0.8, 0.8, 0.8), Rotator<double>(), Vec3d(Distance, -Column, Row))},
    {Shape::Plane, TestMaterial::UnlitTexture,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, 0.0, Row))},
    {Shape::Plane, TestMaterial::Masked,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, Column, Row))},
    {Shape::Plane, TestMaterial::TwoSided,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(-90.0, 0.0, 0.0), Vec3d(Distance, -Column, 0.0))},
    // 단면 머티리얼의 뒷면 — 그려지지 않아야 한다.
    {Shape::Plane, TestMaterial::UnlitConstant,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(-90.0, 0.0, 0.0), Vec3d(Distance, 0.0, 0.0))},
    {Shape::Plane, TestMaterial::SharedSampler,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, Column, 0.0))},
    {Shape::Cube, TestMaterial::Wpo,
     Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(), Vec3d(Distance, -Column, -Row - WpoOffsetZ))},
    {Shape::Cube, TestMaterial::Pdo,
     Place(Vec3d(0.6, 0.6, 0.6), Rotator<double>(), Vec3d(Distance, 0.0, -Row))},
    {Shape::Plane, TestMaterial::SharedSamplerClamp,
     Place(Vec3d(0.9, 0.9, 0.9), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, Column, -Row))},
    // 머티리얼 없는 벽(엔진 기본 머티리얼 — 시야 전체 뒤, world x = 650 cm라 x 격자선을 피한다).
    {Shape::Plane, TestMaterial::Count,
     Place(Vec3d(12.0, 12.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(550.0, 0.0, 0.0))}};
constexpr uint32 SceneDCount = sizeof(SceneD) / sizeof(SceneD[0]);

// 장면 B(둘째 장면 — 같은 그래프에 기록)다: 텍스처 머티리얼 plane 하나. 둘째 프레임에서 이 장면의
// packet이 M_UnlitTexture의 텍스처를 바꾼다.
const SceneInstance SceneB[] = {
    {Shape::Plane, TestMaterial::UnlitTexture,
     Place(Vec3d(1.0, 1.0, 1.0), Rotator<double>(90.0, 0.0, 0.0), Vec3d(Distance, 0.0, 0.0))}};

// ---------------------------------------------------------------------------------------------
// CPU 참조
// ---------------------------------------------------------------------------------------------

// 맞은 곳이다(t, UV, 인스턴스).
struct Hit {
    double t = 1e300;
    double u = 0.0;
    double v = 0.0;
    uint32 instance = NoHit;
};

// 내장 메시의 앞면 부호다(Plane 첫 삼각형의 기하 법선이 +Z면 1 — 앞면은 +Z 쪽에서 보인다).
double FrontSign() noexcept {
    const render::BuiltinMeshData plane = render::GetBuiltinMeshData(render::BuiltinMesh::Plane);
    const float* a = plane.vertices[plane.indices[0]].position;
    const float* b = plane.vertices[plane.indices[1]].position;
    const float* c = plane.vertices[plane.indices[2]].position;
    const double z = (static_cast<double>(b[0]) - a[0]) * (static_cast<double>(c[1]) - a[1]) -
                     (static_cast<double>(b[1]) - a[1]) * (static_cast<double>(c[0]) - a[0]);
    return z > 0.0 ? 1.0 : -1.0;
}

Vec3d PositionOf(const render::BuiltinVertex& vertex) noexcept {
    return Vec3d(vertex.position[0], vertex.position[1], vertex.position[2]);
}

// local 광선과 메시 삼각형의 가장 가까운 교차다(Möller–Trumbore). twoSided가 아니면 앞면만 본다.
bool IntersectMesh(Shape shape, const Vec3d& origin, const Vec3d& direction, bool twoSided,
                   double frontSign, double& bestT, double& u, double& v) noexcept {
    const render::BuiltinMeshData data = render::GetBuiltinMeshData(
        shape == Shape::Cube ? render::BuiltinMesh::Cube : render::BuiltinMesh::Plane);
    bool found = false;
    for (usize index = 0; index + 2 < data.indices.Size(); index += 3) {
        const render::BuiltinVertex& a = data.vertices[data.indices[index]];
        const render::BuiltinVertex& b = data.vertices[data.indices[index + 1]];
        const render::BuiltinVertex& c = data.vertices[data.indices[index + 2]];
        const Vec3d pa = PositionOf(a);
        const Vec3d e1 = PositionOf(b) - pa;
        const Vec3d e2 = PositionOf(c) - pa;
        const Vec3d normal = Cross(e1, e2) * frontSign;
        if (!twoSided && Dot(normal, direction) >= 0.0) {
            continue;
        }

        const Vec3d p = Cross(direction, e2);
        const double det = Dot(e1, p);
        if (math::Abs(det) < 1e-12) {
            continue;
        }

        const double inverse = 1.0 / det;
        const Vec3d s = origin - pa;
        const double bu = Dot(s, p) * inverse;
        if (bu < 0.0 || bu > 1.0) {
            continue;
        }

        const Vec3d q = Cross(s, e1);
        const double bv = Dot(direction, q) * inverse;
        if (bv < 0.0 || bu + bv > 1.0) {
            continue;
        }

        const double t = Dot(e2, q) * inverse;
        if (t > 0.0 && t < bestT) {
            bestT = t;
            const double w = 1.0 - bu - bv;
            u = w * a.texCoord[0] + bu * b.texCoord[0] + bv * c.texCoord[0];
            v = w * a.texCoord[1] + bu * b.texCoord[1] + bv * c.texCoord[1];
            found = true;
        }
    }

    return found;
}

uint32 QuadrantOf(double u, double v) noexcept {
    const double fu = u - math::Floor(u);
    const double fv = v - math::Floor(v);
    return (fu < 0.5 ? 0u : 1u) + (fv < 0.5 ? 0u : 2u);
}

// 공유 샘플러 머티리얼이 표본하는 UV다(타일링 뒤 wrap은 그대로 — QuadrantOf가 반복한다, clamp는
// [0, 1]로 자른다 — 가장자리 texel 연장).
void SampledUv(TestMaterial material, double& u, double& v) noexcept {
    if (material != TestMaterial::SharedSampler && material != TestMaterial::SharedSamplerClamp) {
        return;
    }

    u *= SharedSamplerTiling;
    v *= SharedSamplerTiling;
    if (material == TestMaterial::SharedSamplerClamp) {
        u = math::Clamp(u, 0.0, 1.0 - 1e-9);
        v = math::Clamp(v, 0.0, 1.0 - 1e-9);
    }
}

// UV가 사분면 경계·텍스처 가장자리(wrap 이웃)에서 한 texel 안인가(필터·래스터 차이로 대조하지
// 않는다). clamp는 가장자리에서 이웃이 바뀌지 않아 사분면 경계만 본다.
bool NearTexelEdge(double u, double v, bool clamp) noexcept {
    const double coordinates[2] = {(u - math::Floor(u)) * TestTextureTexels,
                                   (v - math::Floor(v)) * TestTextureTexels};
    for (const double coordinate : coordinates) {
        const double half = TestTextureTexels / 2.0;
        if (math::Abs(coordinate - half) < 1.0) {
            return true;
        }

        if (!clamp && (coordinate < 1.0 || coordinate > TestTextureTexels - 1.0)) {
            return true;
        }
    }

    return false;
}

bool IsTwoSided(TestMaterial material) noexcept {
    return material == TestMaterial::TwoSided;
}

bool IsTextured(TestMaterial material) noexcept {
    return material == TestMaterial::UnlitTexture || material == TestMaterial::SharedSampler ||
           material == TestMaterial::SharedSamplerClamp;
}

// 픽셀 하나의 CPU 참조다: 맞은 인스턴스·UV와 기대 색. id는 경계 판정용(인스턴스 × 4 + 사분면).
struct PixelReference {
    uint32 id = NoHit;
    float color[3] = {};
    bool nearEdge = false;
    // 맞은 점의 view z와 카메라 거리(cm)다(PDO 깊이 확인).
    double viewZ = 0.0;
    double cameraDistance = 0.0;
};

// unlitTexture는 M_UnlitTexture가 묶은 텍스처의 사분면 색이다(교체 전 체커, 교체 뒤 CheckerAlt).
void ReferenceScene(const render::RenderView& view, Span<const SceneInstance> instances,
                    const float (&unlitTexture)[4][3], Array<PixelReference>& out) noexcept {
    const double frontSign = FrontSign();
    const Mat4d toCameraRelative = Mat4d::Translation(-view.cameraLocation);
    const int32 width = view.bufferSize.x;
    for (int32 y = 0; y < view.bufferSize.y; ++y) {
        for (int32 x = 0; x < width; ++x) {
            PixelReference& pixel = out[static_cast<usize>(y) * width + x];
            pixel = PixelReference{};
            const double ndcX = (x + 0.5) / view.renderSize.x * 2.0 - 1.0;
            const double ndcY = 1.0 - (y + 0.5) / view.renderSize.y * 2.0;
            const Vec4d nearClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 1.0, 1.0));
            const Vec4d midClip = view.clipToView.TransformVector4(Vec4d(ndcX, ndcY, 0.5, 1.0));
            const Vec3d nearView(nearClip.x / nearClip.w, nearClip.y / nearClip.w,
                                 nearClip.z / nearClip.w);
            const Vec3d midView(midClip.x / midClip.w, midClip.y / midClip.w,
                                midClip.z / midClip.w);
            const Vec3d origin = view.viewToTranslatedWorld.TransformPoint(nearView);
            const Vec3d direction = view.viewToTranslatedWorld.TransformVector(midView - nearView);
            Hit best;
            for (usize index = 0; index < instances.Size(); ++index) {
                const SceneInstance& instance = instances[index];
                Mat4d world = instance.localToWorld;
                if (instance.material == TestMaterial::Wpo) {
                    world = world * Mat4d::Translation(Vec3d(0.0, 0.0, WpoOffsetZ));
                }

                const Mat4d inverse = (world * toCameraRelative).TryInverse().Value();
                double t = best.t;
                double u = 0.0;
                double v = 0.0;
                if (!IntersectMesh(instance.shape, inverse.TransformPoint(origin),
                                   inverse.TransformVector(direction),
                                   IsTwoSided(instance.material), frontSign, t, u, v)) {
                    continue;
                }

                if (instance.material == TestMaterial::Masked &&
                    MaskQuadrants[QuadrantOf(u, v)] < MaskClip) {
                    continue;
                }

                best = Hit{t, u, v, static_cast<uint32>(index)};
            }

            if (best.instance == NoHit) {
                continue;
            }

            const SceneInstance& instance = instances[best.instance];
            const Vec3d hitPoint = origin + direction * best.t;
            pixel.viewZ = view.translatedWorldToView.TransformPoint(hitPoint).z;
            pixel.cameraDistance = hitPoint.Length();
            if (instance.material == TestMaterial::Count) {
                // 엔진 기본 머티리얼: 월드 위치 격자 parity다(id = 인스턴스 × 4 + parity).
                const Vec3d world = hitPoint + view.cameraLocation;
                const double cells[3] = {math::Floor(world.x / DefaultGridCell),
                                         math::Floor(world.y / DefaultGridCell),
                                         math::Floor(world.z / DefaultGridCell)};
                const int64 sum = static_cast<int64>(cells[0] + cells[1] + cells[2]);
                const uint32 parity = static_cast<uint32>(sum & 1);
                pixel.id = best.instance * 4 + parity;
                const double coordinates[3] = {world.x, world.y, world.z};
                for (const double coordinate : coordinates) {
                    const double offset =
                        coordinate - math::Floor(coordinate / DefaultGridCell) * DefaultGridCell;
                    pixel.nearEdge = pixel.nearEdge || offset < DefaultGridMargin ||
                                     offset > DefaultGridCell - DefaultGridMargin;
                }

                for (int channel = 0; channel < 3; ++channel) {
                    pixel.color[channel] = DefaultGridColors[parity];
                }

                continue;
            }

            double u = best.u;
            double v = best.v;
            SampledUv(instance.material, u, v);
            const uint32 quadrant = QuadrantOf(u, v);
            const bool textured = IsTextured(instance.material);
            const bool masked = instance.material == TestMaterial::Masked;
            pixel.id = best.instance * 4 + (textured || masked ? quadrant : 0);
            pixel.nearEdge =
                (textured || masked) &&
                NearTexelEdge(u, v, instance.material == TestMaterial::SharedSamplerClamp);
            const float* color =
                !textured ? ConstantEmissive[static_cast<uint32>(instance.material)]
                : instance.material == TestMaterial::UnlitTexture ? unlitTexture[quadrant]
                                                                  : CheckerQuadrants[quadrant];
            for (int channel = 0; channel < 3; ++channel) {
                pixel.color[channel] = color[channel];
            }
        }
    }
}

// 대조 id 수다(인스턴스 × 사분면, 배경 NoHit은 마지막 칸).
constexpr usize CompareIds = SceneDCount * 4 + 1;

usize CompareIdOf(uint32 id) noexcept {
    return id < CompareIds ? id : CompareIds - 1;
}

// 대조 결과다. 경계 픽셀(이웃 id가 다르거나 텍스처 경계 근처)은 따로 센다: 한 픽셀 밀린 래스터는
// 안쪽 대조를 지나도 경계 어긋남 비율을 올린다.
struct ColorComparison {
    uint32 mismatches = 0;
    uint32 compared = 0;
    uint32 background = 0;
    uint32 boundary = 0;
    uint32 boundaryMismatches = 0;
    uint32 perIdCompared[CompareIds] = {};
};

bool SameColor(Span<const uint16> halves, usize pixel, const float (&expected)[3],
               float (&actual)[3]) noexcept {
    bool same = true;
    for (int channel = 0; channel < 3; ++channel) {
        actual[channel] = Float16{halves[pixel * 4 + channel]}.ToFloat();
        same = same && math::Abs(actual[channel] - expected[channel]) <= ColorTolerance;
    }

    return same;
}

// 경계(이웃 8 픽셀의 id가 다름)와 텍스처 경계 근처를 빼고 장면 색을 대조한다.
ColorComparison CompareColors(const char* label, const render::RenderView& view,
                              Span<const uint16> halves,
                              Span<const PixelReference> reference) noexcept {
    const int32 width = view.bufferSize.x;
    ColorComparison result;
    uint32 firstId = NoHit;
    uint32 firstIdCount = 0;
    // id마다 어긋난 수다.
    uint32 perId[CompareIds] = {};
    int32 minX = width;
    int32 maxX = -1;
    int32 minY = view.bufferSize.y;
    int32 maxY = -1;
    for (int32 y = 1; y + 1 < view.bufferSize.y; ++y) {
        for (int32 x = 1; x + 1 < width; ++x) {
            const usize pixel = static_cast<usize>(y) * width + x;
            const PixelReference& expected = reference[pixel];
            bool boundary = expected.nearEdge;
            for (int32 dy = -1; dy <= 1 && !boundary; ++dy) {
                for (int32 dx = -1; dx <= 1 && !boundary; ++dx) {
                    boundary =
                        reference[static_cast<usize>(y + dy) * width + x + dx].id != expected.id;
                }
            }

            float actual[3];
            const bool same = SameColor(halves, pixel, expected.color, actual);
            if (boundary) {
                ++result.boundary;
                result.boundaryMismatches += same ? 0u : 1u;
                continue;
            }

            ++result.compared;
            ++result.perIdCompared[CompareIdOf(expected.id)];
            result.background += expected.id == NoHit ? 1u : 0u;
            if (!same) {
                if (result.mismatches < 4) {
                    printf(
                        "    %s (%d, %d) id %u: (%.4f, %.4f, %.4f) expected (%.4f, %.4f, %.4f)\n",
                        label, x, y, expected.id, actual[0], actual[1], actual[2],
                        expected.color[0], expected.color[1], expected.color[2]);
                }

                ++result.mismatches;
                ++perId[CompareIdOf(expected.id)];
                // 어긋난 픽셀의 범위(인스턴스·사분면 id마다 첫 id만)다 — 진단.
                if (firstId == NoHit || firstId == expected.id) {
                    firstId = expected.id;
                    minX = x < minX ? x : minX;
                    maxX = x > maxX ? x : maxX;
                    minY = y < minY ? y : minY;
                    maxY = y > maxY ? y : maxY;
                    ++firstIdCount;
                }
            }
        }
    }

    if (result.mismatches != 0) {
        printf("    %s: id %u has %u mismatches in x %d-%d, y %d-%d\n", label, firstId,
               firstIdCount, minX, maxX, minY, maxY);
        for (usize id = 0; id < CompareIds; ++id) {
            if (perId[id] != 0) {
                printf("    %s: id %u mismatches %u\n", label, static_cast<uint32>(id), perId[id]);
            }
        }
    }

    return result;
}

// ---------------------------------------------------------------------------------------------
// GPU 자원
// ---------------------------------------------------------------------------------------------

// 장치 자원을 잇지 못한 예약 handle을 표에서 뺀다(실패 경로 — 장치 자원이 없어 바로 뺀다).
void AbandonHandle(render::RenderHandleTable& handles, render::RenderHandle handle) noexcept {
    if (handles.BeginRetire(handle)) {
        (void)handles.Remove(handle);
    }
}

Result<render::RenderHandle> MakeBuffer(graphics::Device& device,
                                        render::RenderHandleTable& handles,
                                        graphics::BufferUsage usage,
                                        Span<const uint8> bytes) noexcept {
    graphics::BufferDesc desc;
    desc.size = bytes.Size();
    desc.usage = usage;
    auto buffer = device.CreateBuffer(desc, bytes);
    if (!buffer) {
        return Result<render::RenderHandle>::Failure(buffer.Error());
    }

    auto handle = handles.Reserve(render::RenderResourceKind::Buffer);
    if (!handle || !handles.BindBuffer(handle.Value(), buffer.Value())) {
        device.Retire(buffer.Value());
        if (handle) {
            AbandonHandle(handles, handle.Value());
        }

        return Result<render::RenderHandle>::Failure(ErrorCode::DependencyFailed);
    }

    return handle;
}

int8 SnormByte(double value) noexcept {
    const double clamped = value < -1.0 ? -1.0 : (value > 1.0 ? 1.0 : value);
    return static_cast<int8>(math::Round(clamped * 127.0));
}

// 머티리얼 pass용 메시다(21.5절 location 표): 위치·UV는 내장 정점 버퍼(stride 36, offset 0·12),
// tangent·법선은 따로 만든 Byte4Snorm 버퍼(면 법선, tangent는 면 위 한 축 — w = 1), 색은 없다(공용
// 기본 stream 흰색).
struct MaterialMesh {
    render::RenderHandle vertices;
    render::RenderHandle basis;
    render::RenderHandle indices;
    uint32 vertexCount = 0;
    uint32 indexCount = 0;
    render::RenderVertexStreamDesc streams[4];
    render::RenderMeshSection section;
};

Result<void> MakeMaterialMesh(graphics::Device& device, render::RenderHandleTable& handles,
                              Allocator& allocator, render::BuiltinMesh shape,
                              MaterialMesh& out) noexcept {
    const render::BuiltinMeshData data = render::GetBuiltinMeshData(shape);
    // 정점마다 tangent(4 byte) 다음 법선(4 byte)이다. 면 법선은 그 정점을 쓰는 첫 삼각형에서
    // 얻는다.
    Array<uint8> basis(allocator);
    if (!basis.TryResize(data.vertices.Size() * 8)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const double frontSign = FrontSign();
    for (usize index = 0; index + 2 < data.indices.Size(); index += 3) {
        const Vec3d a = PositionOf(data.vertices[data.indices[index]]);
        const Vec3d e1 = PositionOf(data.vertices[data.indices[index + 1]]) - a;
        const Vec3d e2 = PositionOf(data.vertices[data.indices[index + 2]]) - a;
        const Vec3d normal = (Cross(e1, e2) * frontSign).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
        const Vec3d tangent = e1.NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        for (usize corner = 0; corner < 3; ++corner) {
            uint8* bytes = basis.Data() + static_cast<usize>(data.indices[index + corner]) * 8;
            const int8 values[8] = {
                SnormByte(tangent.x), SnormByte(tangent.y), SnormByte(tangent.z), SnormByte(1.0),
                SnormByte(normal.x),  SnormByte(normal.y),  SnormByte(normal.z),  SnormByte(1.0)};
            memcpy(bytes, values, sizeof(values));
        }
    }

    auto vertices =
        MakeBuffer(device, handles, graphics::BufferUsage::Vertex,
                   Span<const uint8>(reinterpret_cast<const uint8*>(data.vertices.Data()),
                                     data.vertices.Size() * sizeof(render::BuiltinVertex)));
    auto tangentBasis = MakeBuffer(device, handles, graphics::BufferUsage::Vertex, basis.View());
    auto indices = MakeBuffer(device, handles, graphics::BufferUsage::Index,
                              Span<const uint8>(reinterpret_cast<const uint8*>(data.indices.Data()),
                                                data.indices.Size() * sizeof(uint16)));
    if (!vertices || !tangentBasis || !indices) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    out.vertices = vertices.Value();
    out.basis = tangentBasis.Value();
    out.indices = indices.Value();
    out.vertexCount = static_cast<uint32>(data.vertices.Size());
    out.indexCount = static_cast<uint32>(data.indices.Size());
    const render::RenderBufferRef vertexRef{out.vertices.slot};
    const render::RenderBufferRef basisRef{out.basis.slot};
    out.streams[0] = {vertexRef, 0, sizeof(render::BuiltinVertex), graphics::VertexFormat::Float3,
                      0};
    out.streams[1] = {basisRef, 0, 8, graphics::VertexFormat::Byte4Snorm, 1};
    out.streams[2] = {basisRef, 4, 8, graphics::VertexFormat::Byte4Snorm, 2};
    out.streams[3] = {vertexRef, 12, sizeof(render::BuiltinVertex), graphics::VertexFormat::Float2,
                      3};
    out.section = render::RenderMeshSection{0, out.indexCount};
    return Result<void>::Success();
}

render::RenderMeshDesc MeshDescOf(const MaterialMesh& mesh, bool plane) noexcept {
    render::RenderMeshDesc desc;
    desc.streams = Span<const render::RenderVertexStreamDesc>(mesh.streams, 4);
    desc.indices.buffer = render::RenderBufferRef{mesh.indices.slot};
    desc.sections = Span<const render::RenderMeshSection>(&mesh.section, 1);
    desc.bounds.extent = plane ? Vec3d(50.0, 50.0, 0.0) : Vec3d(50.0, 50.0, 50.0);
    desc.bounds.sphereRadius = plane ? 70.72 : 86.61;
    desc.texCoordCount = 1;
    desc.vertexCount = mesh.vertexCount;
    return desc;
}

// 쿠킹 텍스처를 장치에 올려 handle 표에 잇는다(lane 없이 — RenderBase 6.5절 업로드 입력 경로).
struct UploadedTexture {
    ObjectHandle object;
    render::RenderHandle handle;
    material::MaterialTextureExtent extent;
};

Result<Span<const uint8>> ReadBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<const Package*>(context)->BulkBytes(ref);
}

Result<render::RenderHandle> UploadTexture(graphics::Device& device,
                                           render::RenderHandleTable& handles, Allocator& allocator,
                                           const Texture& texture,
                                           const Package& package) noexcept {
    PlatformTextureSource converted(allocator);
    auto made = MakePlatformTextureSource(texture.platformData, &ReadBulk,
                                          const_cast<Package*>(&package), converted);
    if (!made) {
        return Result<render::RenderHandle>::Failure(made.Error());
    }

    auto handle = handles.Reserve(render::RenderResourceKind::Texture);
    if (!handle) {
        return Result<render::RenderHandle>::Failure(handle.Error());
    }

    render::CookedTextureIssue issue = render::CookedTextureIssue::None;
    auto upload =
        render::PrepareCookedTexture(allocator, converted.source, device, handle.Value(), &issue);
    if (!upload) {
        printf("    texture upload rejected: %s\n", render::CookedTextureIssueName(issue));
        AbandonHandle(handles, handle.Value());
        return Result<render::RenderHandle>::Failure(upload.Error());
    }

    auto created = device.CreateTexture(upload.Value().desc, upload.Value().pixels.View());
    if (!created || !handles.BindTexture(handle.Value(), created.Value())) {
        if (created) {
            device.Retire(created.Value());
        }

        AbandonHandle(handles, handle.Value());
        return Result<render::RenderHandle>::Failure(ErrorCode::DependencyFailed);
    }

    return handle;
}

// lane 없는 회수 경로다(RenderHandle.h — BeginRetire → 장치 Retire, GPU 완료 뒤 Remove).
void RetireHandle(graphics::Device& device, render::RenderHandleTable& handles,
                  render::RenderHandle handle, Array<render::RenderHandle>& removals) noexcept {
    if (handle.IsNull()) {
        return;
    }

    auto retired = handles.BeginRetire(handle);
    Check(retired.IsOk() && !retired.Value().deferred, "handles retire without leases");
    if (retired) {
        render::ReleaseRetiredResource(device, handle, retired.Value());
        (void)removals.TryPushBack(handle);
    }
}

// ---------------------------------------------------------------------------------------------
// 장면 실행
// ---------------------------------------------------------------------------------------------

// 읽어 들인 머티리얼과 텍스처다(엔진 에셋 런타임 — lease가 상주를 붙잡는다).
struct LoadedContent {
    explicit LoadedContent(Allocator& allocator) noexcept
        : textures(allocator), textureRefs{Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator),
                                           Array<render::RenderTextureRef>(allocator)} {
        static_assert(TestMaterialCount == 8, "LoadedContent initializes one array per material");
    }

    const Material* materials[TestMaterialCount] = {};
    // 엔진 기본 머티리얼(EngineDefaultSurfaceMaterialId — /Engine 마운트, 모든 쿠킹에 든다)이다.
    const Material* engineDefault = nullptr;
    Array<UploadedTexture> textures;
    Array<render::RenderTextureRef> textureRefs[TestMaterialCount];
    // 교체 텍스처(T_MaterialCheckerAlt)다 — 둘째 장면 packet이 M_UnlitTexture에 넣는다.
    render::RenderTextureRef swapTexture;
};

material::MaterialTextureExtent TextureExtentOf(void* user,
                                                render::RenderTextureRef texture) noexcept {
    const LoadedContent& content = *static_cast<const LoadedContent*>(user);
    for (const UploadedTexture& uploaded : content.textures) {
        if (uploaded.handle.slot == texture.slot) {
            return uploaded.extent;
        }
    }

    return material::MaterialTextureExtent{};
}

// 시험 머티리얼의 렌더 id다(Count — 머티리얼 없음 — 는 null).
render::RenderMaterialId MaterialIdOf(TestMaterial material) noexcept {
    return material == TestMaterial::Count
               ? render::RenderMaterialId{}
               : render::RenderMaterialId{SlotHandle{static_cast<uint32>(material), 1}};
}

// 엔진 기본 머티리얼의 렌더 id다(시험 머티리얼 다음 index).
constexpr render::RenderMaterialId EngineDefaultMaterialId{SlotHandle{TestMaterialCount, 1}};

// 한 번의 장면 실행 결과다(장면 D view 하나).
struct SceneRun {
    explicit SceneRun(Allocator& allocator) noexcept
        : depth(allocator), color(allocator), swappedColor(allocator) {
    }

    render::RenderView view;
    // 둘째 프레임(교체를 같은 그래프의 뒷 장면이 적용 — 교체 전 텍스처)이다.
    Array<uint8> depth;
    Array<uint8> color;
    // 셋째 프레임(교체 뒤 텍스처)의 장면 색이다.
    Array<uint8> swappedColor;
    bool ok = false;
};

// 장면 D(와 장면 B)를 세 프레임 그린다. 둘째 프레임에서 장면 B packet이 M_UnlitTexture의 텍스처를
// CheckerAlt로 바꾼다(같은 그래프에 먼저 기록한 장면 D는 옛 머티리얼 GPU 자원으로 그려져야 한다 —
// 23.5절 개정 33 자원 놓기 지연). 둘째 프레임 장면 D의 깊이·장면 색과 셋째 프레임(교체 뒤) 장면
// 색을 읽는다.
void RunScene(graphics::Device& device, Allocator& allocator, render::RenderHandleTable& handles,
              render::ShaderSet& engineShaders, render::ShaderSet& projectShaders,
              const render::SharedConstantSlotTable& slots, LoadedContent& content,
              const MaterialMesh& cube, const MaterialMesh& plane, bool depthPrepass,
              Array<render::RenderHandle>& removals, SceneRun& out) noexcept {
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 64;
    render::Renderer renderer(allocator, desc);
    render::RendererGpuDesc gpuDesc;
    gpuDesc.depthPrepass = depthPrepass;
    render::RendererGpu gpu(allocator, renderer, gpuDesc);
    const bool opened = gpu.Open(engineShaders, &projectShaders, slots).IsOk() &&
                        gpu.InstallMaterialContext(handles, {&content, &TextureExtentOf}).IsOk();
    Check(opened, "the renderer opens with the project shader set and its material context");
    // 끝(실패 포함)에 렌더러 GPU 자원을 닫아 handle을 회수 목록에 넣는다.
    const auto close = [&]() noexcept {
        Array<render::RenderHandle> closed(allocator);
        gpu.Close(device, closed);
        for (const render::RenderHandle handle : closed) {
            RetireHandle(device, handles, handle, removals);
        }
    };
    if (!opened) {
        close();
        return;
    }

    // 시험 머티리얼과 엔진 기본 머티리얼(마지막)이다.
    render::RenderMaterialAdd materialAdds[TestMaterialCount + 1];
    for (uint32 index = 0; index <= TestMaterialCount; ++index) {
        const bool engineDefault = index == TestMaterialCount;
        const Material& material =
            engineDefault ? *content.engineDefault : *content.materials[index];
        materialAdds[index].id = engineDefault ? EngineDefaultMaterialId
                                               : MaterialIdOf(static_cast<TestMaterial>(index));
        render::RenderMaterialDesc& materialDesc = materialAdds[index].desc;
        materialDesc.parameters = material.parameters.View();
        materialDesc.artifacts = material.artifacts.View();
        materialDesc.formatArtifacts = material.formatArtifacts.View();
        materialDesc.referencedTextureCount =
            static_cast<uint32>(material.referencedTextures.Size());
        materialDesc.parameterCollectionCount =
            static_cast<uint32>(material.parameterCollections.Size());
        materialDesc.textures = engineDefault ? Span<const render::RenderTextureRef>{}
                                              : content.textureRefs[index].View();
    }

    const render::RenderMeshAdd meshAdds[] = {
        {render::RenderMeshId{SlotHandle{0, 1}}, MeshDescOf(cube, false)},
        {render::RenderMeshId{SlotHandle{1, 1}}, MeshDescOf(plane, true)}};
    render::RenderMaterialId sectionsD[SceneDCount];
    render::RenderInstanceAdd addsD[SceneDCount];
    for (uint32 index = 0; index < SceneDCount; ++index) {
        sectionsD[index] = MaterialIdOf(SceneD[index].material);
        render::RenderInstanceDesc& instance = addsD[index].desc;
        addsD[index].id = render::RenderInstanceId{SlotHandle{index, 1}};
        instance.mesh = meshAdds[SceneD[index].shape == Shape::Cube ? 0 : 1].id;
        instance.localToWorld = SceneD[index].localToWorld;
        instance.actorWorldPosition = SceneD[index].localToWorld.GetTranslation();
        instance.sectionMaterials = Span<const render::RenderMaterialId>(&sectionsD[index], 1);
    }

    const render::RenderMaterialId sectionB = MaterialIdOf(SceneB[0].material);
    render::RenderInstanceAdd addB;
    addB.id = render::RenderInstanceId{SlotHandle{0, 1}};
    addB.desc.mesh = meshAdds[0].id;
    addB.desc.localToWorld = SceneB[0].localToWorld;
    addB.desc.actorWorldPosition = SceneB[0].localToWorld.GetTranslation();
    addB.desc.sectionMaterials = Span<const render::RenderMaterialId>(&sectionB, 1);

    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(CameraX, 0.0, 0.0);
    view.renderSize = IntVec2(SceneSize, SceneSize);
    view.bufferSize = IntVec2(SceneSize, SceneSize);
    const render::RenderSceneId idD{3, 1, 0};
    const render::RenderSceneId idB{3, 2, 0};
    const Material& updated = *content.materials[static_cast<uint32>(TestMaterial::UnlitTexture)];
    const render::RenderMaterialUpdate update{
        MaterialIdOf(TestMaterial::UnlitTexture), updated.parameters.View(),
        Span<const render::RenderTextureRef>(&content.swapTexture, 1)};
    render::RenderHandle exportedDepth;
    render::RenderHandle exportedColor;
    render::RenderHandle exportedSwapped;
    const uint64 swapFrame = FirstFrame + 1;
    for (uint64 frame = FirstFrame; frame <= swapFrame + 1; ++frame) {
        render::RendererFramePacket packetD;
        packetD.scene = idD;
        packetD.views = Span<const render::ViewDesc>(&view, 1);
        render::RendererFramePacket packetB;
        packetB.scene = idB;
        packetB.views = Span<const render::ViewDesc>(&view, 1);
        if (frame == FirstFrame) {
            packetD.changes.materialAdds = materialAdds;
            packetD.changes.engineDefaultMaterial = EngineDefaultMaterialId;
            packetD.changes.meshAdds = meshAdds;
            packetD.changes.adds = addsD;
            packetB.changes.adds = Span<const render::RenderInstanceAdd>(&addB, 1);
        } else if (frame == swapFrame) {
            packetB.changes.materialUpdates = Span<const render::RenderMaterialUpdate>(&update, 1);
        }

        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = frame;
        Array<render::RenderHandle> frameRetired(allocator);
        bool ok = true;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(allocator);
            // 단계마다 오류를 남긴다(실패 진단 — 어느 단계인지).
            const char* stage = "none";
            ErrorCode error = ErrorCode::None;
            if (auto applied = renderer.ApplyFrame(packetD, frame); !applied) {
                stage = "apply";
                error = applied.Error();
            } else if (auto uploaded = gpu.UploadScene(device, handles, idD); !uploaded) {
                stage = "upload";
                error = uploaded.Error();
            } else if (auto added = gpu.AddScenePasses(device, handles, graph, cache, idD, outputs,
                                                       frameRetired);
                       !added) {
                stage = "scene passes";
                error = added.Error();
            }

            ok = error == ErrorCode::None && outputs.Size() == 1 && !outputs[0].sceneColor.IsNull();
            if (!ok) {
                printf(
                    "    scene D frame %llu: failed at %s (%s), outputs %u, scene color %s, graph "
                    "'%.*s'\n",
                    static_cast<unsigned long long>(frame), stage, ErrorCodeName(error),
                    static_cast<uint32>(outputs.Size()),
                    outputs.IsEmpty() || outputs[0].sceneColor.IsNull() ? "null" : "set",
                    static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }
            Check(ok, "scene D applies, uploads and adds the scene passes with a scene color");
            if (ok) {
                out.view = renderer.Views()[0].view;
                // 장면 D의 Draw section은 여덟 인스턴스 모두다(머티리얼 판정 Draw).
                Check(renderer.Views()[0].baseBatches.Size() >= TestMaterialCount,
                      "every test material has a base pass batch");
                Check(!renderer.Views()[0].materialDepthBatches.IsEmpty(),
                      "masked, WPO and PDO materials have material depth batches");
            }

            ok = ok && renderer.ApplyFrame(packetB, frame).IsOk() &&
                 gpu.UploadScene(device, handles, idB).IsOk() &&
                 gpu.AddScenePasses(device, handles, graph, cache, idB, outputs, frameRetired)
                     .IsOk() &&
                 outputs.Size() == 2;
            Check(ok, "scene B applies and draws into the same graph");
            if (ok && frame == swapFrame) {
                auto depth = graph.ExportTexture(outputs[0].depth);
                auto color = graph.ExportTexture(outputs[0].sceneColor);
                ok = depth && color;
                exportedDepth = depth ? depth.Value() : render::RenderHandle{};
                exportedColor = color ? color.Value() : render::RenderHandle{};
            } else if (ok && frame > swapFrame) {
                auto color = graph.ExportTexture(outputs[0].sceneColor);
                ok = color.IsOk();
                exportedSwapped = color ? color.Value() : render::RenderHandle{};
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            Check(executed.IsOk(), "the material scene graph executes");
            if (!executed && ok) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        Check(device.WaitIdle().IsOk(), "the device finishes the frame");
        for (const render::RenderHandle handle : frameRetired) {
            RetireHandle(device, handles, handle, removals);
        }

        if (!ok) {
            break;
        }
    }

    // 둘째 프레임 장면 D의 깊이(D32Float)·장면 색(RGBA16Float)과 셋째 프레임 장면 색을 읽는다.
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    auto depthTexture = handles.Texture(exportedDepth);
    auto colorTexture = handles.Texture(exportedColor);
    auto swappedTexture = handles.Texture(exportedSwapped);
    out.ok = depthTexture && colorTexture && swappedTexture &&
             out.depth.TryResize(pixels * sizeof(float)) &&
             out.color.TryResize(pixels * 4 * sizeof(uint16)) &&
             out.swappedColor.TryResize(pixels * 4 * sizeof(uint16)) &&
             device.ReadTexture(depthTexture.Value(), 0, 0, out.depth.View()).IsOk() &&
             device.ReadTexture(colorTexture.Value(), 0, 0, out.color.View()).IsOk() &&
             device.ReadTexture(swappedTexture.Value(), 0, 0, out.swappedColor.View()).IsOk();
    Check(out.ok, "the scene depth and scene colors read back");
    RetireHandle(device, handles, exportedDepth, removals);
    RetireHandle(device, handles, exportedColor, removals);
    RetireHandle(device, handles, exportedSwapped, removals);
    close();
}

// 깊이 버퍼 값(NDC z)을 view z로 되돌린다(행 벡터 clip = (x, y, z, 1)·M — RendererSelfTest와 같다).
double ViewZOfDepth(const Mat4d& viewToClip, double depth) noexcept {
    return (viewToClip.At(3, 2) - depth * viewToClip.At(3, 3)) /
           (depth * viewToClip.At(2, 3) - viewToClip.At(2, 2));
}

// 보이는 대조 id(인스턴스 × 사분면)마다 안쪽 대조 픽셀이 이만큼은 있어야 한다(경계만 남은 id는
// 대조가 비어 위치 오류를 놓친다).
constexpr uint32 MinComparedPerId = 6;
// 경계 픽셀 가운데 어긋나도 되는 비율이다(래스터 규칙·보간 차이). 한 픽셀 밀리면 한쪽 경계 전부가
// 어긋나 넘는다.
constexpr double MaxBoundaryMismatchRatio = 0.1;

// 장면 색 하나를 CPU 참조와 대조한다(색, id별 대조 수, 경계 어긋남 비율).
void CheckColors(const char* label, const SceneRun& run, Span<const uint8> color,
                 Span<const PixelReference> reference) noexcept {
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    const ColorComparison result = CompareColors(
        label, run.view,
        Span<const uint16>(reinterpret_cast<const uint16*>(color.Data()), pixels * 4), reference);
    if (result.mismatches != 0) {
        printf("    %s: %u of %u compared pixels differ from the CPU reference\n", label,
               result.mismatches, result.compared);
    }

    Check(result.mismatches == 0, "the scene color matches the CPU material reference");
    Check(result.compared > pixels / 4 && result.compared > result.background,
          "material pixels are compared");
    uint32 referenceIds[CompareIds] = {};
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        ++referenceIds[CompareIdOf(reference[pixel].id)];
    }

    for (usize id = 0; id + 1 < CompareIds; ++id) {
        if (referenceIds[id] != 0 && result.perIdCompared[id] < MinComparedPerId) {
            printf("    %s: id %u has %u visible and %u compared pixels\n", label,
                   static_cast<uint32>(id), referenceIds[id], result.perIdCompared[id]);
            Check(false, "every visible material region has interior pixels compared");
        }
    }

    const double boundaryRatio =
        result.boundary == 0 ? 0.0
                             : static_cast<double>(result.boundaryMismatches) / result.boundary;
    if (boundaryRatio > MaxBoundaryMismatchRatio) {
        printf("    %s: %u of %u boundary pixels differ\n", label, result.boundaryMismatches,
               result.boundary);
    }

    Check(boundaryRatio <= MaxBoundaryMismatchRatio,
          "boundary pixels mostly match the CPU reference (no raster shift)");
}

// 장면 D 대조: 장면 색 = CPU 참조(둘째 프레임은 교체 전 체커, 셋째 프레임은 CheckerAlt), PDO
// 인스턴스 깊이 = 기하 깊이 + 10 cm.
void CheckScene(const char* label, const SceneRun& run, Allocator& allocator) noexcept {
    const usize pixels = static_cast<usize>(SceneSize) * SceneSize;
    Array<PixelReference> reference(allocator);
    Array<PixelReference> swapped(allocator);
    if (!reference.TryResize(pixels) || !swapped.TryResize(pixels)) {
        Check(false, "the CPU reference allocates");
        return;
    }

    const Span<const SceneInstance> instances(SceneD, SceneDCount);
    ReferenceScene(run.view, instances, CheckerQuadrants, reference);
    ReferenceScene(run.view, instances, CheckerAltQuadrants, swapped);
    CheckColors(label, run, run.color.View(), reference.View());
    // 교체 뒤 프레임은 새 텍스처로 그린다(머티리얼 revision이 GPU 자원을 다시 만든다).
    String swappedLabel(allocator);
    (void)swappedLabel.TryAppend(StringView(label));
    (void)swappedLabel.TryAppend(StringView(" after the texture swap"));
    CheckColors(swappedLabel.CStr(), run, run.swappedColor.View(), swapped.View());
    // 머티리얼마다 비교한 픽셀이 있다(단면 뒷면 인스턴스는 보이지 않아야 한다).
    uint32 perInstance[SceneDCount] = {};
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        if (reference[pixel].id != NoHit) {
            ++perInstance[reference[pixel].id / 4];
        }
    }

    for (uint32 index = 0; index < SceneDCount; ++index) {
        const bool hiddenBackFace = SceneD[index].material == TestMaterial::UnlitConstant &&
                                    SceneD[index].shape == Shape::Plane;
        Check(hiddenBackFace ? perInstance[index] == 0 : perInstance[index] > 0,
              "each test material instance is visible except the one-sided back face");
    }

    // 엔진 기본 머티리얼 벽은 격자 두 색이 모두 보인다(월드 위치 공급 — 없으면 한 색, MD15).
    uint32 parities[2] = {};
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const uint32 id = reference[pixel].id;
        if (id != NoHit && SceneD[id / 4].material == TestMaterial::Count) {
            ++parities[id % 4];
        }
    }

    Check(parities[0] > 0 && parities[1] > 0,
          "the engine default material wall shows both grid colors");

    const float* depth = reinterpret_cast<const float*>(run.depth.Data());
    uint32 pdoPixels = 0;
    uint32 pdoMismatches = 0;
    // id 경계(이웃 8 픽셀에 다른 id — 래스터 덮임이 CPU 광선과 다를 수 있다)는 색 대조처럼 뺀다.
    const auto interior = [&](usize pixel) noexcept {
        const int32 x = static_cast<int32>(pixel % SceneSize);
        const int32 y = static_cast<int32>(pixel / SceneSize);
        if (x == 0 || y == 0 || x + 1 == SceneSize || y + 1 == SceneSize) {
            return false;
        }

        for (int32 dy = -1; dy <= 1; ++dy) {
            for (int32 dx = -1; dx <= 1; ++dx) {
                if (reference[static_cast<usize>(y + dy) * SceneSize + x + dx].id !=
                    reference[pixel].id) {
                    return false;
                }
            }
        }

        return true;
    };
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const PixelReference& expected = reference[pixel];
        if (expected.id == NoHit || SceneD[expected.id / 4].material != TestMaterial::Pdo ||
            !interior(pixel)) {
            continue;
        }

        ++pdoPixels;
        const double viewZ = ViewZOfDepth(run.view.viewToClip, depth[pixel]);
        // 원근 view는 오프셋에 광선과 시선 방향 사이 cos을 곱한다(UE PODM_CAMERAVECTOR —
        // MeshPassPixelDepthOffsetDepth): view z가 offset × (view z ÷ 카메라 거리)만큼 늘어난다.
        constexpr double PdoOffset = 10.0;
        constexpr double PdoTolerance = 0.2;
        const double cosine = expected.viewZ / expected.cameraDistance;
        pdoMismatches +=
            math::Abs(viewZ - (expected.viewZ + PdoOffset * cosine)) > PdoTolerance ? 1u : 0u;
    }

    Check(pdoPixels > 0 && pdoMismatches == 0,
          "pixel depth offset pushes the depth 10 cm away from the camera");
}

} // namespace

uint32 RunMaterialSceneChecks(const char* name, graphics::Device& device, Allocator& allocator,
                              ModuleLoader& modules) noexcept {
    failures = 0;
    backendName = name;
    CookedSelfTestShaders& cooked = CookedSelfTestShaders::TestContent();
    if (!cooked.IsReady()) {
        printf("  [NOT RUN] %s material scene: %s\n", name, cooked.Reason());
        return 0;
    }

    if (!cooked.Cooks(device.Info().backend)) {
        printf("  [NOT RUN] %s material scene: the test content cook has no shader format for this "
               "backend\n",
               name);
        return 0;
    }

    String root(allocator);
    String assignment(allocator);
    const bool found = FindTestContentCook(root) &&
                       assignment.TryAppend("--set=asset.cooked_root=").IsOk() &&
                       assignment.TryAppend(root.View()).IsOk();
    HostSettings host(allocator);
    HostSettingsOptions boot;
    boot.modules = &modules;
    boot.registerModuleTypes = &RegisterCollisionTypes;
    char engineDir[MaxPathBytes] = {};
    if (auto engine = FindEngineDirectory(Span<char>(engineDir)); engine) {
        boot.engineDir = StringView(engineDir, engine.Value());
    }

    const StringView arguments[] = {assignment.View()};
    const bool configured = found && host.Initialize(boot).IsOk() &&
                            host.ApplyCommandLine(Span<const StringView>(arguments)).IsOk() &&
                            host.CompleteStartup().IsOk();
    Check(configured, "the test content cooked root setting is accepted");
    if (!configured) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    render::RenderHandleTable handles(allocator);
    Array<render::RenderHandle> removals(allocator);
    {
        render::EngineRenderResources resources(allocator);
        const bool shadersOpened = resources.Open(device, cooked.Host()).IsOk() &&
                                   resources.Shaders() != nullptr &&
                                   resources.ProjectShaders() != nullptr;
        Check(shadersOpened, "the test content cook opens its engine and project shader sets");
        const EngineSubsystemType subsystems[] = {EngineAssetsSubsystemType()};
        EngineConfig config;
        config.modules = &modules;
        config.maxFrames = 1;
        config.settings = &host.Context();
        config.subsystems = Span<const EngineSubsystemType>(subsystems);
        config.registerTypes = &RegisterSandboxTypes;
        Engine engine(allocator);
        const bool initialized = shadersOpened && engine.Initialize(config).IsOk();
        Check(!shadersOpened || initialized, "the engine starts with the test content cook");
        EngineAssetsSubsystem* assets =
            initialized ? engine.GetSubsystem<EngineAssetsSubsystem>() : nullptr;
        if (assets != nullptr) {
            AssetManager& manager = assets->Manager();
            LoadedContent content(allocator);
            Array<AssetLease> leases(allocator);
            const auto load = [&](AssetId id, TypeId type) noexcept -> const AssetLease* {
                AssetRequest request;
                request.id = id;
                request.expectedType = type;
                auto lease = manager.LoadBlocking(request, "MaterialSceneSelfTest");
                if (!lease || !leases.TryPushBack(Move(lease.Value()))) {
                    return nullptr;
                }

                return &leases[leases.Size() - 1];
            };

            // 시험 텍스처 셋(고정 id — TestContent 임포트: 체커, 마스크, 교체 체커)을 올린다.
            const AssetId textureIds[] = {
                AssetId::TryParse("0b3c5a01-2c41-4f6e-9a1d-7d2e5b8c0001").Value(),
                AssetId::TryParse("0b3c5a01-2c41-4f6e-9a1d-7d2e5b8c0002").Value(),
                AssetId::TryParse("0b3c5a01-2c41-4f6e-9a1d-7d2e5b8c0003").Value()};
            constexpr usize SwapTextureIndex = 2;
            bool loaded = leases.TryEnsureCapacity(TestMaterialCount + 4).IsOk();
            for (const AssetId id : textureIds) {
                const AssetLease* lease = load(id, GeneratedType<Texture>::Id());
                loaded = loaded && lease != nullptr;
                if (lease == nullptr) {
                    continue;
                }

                (void)manager.With(*lease, [&](ObjectHandle object) noexcept {
                    ObjectRegistry& registry = manager.Registry();
                    const ObjectAccessContext access = registry.OwnerAccess();
                    auto texture = registry.Resolve<Texture>(access, object);
                    auto package = registry.Resolve<Package>(access, lease->Package());
                    auto textureValue = texture ? texture.Value().Get()
                                                : Result<Texture*>::Failure(texture.Error());
                    auto packageValue = package ? package.Value().Get()
                                                : Result<Package*>::Failure(package.Error());
                    if (!textureValue || !packageValue) {
                        loaded = false;
                        return;
                    }

                    auto uploaded = UploadTexture(device, handles, allocator, *textureValue.Value(),
                                                  *packageValue.Value());
                    loaded = loaded && uploaded.IsOk();
                    if (uploaded) {
                        const Texture& value = *textureValue.Value();
                        (void)content.textures.TryPushBack(UploadedTexture{
                            object, uploaded.Value(),
                            material::MaterialTextureExtent{value.platformData.sizeX,
                                                            value.platformData.sizeY, 1}});
                    }
                });
            }

            // 시험 머티리얼 일곱을 경로로 찾아 읽는다.
            const CookedManifest& manifest = assets->Manifest();
            for (uint32 index = 0; index < TestMaterialCount; ++index) {
                AssetId id{};
                for (const CookedManifestEntry& entry : manifest.entries) {
                    if (entry.pathHint.View() == StringView(MaterialPaths[index])) {
                        id = entry.asset;
                    }
                }

                const AssetLease* lease =
                    id.IsNull() ? nullptr : load(id, GeneratedType<Material>::Id());
                loaded = loaded && lease != nullptr;
                if (lease == nullptr) {
                    printf("    material %s was not loaded from the cook\n", MaterialPaths[index]);
                    continue;
                }

                (void)manager.With(*lease, [&](ObjectHandle object) noexcept {
                    ObjectRegistry& registry = manager.Registry();
                    auto resolved = registry.Resolve<Material>(registry.OwnerAccess(), object);
                    auto value = resolved ? resolved.Value().Get()
                                          : Result<Material*>::Failure(resolved.Error());
                    content.materials[index] = value ? value.Value() : nullptr;
                });
                const Material* material = content.materials[index];
                loaded = loaded && material != nullptr;
                // referencedTextures 순 텍스처 handle이다(올린 텍스처 객체로 찾는다).
                for (usize slot = 0;
                     material != nullptr && slot < material->referencedTextures.Size(); ++slot) {
                    render::RenderTextureRef ref;
                    for (const UploadedTexture& texture : content.textures) {
                        if (texture.object == material->referencedTextures[slot]) {
                            ref = render::RenderTextureRef{texture.handle.slot};
                        }
                    }

                    loaded = loaded && !ref.slot.IsNull() &&
                             content.textureRefs[index].TryPushBack(ref).IsOk();
                }
            }

            loaded = loaded && content.textures.Size() == SwapTextureIndex + 1;
            if (loaded) {
                content.swapTexture =
                    render::RenderTextureRef{content.textures[SwapTextureIndex].handle.slot};
            }

            // 엔진 기본 머티리얼(고정 id)을 읽는다.
            if (const AssetLease* lease =
                    load(EngineDefaultSurfaceMaterialId, GeneratedType<Material>::Id());
                lease != nullptr) {
                (void)manager.With(*lease, [&](ObjectHandle object) noexcept {
                    ObjectRegistry& registry = manager.Registry();
                    auto resolved = registry.Resolve<Material>(registry.OwnerAccess(), object);
                    auto value = resolved ? resolved.Value().Get()
                                          : Result<Material*>::Failure(resolved.Error());
                    content.engineDefault = value ? value.Value() : nullptr;
                });
            }

            loaded = loaded && content.engineDefault != nullptr &&
                     content.engineDefault->referencedTextures.IsEmpty();
            Check(loaded, "the test materials and textures load from the cook and upload");
            MaterialMesh cube;
            MaterialMesh plane;
            const bool meshes =
                loaded &&
                MakeMaterialMesh(device, handles, allocator, render::BuiltinMesh::Cube, cube)
                    .IsOk() &&
                MakeMaterialMesh(device, handles, allocator, render::BuiltinMesh::Plane, plane)
                    .IsOk();
            Check(!loaded || meshes, "the material scene meshes are created");
            if (meshes) {
                SceneRun withPrepass(allocator);
                SceneRun withoutPrepass(allocator);
                RunScene(device, allocator, handles, *resources.Shaders(),
                         *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(), content,
                         cube, plane, true, removals, withPrepass);
                RunScene(device, allocator, handles, *resources.Shaders(),
                         *resources.ProjectShaders(), cooked.Host().SharedConstantSlots(), content,
                         cube, plane, false, removals, withoutPrepass);
                if (withPrepass.ok) {
                    CheckScene("depth prepass", withPrepass, allocator);
                }

                if (withoutPrepass.ok) {
                    CheckScene("no depth prepass", withoutPrepass, allocator);
                }

                if (withPrepass.ok && withoutPrepass.ok) {
                    Check(withPrepass.depth.Size() == withoutPrepass.depth.Size() &&
                              memcmp(withPrepass.depth.Data(), withoutPrepass.depth.Data(),
                                     withPrepass.depth.Size()) == 0,
                          "the depth is bit identical with and without the depth prepass");
                    Check(withPrepass.color.Size() == withoutPrepass.color.Size() &&
                              memcmp(withPrepass.color.Data(), withoutPrepass.color.Data(),
                                     withPrepass.color.Size()) == 0,
                          "the scene color is identical with and without the depth prepass");
                }
            }

            const render::RenderHandle meshHandles[] = {cube.vertices,  cube.basis,  cube.indices,
                                                        plane.vertices, plane.basis, plane.indices};
            for (const render::RenderHandle handle : meshHandles) {
                RetireHandle(device, handles, handle, removals);
            }

            for (const UploadedTexture& texture : content.textures) {
                RetireHandle(device, handles, texture.handle, removals);
            }

            leases.Clear();
        }

        resources.Retire(device);
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the material scene");
    for (const render::RenderHandle handle : removals) {
        Check(handles.Remove(handle).IsOk(), "retired handles are removed after the GPU finishes");
    }

    Check(device.ValidationErrorCount() == validationBefore,
          "no validation errors from the material scene");
    printf("  [%s] %s material scene: cooked test materials draw and match the CPU reference\n",
           failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
