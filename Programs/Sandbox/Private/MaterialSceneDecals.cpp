#include "MaterialSceneDecals.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/DecalRendering.h>
#include <Renderer/SkyLight.h>
#include <stdio.h>

// 머티리얼 장면 self-test의 decal 몫이다(Docs/Design/Renderer 30.5절 RS7d2b·RS7d3b·RS7d4).
namespace sandbox {

namespace {

// 시험 머티리얼 원본 값이다(TestContent Sources/Materials M_Decal*.rmaterial).
constexpr float BaseColorDecalColor[3] = {0.9f, 0.1f, 0.1f};
constexpr float BaseColorDecalOpacity = 0.75f;
constexpr double NormalDecalTangentNormal[3] = {0.6, 0.0, 0.8};
// roughness만 이었으므로 묶음의 metallic·specular는 고전 preset 기본값(0·0.5)이다.
constexpr float NormalDecalSurface[3] = {0.0f, 0.5f, 0.9f};
constexpr float EmissiveDecalColor[3] = {2.0f, 1.0f, 0.5f};
constexpr float OcclusionDecalAmbientOcclusion = 0.25f;

// decal 상자 반 크기(cm — 투영 축 X 두께, Y·Z 넓이)와 벽 위치다.
constexpr double DecalHalfDepth = 30.0;
constexpr double DecalHalfSize = 60.0;
// 장면 E 벽은 world x 600 cm다(self-test Place가 카메라 x 100 cm에 벽 거리 500 cm를 더한다).
constexpr double WallX = 600.0;
// 법선 decal 상자 중심을 카메라 쪽으로 옮겨 벽이 local x 0.85에 오게 한다(fading = 4 − 4 × 0.85 =
// 0.6 — 깊이 끝 fade 식을 본다).
constexpr double NormalDecalWallLocalX = 0.85;
// 수신 끔 cube는 벽 앞 15 cm(반 크기 10 cm — 벽에 닿지 않는다)다.
constexpr double ReceiveOffCubeWallGap = 15.0;
constexpr double ReceiveOffCubeScale = 0.2;

// 상자 경계 근처(decal local |x| ≈ 1)는 GPU float와 CPU double 판정이 갈릴 수 있어 뺀다.
constexpr double DecalBoundaryMargin = 1.0e-3;
// 허용 오차: sRGB·8비트 대상 2 LSB, 10비트 법선 2 LSB, 장면 색은 half 상대 오차.
constexpr int ByteTolerance = 2;
constexpr int TenBitTolerance = 2;
constexpr float ColorRelativeTolerance = 4.0e-3f;
constexpr float ColorAbsoluteTolerance = 1.0e-4f;
// 두 경로 decal 변화량 대조(25.5절 RS2c와 같은 경로 차이 허용 — 채널 8/255 + 2%)다. 광원을 넣은
// 장면의 두 경로 변화량 차이는 base color 최대 0.0125, 법선 최대 0.021이다(개정 148 구현 기록).
constexpr float PathTolerance = 8.0f / 255.0f;
constexpr float PathRelativeTolerance = 0.02f;
// decal이 Forward+ 장면 색을 바꿨다고 세는 채널 변화량 하한이다. 법선 decal 신호(조명 변화)는
// 최대 0.033이라 경로 허용보다 크게 둘 수 없다 — 모든 decal 픽셀이 4/255를 넘는다(base color는
// 8/255도 넘는다, 개정 148 구현 기록). Forward+가 decal을 적용하지 않으면 센 수가 0이다.
constexpr float DecalChangeThreshold = 4.0f / 255.0f;
// decal 픽셀 가운데 바뀐 픽셀의 비율 하한이다(30.5절 개정 148 — 일부만 적용해도 통과하지 않게).
constexpr float MinDecalChangedFraction = 0.9f;
// 강한 픽셀(Deferred 변화량이 그 픽셀 경로 허용의 두 배를 넘는다 — 절반 세기·잘못된 decode가 경로
// 허용을 넘는다)의 decal마다 하한이다(개정 149).
constexpr float StrongDecalToleranceScale = 2.0f;
constexpr rocks::uint32 MinStrongDecalPixels = 200;
// decal 시험 광원(개정 149): decal 상자 중심 위 높이·벽 앞 거리(cm), 감쇠 반경, 세기다. 감쇠
// 반경(200 cm)은 그 decal 상자만 덮는다(다른 decal 상자까지 210 cm 넘게 떨어져 있다).
constexpr double DecalLightHeight = 90.0;
constexpr double DecalLightWallGap = 15.0;
constexpr double DecalLightRadius = 200.0;
constexpr double DecalLightIntensity = 100000.0;
// capture decal 대조: mip 0 필터가 보수 구 밖으로 번지는 texel 반경이다. mip 0도 GGX 표본을 낮은
// 원천 mip에서 trilinear로 읽어(UE FilterCubeMap) 꼬리가 넓다 — 실측 구 밖 최대 16.8 texel(차이
// 최대 0.0015, 6 장치 같음, 30.5절 개정 148 구현 기록)이라 20 texel이다. 그 밖은 꼬리 허용(실측의
// 두 배 남짓) 안이어야 하고, 두 배(40 texel) 밖은 bit 단위로 같아야 한다(장치마다 꼬리가 달라도
// 깨지지 않게 — 개정 149).
constexpr double CaptureDecalFilterTexels = 20.0;
constexpr double CaptureDecalExactTexels = 2.0 * CaptureDecalFilterTexels;
// 꼬리 허용은 절대 + 상대(기준 값 — half HDR 값이 크면 1 ulp가 절대 허용을 넘는다)다.
constexpr float CaptureDecalTailTolerance = 4.0e-3f;
constexpr float CaptureDecalTailRelativeTolerance = 5.0e-3f;
// 구마다 그 구만 가까운 texel 가운데 바뀐 비율 하한이다(개정 149 — 실측 0.445–0.557, 보수 구와
// 필터 여유가 decal보다 넓다). 실측의 절반 남짓이다.
constexpr float MinCaptureDecalChangedFraction = 0.25f;
// 구마다 그 구만 가까운 texel 수 하한이다(실측 7946–8979 — 배치가 바뀌어 구가 겹치면 대조가
// 공허해지지 않게, 실측의 절반 남짓).
constexpr rocks::uint32 MinCaptureOwnTexels = 4000;
// 대조 픽셀 하한(decal마다, 수신 끔 cube)이다.
constexpr rocks::uint32 MinDecalPixels = 200;
constexpr rocks::uint32 MinReceiveOffPixels = 20;
// DBuffer B의 법선 0(UE 128/255)이다.
constexpr float DBufferNormalZero = 128.0f / 255.0f;

rocks::Mat4d DecalBox(double x, double y, double z) noexcept {
    return rocks::Mat4d::FromRows(
        rocks::Vec4d(DecalHalfDepth, 0.0, 0.0, 0.0), rocks::Vec4d(0.0, DecalHalfSize, 0.0, 0.0),
        rocks::Vec4d(0.0, 0.0, DecalHalfSize, 0.0), rocks::Vec4d(x, y, z, 1.0));
}

const DecalTestSpec Specs[] = {
    {DecalTestKind::BaseColor, DecalBox(WallX, 130.0, 100.0)},
    {DecalTestKind::NormalRoughness,
     DecalBox(WallX - NormalDecalWallLocalX * DecalHalfDepth, -140.0, 110.0)},
    {DecalTestKind::Emissive, DecalBox(WallX, 130.0, -120.0)}};
static_assert(sizeof(Specs) / sizeof(Specs[0]) == DecalTestSpecCount);
// AO decal 상자 중심(벽 왼쪽 아래 — 다른 셋과 겹치지 않는다)이다.
constexpr double OcclusionDecalY = -140.0;
constexpr double OcclusionDecalZ = -120.0;
// AO 상자 안 수신 끔 cube 중심이다(상자 안 아래 모서리 쪽 — 상자 중심은 장면 E의 기운 cube
// (450, -80, -40)에 가려 카메라에 보이지 않는다).
constexpr double OcclusionReceiveOffY = -180.0;
constexpr double OcclusionReceiveOffZ = -160.0;

float HalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    const rocks::uint16 bits =
        static_cast<rocks::uint16>(bytes[index * 2] | (bytes[index * 2 + 1] << 8));
    return rocks::Float16::FromBits(bits).ToFloat();
}

rocks::uint32 U32At(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint32 value = 0;
    rocks::platform::MemoryCopy(&value, bytes.Data() + index * 4, sizeof(value));
    return value;
}

float FloatAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    float value = 0.0f;
    rocks::platform::MemoryCopy(&value, bytes.Data() + index * 4, sizeof(value));
    return value;
}

float SrgbToLinear(float encoded) noexcept {
    return encoded <= 0.04045f
               ? encoded / 12.92f
               : rocks::platform::PlatformMath::Pow((encoded + 0.055f) / 1.055f, 2.4f);
}

float LinearToSrgb(float linear) noexcept {
    return linear <= 0.0031308f
               ? linear * 12.92f
               : 1.055f * rocks::platform::PlatformMath::Pow(linear, 1.0f / 2.4f) - 0.055f;
}

int Quantize(float value, float scale) noexcept {
    const float clamped = rocks::math::Clamp(value, 0.0f, 1.0f);
    return static_cast<int>(clamped * scale + 0.5f);
}

int Distance(int left, int right) noexcept {
    return left > right ? left - right : right - left;
}

bool Same(const rocks::Array<rocks::uint8>& before, const rocks::Array<rocks::uint8>& after,
          rocks::usize offset, rocks::usize bytes) noexcept {
    return rocks::platform::MemoryCompare(before.Data() + offset, after.Data() + offset, bytes) ==
           0;
}

// 픽셀의 decal 판정이다.
enum class Coverage : rocks::uint8 {
    Outside,
    Inside,
    Uncertain
};

Coverage CoverageOf(const rocks::Vec3d& local) noexcept {
    const double extent =
        rocks::math::Max(rocks::math::Abs(local.x),
                         rocks::math::Max(rocks::math::Abs(local.y), rocks::math::Abs(local.z)));
    if (extent > 1.0 + DecalBoundaryMargin) {
        return Coverage::Outside;
    }

    return extent < 1.0 - DecalBoundaryMargin ? Coverage::Inside : Coverage::Uncertain;
}

rocks::uint32 SpecIndexOf(DecalTestKind kind) noexcept {
    for (rocks::uint32 index = 0; index < DecalTestSpecCount; ++index) {
        if (Specs[index].kind == kind) {
            return index;
        }
    }

    return DecalTestSpecCount;
}

// decal 프레임 대조의 공통 준비다(두 프레임 크기·view, decal 행렬, 법선 decal의 world 법선).
struct DecalFrameSetup {
    rocks::render::DecalTransforms transforms[DecalTestSpecCount];
    rocks::Vec3d decalNormal;
    rocks::uint32 width = 0;
};

bool PrepareDecalFrames(const DecalFrameReadback& baseline, const DecalFrameReadback& decals,
                        DecalCheck check, DecalFrameSetup& setup) noexcept {
    const rocks::render::RenderView& view = decals.view;
    const bool sameSize = baseline.view.bufferSize.x == view.bufferSize.x &&
                          baseline.view.bufferSize.y == view.bufferSize.y &&
                          baseline.color.Size() == decals.color.Size() &&
                          baseline.depth.Size() == decals.depth.Size() &&
                          baseline.stencil.Size() == decals.stencil.Size();
    check(sameSize, "the decal baseline and decal frames have the same size");
    check(baseline.view.preExposure == DecalTestPreExposure &&
              view.preExposure == DecalTestPreExposure,
          "the decal frames use the test pre-exposure");
    if (!sameSize) {
        return false;
    }

    for (rocks::uint32 index = 0; index < DecalTestSpecCount; ++index) {
        auto computed = rocks::render::ComputeDecalTransforms(Specs[index].decalToWorld, view);
        check(computed.IsOk(), "the decal test transforms are invertible");
        if (!computed) {
            return false;
        }

        setup.transforms[index] = computed.Value();
    }

    const rocks::uint32 normalIndex = SpecIndexOf(DecalTestKind::NormalRoughness);
    const rocks::Vec3d tangent(NormalDecalTangentNormal[0], NormalDecalTangentNormal[1],
                               NormalDecalTangentNormal[2]);
    setup.decalNormal =
        rocks::render::TransformDecalNormal(tangent, setup.transforms[normalIndex].invScale,
                                            setup.transforms[normalIndex].decalToTranslatedWorld);
    setup.width = static_cast<rocks::uint32>(view.bufferSize.x);
    return true;
}

// 픽셀 하나의 decal 판정(상자 번호 — 밖이면 DecalTestSpecCount, 경계 근처면 uncertain)이다.
struct DecalPixel {
    bool uncertain = false;
    rocks::uint32 inside = DecalTestSpecCount;
    float deviceZ = 0.0f;
    float fading = 0.0f;
    bool receives = false;
};

DecalPixel ClassifyDecalPixel(const DecalFrameSetup& setup, const DecalFrameReadback& decals,
                              rocks::int32 x, rocks::int32 y, rocks::usize pixel) noexcept {
    DecalPixel out;
    out.deviceZ = FloatAt(decals.depth, pixel);
    out.receives = (decals.stencil[pixel] & rocks::render::RendererStencilReceiveDecal) != 0;
    for (rocks::uint32 index = 0; out.deviceZ > 0.0f && index < DecalTestSpecCount; ++index) {
        const rocks::Vec3d local = rocks::render::SvPositionToDecalLocal(
            setup.transforms[index].svPositionToDecal, x + 0.5, y + 0.5, out.deviceZ);
        const Coverage coverage = CoverageOf(local);
        out.uncertain = out.uncertain || coverage == Coverage::Uncertain;
        if (coverage == Coverage::Inside) {
            out.inside = index;
            out.fading = rocks::render::ComputeDecalPixel(local, 1.0f).fading;
        }
    }

    return out;
}

// emissive decal 픽셀: 장면 색 차이 = emissive × pre-exposure × fading이다(GBuffer·조명은 같다).
bool EmissiveAdded(const DecalFrameReadback& baseline, const DecalFrameReadback& decals,
                   rocks::usize pixel, float fading) noexcept {
    bool ok = true;
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        const float before = HalfAt(baseline.color, pixel * 4 + channel);
        const float after = HalfAt(decals.color, pixel * 4 + channel);
        const float expected =
            before + EmissiveDecalColor[channel] * fading * decals.view.preExposure;
        const float tolerance =
            ColorRelativeTolerance * rocks::math::Max(rocks::math::Abs(after), 1.0f) +
            ColorAbsoluteTolerance;
        ok = ok && rocks::math::Abs(after - expected) <= tolerance;
    }

    return ok;
}

const char* const KindNames[DecalTestSpecCount] = {"base color", "normal and roughness",
                                                   "emissive"};

} // namespace

bool ExportDecalFrame(rocks::render::RenderGraph& graph,
                      const rocks::render::RendererSceneOutput& output, bool withAmbientOcclusion,
                      rocks::render::RenderHandle (&exported)[DecalExportCount]) noexcept {
    const rocks::render::GraphTexture textures[DecalExportCount] = {
        output.sceneColor,
        output.depth,
        output.gbufferA,
        output.gbufferB,
        output.gbufferC,
        output.dbufferA,
        output.dbufferB,
        output.dbufferC,
        withAmbientOcclusion ? output.screenAmbientOcclusion : rocks::render::GraphTexture{}};
    for (rocks::uint32 index = 0; index < DecalExportCount; ++index) {
        if (textures[index].IsNull()) {
            continue;
        }

        auto handle = graph.ExportTexture(textures[index]);
        if (!handle) {
            return false;
        }

        exported[index] = handle.Value();
    }

    return true;
}

void ReadDecalFrame(rocks::graphics::Device& device, rocks::render::RenderHandleTable& handles,
                    const rocks::render::RendererGpu& gpu,
                    const rocks::render::RenderHandle (&exported)[DecalExportCount],
                    DecalFrameReadback& out) noexcept {
    const rocks::usize pixels =
        static_cast<rocks::usize>(out.view.bufferSize.x) * out.view.bufferSize.y;
    // float 깊이 plane 해석은 D32FloatS8Uint 전제다.
    out.present = gpu.SceneDepthFormat() == rocks::graphics::PixelFormat::D32FloatS8Uint;
    if (!out.present) {
        printf("    decal readback needs D32FloatS8Uint scene depth\n");
        return;
    }

    struct Read {
        rocks::Array<rocks::uint8>* bytes;
        rocks::usize size;
        rocks::uint32 plane;
        rocks::uint32 export_;
    };
    const Read reads[] = {{&out.color, pixels * 4 * sizeof(rocks::uint16), 0, 0},
                          {&out.depth, pixels * sizeof(float), 0, 1},
                          {&out.stencil, pixels, 1, 1},
                          {&out.gbufferA, pixels * 4, 0, 2},
                          {&out.gbufferB, pixels * 4, 0, 3},
                          {&out.gbufferC, pixels * 4, 0, 4},
                          {&out.dbufferA, pixels * 4, 0, 5},
                          {&out.dbufferB, pixels * 4, 0, 6},
                          {&out.dbufferC, pixels * 4, 0, 7},
                          {&out.screenAmbientOcclusion, pixels * 4, 0, 8}};
    for (const Read& read : reads) {
        // 출력에 없던 텍스처(export하지 않은 자리)는 비워 둔다.
        if (exported[read.export_].IsNull()) {
            read.bytes->Clear();
            continue;
        }

        auto texture = handles.Texture(exported[read.export_]);
        out.present = out.present && texture && read.bytes->TryResize(read.size) &&
                      device.ReadTexture(texture.Value(), 0, read.plane, read.bytes->View()).IsOk();
    }

    if (!out.present) {
        printf("    decal frame readback failed\n");
    }
}

rocks::Span<const DecalTestSpec> DecalTestSpecs() noexcept {
    return rocks::Span<const DecalTestSpec>(Specs);
}

rocks::Mat4d DecalReceiveOffCube() noexcept {
    // base color decal 상자(y 130, z 100) 안, 벽 앞(cube mesh 한 변 100 cm × 0.2).
    const rocks::Mat4d& box = Specs[SpecIndexOf(DecalTestKind::BaseColor)].decalToWorld;
    const rocks::Vec3d center = box.GetTranslation();
    return rocks::Mat4d::FromRows(
        rocks::Vec4d(ReceiveOffCubeScale, 0.0, 0.0, 0.0),
        rocks::Vec4d(0.0, ReceiveOffCubeScale, 0.0, 0.0),
        rocks::Vec4d(0.0, 0.0, ReceiveOffCubeScale, 0.0),
        rocks::Vec4d(WallX - ReceiveOffCubeWallGap, center.y, center.z, 1.0));
}

rocks::render::RenderLightDesc DecalTestLight(DecalTestKind kind) noexcept {
    const rocks::Vec3d center = Specs[SpecIndexOf(kind)].decalToWorld.GetTranslation();
    rocks::render::RenderLightDesc desc;
    desc.position = rocks::Vec3d(WallX - DecalLightWallGap, center.y, center.z + DecalLightHeight);
    desc.attenuationRadius = DecalLightRadius;
    desc.color = rocks::Vec3d(DecalLightIntensity, DecalLightIntensity, DecalLightIntensity);
    return desc;
}

rocks::Mat4d AmbientOcclusionDecalBox() noexcept {
    return DecalBox(WallX, OcclusionDecalY, OcclusionDecalZ);
}

rocks::Mat4d AmbientOcclusionReceiveOffCube() noexcept {
    return rocks::Mat4d::FromRows(rocks::Vec4d(ReceiveOffCubeScale, 0.0, 0.0, 0.0),
                                  rocks::Vec4d(0.0, ReceiveOffCubeScale, 0.0, 0.0),
                                  rocks::Vec4d(0.0, 0.0, ReceiveOffCubeScale, 0.0),
                                  rocks::Vec4d(WallX - ReceiveOffCubeWallGap, OcclusionReceiveOffY,
                                               OcclusionReceiveOffZ, 1.0));
}

void CheckCaptureDecalFrames(const char* label, const CaptureDecalReadback& baseline,
                             const CaptureDecalReadback& decals, bool dbufferDecals,
                             DecalCheck check) noexcept {
    const rocks::usize texels =
        rocks::usize{rocks::render::CubeFaceCount} * decals.size * decals.size;
    const bool read =
        baseline.present && decals.present && decals.size != 0 && baseline.size == decals.size &&
        baseline.faces.Size() == texels * 4 * sizeof(rocks::uint16) &&
        decals.faces.Size() == baseline.faces.Size() && baseline.position.x == decals.position.x &&
        baseline.position.y == decals.position.y && baseline.position.z == decals.position.z;
    check(read, "the capture decal frames read back the recaptured cube");
    if (!read) {
        return;
    }

    // 보수 구(중심, 반지름 = √(Σ scaled 축 길이²) — DRS)와 capture 시점에서 본 반각이다.
    struct Sphere {
        rocks::Vec3d direction;
        double reach;
    };
    Sphere spheres[DecalTestSpecCount];
    for (rocks::uint32 index = 0; index < DecalTestSpecCount; ++index) {
        const rocks::Mat4d& box = Specs[index].decalToWorld;
        const double radius = rocks::math::Sqrt(box.GetScaledAxis(0).LengthSquared() +
                                                box.GetScaledAxis(1).LengthSquared() +
                                                box.GetScaledAxis(2).LengthSquared());
        const rocks::Vec3d toCenter = box.GetTranslation() - decals.position;
        const double distance = toCenter.Length();
        spheres[index].direction = toCenter * (1.0 / distance);
        spheres[index].reach = rocks::math::Asin(rocks::math::Min(1.0, radius / distance));
    }

    // face 한 변이 90°라 texel 각은 많아야 (π/2) ÷ size다.
    const double texelAngle = rocks::math::HalfPi<double> / static_cast<double>(decals.size);
    const double filterMargin = CaptureDecalFilterTexels * texelAngle;
    const double exactMargin = CaptureDecalExactTexels * texelAngle;
    rocks::uint32 nonFinite = 0;
    rocks::uint32 farChanged = 0;
    rocks::uint32 tailOver = 0;
    float tailMax = 0.0f;
    rocks::uint32 changed = 0;
    rocks::uint32 ownTexels[DecalTestSpecCount] = {};
    rocks::uint32 ownChanged[DecalTestSpecCount] = {};
    for (rocks::uint32 face = 0; face < rocks::render::CubeFaceCount; ++face) {
        for (rocks::uint32 y = 0; y < decals.size; ++y) {
            for (rocks::uint32 x = 0; x < decals.size; ++x) {
                const rocks::usize texel = (rocks::usize{face} * decals.size + y) * decals.size + x;
                const rocks::Vec2d scaled(2.0 * (x + 0.5) / decals.size - 1.0,
                                          2.0 * (y + 0.5) / decals.size - 1.0);
                const rocks::Vec3d raw = rocks::render::CubemapVector(scaled, face);
                const rocks::Vec3d direction = raw * (1.0 / raw.Length());
                // 구 밖 각(반각을 뺀 각)의 최솟값과 필터 여유 안에 드는 구다.
                double nearest = 1.0e9;
                rocks::uint32 nearCount = 0;
                rocks::uint32 nearIndex = 0;
                for (rocks::uint32 index = 0; index < DecalTestSpecCount; ++index) {
                    const double angle = rocks::math::Acos(rocks::math::Clamp(
                        rocks::Dot(spheres[index].direction, direction), -1.0, 1.0));
                    const double away = angle - spheres[index].reach;
                    nearest = rocks::math::Min(nearest, away);
                    if (away <= filterMargin) {
                        ++nearCount;
                        nearIndex = index;
                    }
                }

                bool finite = true;
                // 꼬리 허용을 넘은 채널이 있는가와 가장 큰 차이다.
                bool overTail = false;
                float difference = 0.0f;
                for (rocks::uint32 channel = 0; channel < 4; ++channel) {
                    const float after = HalfAt(decals.faces, texel * 4 + channel);
                    const float before = HalfAt(baseline.faces, texel * 4 + channel);
                    finite = finite && rocks::math::IsFinite(after);
                    const float channelDifference = rocks::math::Abs(after - before);
                    difference = rocks::math::Max(difference, channelDifference);
                    overTail = overTail ||
                               channelDifference >
                                   CaptureDecalTailTolerance +
                                       CaptureDecalTailRelativeTolerance * rocks::math::Abs(before);
                }

                nonFinite += finite ? 0u : 1u;
                const bool same = Same(baseline.faces, decals.faces, texel * 8, 8);
                changed += same ? 0u : 1u;
                if (nearCount == 1) {
                    ++ownTexels[nearIndex];
                    ownChanged[nearIndex] += same ? 0u : 1u;
                } else if (nearCount == 0) {
                    if (nearest > exactMargin) {
                        farChanged += same ? 0u : 1u;
                    } else {
                        tailOver += overTail ? 1u : 0u;
                        tailMax = rocks::math::Max(tailMax, difference);
                    }
                }
            }
        }
    }

    // decal 종류마다 그 구만 가까운 texel의 바뀐 비율을 본다(DBuffer 끔이면 base color·법선 구는
    // 바뀌지 않는다).
    bool kindsOk = true;
    for (rocks::uint32 index = 0; index < DecalTestSpecCount; ++index) {
        const bool drawn = dbufferDecals || Specs[index].kind == DecalTestKind::Emissive;
        const bool kindOk =
            ownTexels[index] >= MinCaptureOwnTexels &&
            (drawn ? static_cast<float>(ownChanged[index]) >=
                         MinCaptureDecalChangedFraction * static_cast<float>(ownTexels[index])
                   : ownChanged[index] == 0);
        kindsOk = kindsOk && kindOk;
        if (!kindOk) {
            printf("    %s capture %s decal: %u of %u texels near only this decal changed\n", label,
                   KindNames[index], ownChanged[index], ownTexels[index]);
        }
    }

    if (nonFinite != 0 || farChanged != 0 || tailOver != 0) {
        printf("    %s capture decal frame: %u texels changed, %u changed far from decals, %u over "
               "the filter tail tolerance (largest %.5f), %u non-finite\n",
               label, changed, farChanged, tailOver, tailMax, nonFinite);
    }

    check(nonFinite == 0, "the recaptured reflection capture with decals is finite");
    check(kindsOk, dbufferDecals ? "reflection capture face views draw every decal (texels near "
                                   "each decal change)"
                                 : "with DBuffer decals off reflection capture face views draw "
                                   "only the emissive decal");
    check(tailOver == 0, "reflection capture texels just outside the decal filter reach stay "
                         "within the filter tail tolerance");
    check(farChanged == 0, "reflection capture texels far from every decal are bit-identical "
                           "to the capture without decals");
}

namespace {

// 바뀐 픽셀이 decal 픽셀의 비율 하한 이상인가다(픽셀이 하한보다 적으면 거짓).
bool ChangedEnough(rocks::uint32 changed, rocks::uint32 pixels) noexcept {
    return pixels >= MinDecalPixels &&
           static_cast<float>(changed) >= MinDecalChangedFraction * static_cast<float>(pixels);
}

} // namespace

void CheckDecalFrames(const char* label, const DecalFrameReadback& baseline,
                      const DecalFrameReadback& decals, DecalCheck check) noexcept {
    check(baseline.present && decals.present, "the decal frames are read back");
    if (!baseline.present || !decals.present) {
        return;
    }

    DecalFrameSetup setup;
    if (!PrepareDecalFrames(baseline, decals, check, setup)) {
        return;
    }

    const rocks::render::RenderView& view = decals.view;
    const float encodedNormal[3] = {static_cast<float>(setup.decalNormal.x) * 0.5f + 0.5f,
                                    static_cast<float>(setup.decalNormal.y) * 0.5f + 0.5f,
                                    static_cast<float>(setup.decalNormal.z) * 0.5f + 0.5f};
    rocks::uint32 unchangedMismatches = 0;
    rocks::uint32 depthStencilMismatches = 0;
    rocks::uint32 kindPixels[DecalTestSpecCount] = {};
    rocks::uint32 kindMismatches[DecalTestSpecCount] = {};
    rocks::uint32 fadedPixels = 0;
    rocks::uint32 receiveOff = 0;
    rocks::uint32 uncertain = 0;
    // 진단: 깊이가 있는 픽셀, 수신 bit 픽셀, decal 상자 안 픽셀(수신 무관)이다(실패 때 출력).
    rocks::uint32 covered = 0;
    rocks::uint32 receiving = 0;
    rocks::uint32 insideAny[DecalTestSpecCount] = {};
    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize pixel =
                static_cast<rocks::usize>(y) * setup.width + static_cast<rocks::usize>(x);
            // decal pass는 깊이·스텐실을 쓰지 않는다(읽기 전용 attachment).
            depthStencilMismatches += Same(baseline.depth, decals.depth, pixel * 4, 4) &&
                                              baseline.stencil[pixel] == decals.stencil[pixel]
                                          ? 0u
                                          : 1u;
            const DecalPixel classified = ClassifyDecalPixel(setup, decals, x, y, pixel);
            if (classified.uncertain) {
                ++uncertain;
                continue;
            }

            const rocks::uint32 inside = classified.inside;
            covered += classified.deviceZ > 0.0f ? 1u : 0u;
            receiving += classified.receives ? 1u : 0u;
            if (inside < DecalTestSpecCount) {
                ++insideAny[inside];
                receiveOff += classified.receives ? 0u : 1u;
            }

            const bool sameA = Same(baseline.gbufferA, decals.gbufferA, pixel * 4, 4);
            const bool sameB = Same(baseline.gbufferB, decals.gbufferB, pixel * 4, 4);
            const bool sameC = Same(baseline.gbufferC, decals.gbufferC, pixel * 4, 4);
            const bool sameColor = Same(baseline.color, decals.color, pixel * 8, 8);
            if (inside == DecalTestSpecCount || !classified.receives) {
                unchangedMismatches += sameA && sameB && sameC && sameColor ? 0u : 1u;
                continue;
            }

            ++kindPixels[inside];
            const float fading = classified.fading;
            fadedPixels += fading < 1.0f ? 1u : 0u;
            bool ok = true;
            const DecalTestKind kind = Specs[inside].kind;
            if (kind == DecalTestKind::BaseColor) {
                // NoNormal 모드: C rgb = lerp(dst, src, α)(sRGB 대상 — 블렌드는 선형), C a·A·B
                // 그대로.
                const float alpha = BaseColorDecalOpacity * fading;
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    const float dst = SrgbToLinear(baseline.gbufferC[pixel * 4 + channel] / 255.0f);
                    const float blended =
                        dst * (1.0f - alpha) + BaseColorDecalColor[channel] * alpha;
                    const int expected = Quantize(LinearToSrgb(blended), 255.0f);
                    ok = ok &&
                         Distance(expected, decals.gbufferC[pixel * 4 + channel]) <= ByteTolerance;
                }

                ok = ok && sameA && sameB &&
                     baseline.gbufferC[pixel * 4 + 3] == decals.gbufferC[pixel * 4 + 3];
            } else if (kind == DecalTestKind::NormalRoughness) {
                // GBuffer 모드: A rgb(10비트) = lerp(dst, n × 0.5 + 0.5, α), B rgb = lerp(dst,
                // (metallic, specular, roughness), α), 알파·C 그대로.
                const float alpha = fading;
                const rocks::uint32 before = U32At(baseline.gbufferA, pixel);
                const rocks::uint32 after = U32At(decals.gbufferA, pixel);
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    const float dst =
                        static_cast<float>((before >> (channel * 10)) & 0x3FFu) / 1023.0f;
                    const int expected =
                        Quantize(dst * (1.0f - alpha) + encodedNormal[channel] * alpha, 1023.0f);
                    ok = ok && Distance(expected, static_cast<int>((after >> (channel * 10)) &
                                                                   0x3FFu)) <= TenBitTolerance;
                    const float dstB = baseline.gbufferB[pixel * 4 + channel] / 255.0f;
                    const int expectedB = Quantize(
                        dstB * (1.0f - alpha) + NormalDecalSurface[channel] * alpha, 255.0f);
                    ok = ok &&
                         Distance(expectedB, decals.gbufferB[pixel * 4 + channel]) <= ByteTolerance;
                }

                ok = ok && (before >> 30) == (after >> 30) &&
                     baseline.gbufferB[pixel * 4 + 3] == decals.gbufferB[pixel * 4 + 3] && sameC;
            } else {
                ok = sameA && sameB && sameC && EmissiveAdded(baseline, decals, pixel, fading);
            }

            kindMismatches[inside] += ok ? 0u : 1u;
        }
    }

    bool kindsOk = true;
    for (rocks::uint32 index = 0; index < DecalTestSpecCount; ++index) {
        const bool kindOk = kindMismatches[index] == 0 && kindPixels[index] >= MinDecalPixels;
        kindsOk = kindsOk && kindOk;
        if (!kindOk) {
            printf("    %s %s decal: %u of %u pixels differ from the CPU blend\n", label,
                   KindNames[index], kindMismatches[index], kindPixels[index]);
        }
    }

    if (!kindsOk) {
        printf("    %s decal coverage: %u covered, %u receiving, inside %u/%u/%u, %u faded\n",
               label, covered, receiving, insideAny[0], insideAny[1], insideAny[2], fadedPixels);
    }

    if (unchangedMismatches != 0 || receiveOff < MinReceiveOffPixels ||
        depthStencilMismatches != 0) {
        printf("    %s decal frame: %u pixels outside decals changed, %u depth or stencil "
               "changed, %u receive-off pixels, %u uncertain\n",
               label, unchangedMismatches, depthStencilMismatches, receiveOff, uncertain);
    }

    const rocks::uint32 baseColor = SpecIndexOf(DecalTestKind::BaseColor);
    const rocks::uint32 normal = SpecIndexOf(DecalTestKind::NormalRoughness);
    const rocks::uint32 emissive = SpecIndexOf(DecalTestKind::Emissive);
    check(kindPixels[baseColor] >= MinDecalPixels && kindMismatches[baseColor] == 0,
          "a base color decal blends GBuffer C like the CPU reference");
    check(kindPixels[normal] >= MinDecalPixels && kindMismatches[normal] == 0,
          "a normal and roughness decal blends GBuffer A and B like the CPU reference");
    check(fadedPixels >= MinDecalPixels, "the depth-end decal fade is exercised");
    check(kindPixels[emissive] >= MinDecalPixels && kindMismatches[emissive] == 0,
          "an emissive decal adds emissive x pre-exposure to the scene color before lighting");
    check(unchangedMismatches == 0,
          "pixels outside decals and on receive-off instances are bit-identical to the baseline");
    check(depthStencilMismatches == 0, "decal passes leave scene depth and stencil unchanged");
    check(receiveOff >= MinReceiveOffPixels,
          "the receive-off instance covers pixels inside a decal box");
}

void CheckForwardDecalFrames(const char* label, const DecalFrameReadback& baseline,
                             const DecalFrameReadback& decals,
                             const DecalFrameReadback& deferredBaseline,
                             const DecalFrameReadback& deferredDecals, bool dbufferDecals,
                             DecalCheck check) noexcept {
    check(baseline.present && decals.present && deferredBaseline.present && deferredDecals.present,
          "the Forward+ decal frames are read back");
    if (!baseline.present || !decals.present || !deferredBaseline.present ||
        !deferredDecals.present) {
        return;
    }

    DecalFrameSetup setup;
    if (!PrepareDecalFrames(baseline, decals, check, setup)) {
        return;
    }

    const rocks::render::RenderView& view = decals.view;
    const rocks::usize pixels = static_cast<rocks::usize>(view.bufferSize.x) * view.bufferSize.y;
    const bool dbufferRead = decals.dbufferA.Size() == pixels * 4 &&
                             decals.dbufferB.Size() == pixels * 4 &&
                             decals.dbufferC.Size() == pixels * 4;
    // 경로 대조는 같은 카메라·같은 크기의 Deferred view 픽셀이다.
    const bool pathComparable = deferredDecals.view.bufferSize.x == view.bufferSize.x &&
                                deferredDecals.view.bufferSize.y == view.bufferSize.y &&
                                deferredDecals.view.viewRectMin.x == view.viewRectMin.x &&
                                deferredDecals.view.viewRectMin.y == view.viewRectMin.y &&
                                deferredBaseline.color.Size() == decals.color.Size() &&
                                deferredDecals.color.Size() == decals.color.Size();
    // render.dbuffer 끔(30.5절 개정 148)이면 DBuffer가 없고 base color·법선 decal을 그리지 않는다.
    check(dbufferRead == dbufferDecals,
          dbufferDecals ? "the Forward+ decal frame has DBuffer textures"
                        : "with DBuffer decals off the Forward+ decal frame has no DBuffer");
    check(pathComparable, "the Forward+ and Deferred decal views have the same pixels");
    if (dbufferRead != dbufferDecals || !pathComparable) {
        return;
    }

    const float encodedNormal[3] = {
        static_cast<float>(setup.decalNormal.x) * 0.5f + DBufferNormalZero,
        static_cast<float>(setup.decalNormal.y) * 0.5f + DBufferNormalZero,
        static_cast<float>(setup.decalNormal.z) * 0.5f + DBufferNormalZero};
    const int normalZero = Quantize(DBufferNormalZero, 255.0f);
    rocks::uint32 unchangedMismatches = 0;
    rocks::uint32 depthStencilMismatches = 0;
    rocks::uint32 dbufferPixels[DecalTestSpecCount + 1] = {};
    rocks::uint32 dbufferMismatches[DecalTestSpecCount + 1] = {};
    rocks::uint32 kindPixels[DecalTestSpecCount] = {};
    rocks::uint32 kindChanged[DecalTestSpecCount] = {};
    rocks::uint32 kindStrong[DecalTestSpecCount] = {};
    rocks::uint32 kindMismatches[DecalTestSpecCount] = {};
    rocks::uint32 receiveOff = 0;
    rocks::uint32 uncertain = 0;
    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize pixel =
                static_cast<rocks::usize>(y) * setup.width + static_cast<rocks::usize>(x);
            depthStencilMismatches += Same(baseline.depth, decals.depth, pixel * 4, 4) &&
                                              baseline.stencil[pixel] == decals.stencil[pixel]
                                          ? 0u
                                          : 1u;
            const DecalPixel classified = ClassifyDecalPixel(setup, decals, x, y, pixel);
            if (classified.uncertain) {
                ++uncertain;
                continue;
            }

            const rocks::uint32 inside = classified.inside;
            // DBuffer(스텐실을 보지 않는다 — 수신 끔 인스턴스에도 쓴다): 블렌드 RGB = Src × α +
            // Dst × (1 − α), A = Dst × (1 − α), 쓰지 않는 대상은 clear 값 그대로다.
            int expected[3][4] = {
                {0, 0, 0, 255}, {normalZero, normalZero, normalZero, 255}, {0, 0, 0, 255}};
            const DecalTestKind kind =
                inside < DecalTestSpecCount ? Specs[inside].kind : DecalTestKind::Emissive;
            if (kind == DecalTestKind::BaseColor) {
                const float alpha = BaseColorDecalOpacity * classified.fading;
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    expected[0][channel] =
                        Quantize(LinearToSrgb(BaseColorDecalColor[channel] * alpha), 255.0f);
                }

                expected[0][3] = Quantize(1.0f - alpha, 255.0f);
            } else if (kind == DecalTestKind::NormalRoughness) {
                const float alpha = classified.fading;
                for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                    expected[1][channel] = Quantize(encodedNormal[channel] * alpha +
                                                        DBufferNormalZero * (1.0f - alpha),
                                                    255.0f);
                    expected[2][channel] = Quantize(NormalDecalSurface[channel] * alpha, 255.0f);
                }

                expected[1][3] = Quantize(1.0f - alpha, 255.0f);
                expected[2][3] = Quantize(1.0f - alpha, 255.0f);
            }

            const rocks::Array<rocks::uint8>* dbuffers[3] = {&decals.dbufferA, &decals.dbufferB,
                                                             &decals.dbufferC};
            bool dbufferOk = true;
            for (rocks::uint32 target = 0; dbufferDecals && target < 3; ++target) {
                for (rocks::uint32 channel = 0; channel < 4; ++channel) {
                    dbufferOk = dbufferOk &&
                                Distance(expected[target][channel],
                                         (*dbuffers[target])[pixel * 4 + channel]) <= ByteTolerance;
                }
            }

            ++dbufferPixels[inside];
            dbufferMismatches[inside] += dbufferOk ? 0u : 1u;
            if (inside < DecalTestSpecCount) {
                receiveOff += classified.receives ? 0u : 1u;
            }

            const bool sameColor = Same(baseline.color, decals.color, pixel * 8, 8);
            if (inside == DecalTestSpecCount || !classified.receives) {
                unchangedMismatches += sameColor ? 0u : 1u;
                continue;
            }

            ++kindPixels[inside];
            if (kind == DecalTestKind::Emissive) {
                kindMismatches[inside] +=
                    EmissiveAdded(baseline, decals, pixel, classified.fading) ? 0u : 1u;
                continue;
            }

            if (!dbufferDecals) {
                // DBuffer 끔: base color·법선 decal은 그리지 않아 장면 색이 기준 그대로다.
                kindMismatches[inside] += sameColor ? 0u : 1u;
                continue;
            }

            // base pass 적용: 장면 색 변화량(decal − 기준)이 Deferred 경로(GBuffer decal)의
            // 변화량과 경로 허용(채널 8/255 + 두 프레임 큰 값의 2%) 안이다(decal 하나의 선형
            // 블렌드는 두 경로가 같다 — 저장 양자화 차이만). 변화는 DecalChangeThreshold보다 커야
            // 센다.
            bool pathOk = true;
            bool changed = false;
            bool strong = false;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                const float forwardBefore = HalfAt(baseline.color, pixel * 4 + channel);
                const float forwardAfter = HalfAt(decals.color, pixel * 4 + channel);
                const float deferredDelta = HalfAt(deferredDecals.color, pixel * 4 + channel) -
                                            HalfAt(deferredBaseline.color, pixel * 4 + channel);
                const float forwardDelta = forwardAfter - forwardBefore;
                const float tolerance =
                    PathTolerance +
                    PathRelativeTolerance * rocks::math::Max(rocks::math::Abs(forwardBefore),
                                                             rocks::math::Abs(forwardAfter));
                pathOk = pathOk && rocks::math::Abs(forwardDelta - deferredDelta) <= tolerance;
                changed = changed || rocks::math::Abs(forwardDelta) > DecalChangeThreshold;
                strong = strong ||
                         rocks::math::Abs(deferredDelta) > StrongDecalToleranceScale * tolerance;
            }

            kindChanged[inside] += changed ? 1u : 0u;
            kindStrong[inside] += strong ? 1u : 0u;
            kindMismatches[inside] += pathOk ? 0u : 1u;
        }
    }

    bool dbufferOk = dbufferMismatches[DecalTestSpecCount] == 0;
    for (rocks::uint32 index = 0; index <= DecalTestSpecCount; ++index) {
        if (dbufferMismatches[index] != 0) {
            printf("    %s Forward+ DBuffer %s: %u of %u pixels differ from the CPU blend\n", label,
                   index < DecalTestSpecCount ? KindNames[index] : "outside decals",
                   dbufferMismatches[index], dbufferPixels[index]);
        }

        dbufferOk = dbufferOk && dbufferMismatches[index] == 0;
    }

    for (rocks::uint32 index = 0; index < DecalTestSpecCount; ++index) {
        const bool weak = dbufferDecals && Specs[index].kind != DecalTestKind::Emissive &&
                          kindStrong[index] < MinStrongDecalPixels;
        if (kindMismatches[index] != 0 || kindPixels[index] < MinDecalPixels || weak) {
            printf("    %s Forward+ %s decal: %u of %u pixels differ, %u changed, %u strong\n",
                   label, KindNames[index], kindMismatches[index], kindPixels[index],
                   kindChanged[index], kindStrong[index]);
        }
    }

    if (unchangedMismatches != 0 || receiveOff < MinReceiveOffPixels ||
        depthStencilMismatches != 0) {
        printf("    %s Forward+ decal frame: %u pixels outside decals changed, %u depth or "
               "stencil changed, %u receive-off pixels, %u uncertain\n",
               label, unchangedMismatches, depthStencilMismatches, receiveOff, uncertain);
    }

    const rocks::uint32 baseColor = SpecIndexOf(DecalTestKind::BaseColor);
    const rocks::uint32 normal = SpecIndexOf(DecalTestKind::NormalRoughness);
    const rocks::uint32 emissive = SpecIndexOf(DecalTestKind::Emissive);
    if (dbufferDecals) {
        check(dbufferOk && dbufferPixels[baseColor] >= MinDecalPixels &&
                  dbufferPixels[normal] >= MinDecalPixels,
              "Forward+ DBuffer decals blend DBuffer A, B and C like the CPU reference");
        check(kindPixels[baseColor] >= MinDecalPixels && kindMismatches[baseColor] == 0 &&
                  ChangedEnough(kindChanged[baseColor], kindPixels[baseColor]) &&
                  kindStrong[baseColor] >= MinStrongDecalPixels,
              "the Forward+ base pass applies a base color DBuffer decal like the Deferred path");
        check(kindPixels[normal] >= MinDecalPixels && kindMismatches[normal] == 0 &&
                  ChangedEnough(kindChanged[normal], kindPixels[normal]) &&
                  kindStrong[normal] >= MinStrongDecalPixels,
              "the Forward+ base pass applies a normal and roughness DBuffer decal like the "
              "Deferred path");
    } else {
        check(kindPixels[baseColor] >= MinDecalPixels && kindMismatches[baseColor] == 0 &&
                  kindPixels[normal] >= MinDecalPixels && kindMismatches[normal] == 0,
              "with DBuffer decals off Forward+ base color and normal decal pixels are "
              "bit-identical to the baseline");
    }

    check(kindPixels[emissive] >= MinDecalPixels && kindMismatches[emissive] == 0,
          "a Forward+ emissive decal adds emissive x pre-exposure after the base pass");
    check(unchangedMismatches == 0, "Forward+ pixels outside decals and on receive-off instances "
                                    "are bit-identical to the baseline");
    check(depthStencilMismatches == 0,
          "Forward+ decal frames keep the scene depth and stencil of the baseline");
    check(receiveOff >= MinReceiveOffPixels,
          "the receive-off instance covers Forward+ pixels inside a decal box");
}

void CheckAmbientOcclusionDecalFrames(const char* label, const DecalFrameReadback& baseline,
                                      const DecalFrameReadback& decals,
                                      const DecalFrameReadback& forwardBaseline,
                                      const DecalFrameReadback& forwardDecals,
                                      DecalCheck check) noexcept {
    check(baseline.present && decals.present && forwardBaseline.present && forwardDecals.present,
          "the ambient occlusion decal frames are read back");
    if (!baseline.present || !decals.present || !forwardBaseline.present ||
        !forwardDecals.present) {
        return;
    }

    DecalFrameSetup setup;
    if (!PrepareDecalFrames(baseline, decals, check, setup)) {
        return;
    }

    const rocks::render::RenderView& view = decals.view;
    const rocks::usize pixels = static_cast<rocks::usize>(view.bufferSize.x) * view.bufferSize.y;
    const bool aoRead = baseline.screenAmbientOcclusion.Size() == pixels * 4 &&
                        decals.screenAmbientOcclusion.Size() == pixels * 4;
    check(aoRead, "the ambient occlusion decal frames have Deferred screen AO");
    auto computed = rocks::render::ComputeDecalTransforms(AmbientOcclusionDecalBox(), view);
    check(computed.IsOk(), "the ambient occlusion decal transform is invertible");
    if (!aoRead || !computed) {
        return;
    }

    const rocks::render::DecalTransforms& transforms = computed.Value();
    rocks::uint32 depthStencilMismatches = 0;
    rocks::uint32 unchangedMismatches = 0;
    rocks::uint32 aoPixels = 0;
    rocks::uint32 aoMismatches = 0;
    rocks::uint32 brighter = 0;
    rocks::uint32 changed = 0;
    rocks::uint32 uncertain = 0;
    rocks::uint32 receiveOff = 0;
    for (rocks::int32 y = view.viewRectMin.y; y < view.viewRectMin.y + view.renderSize.y; ++y) {
        for (rocks::int32 x = view.viewRectMin.x; x < view.viewRectMin.x + view.renderSize.x; ++x) {
            const rocks::usize pixel =
                static_cast<rocks::usize>(y) * setup.width + static_cast<rocks::usize>(x);
            depthStencilMismatches += Same(baseline.depth, decals.depth, pixel * 4, 4) &&
                                              baseline.stencil[pixel] == decals.stencil[pixel]
                                          ? 0u
                                          : 1u;
            const float deviceZ = FloatAt(decals.depth, pixel);
            const bool receives =
                (decals.stencil[pixel] & rocks::render::RendererStencilReceiveDecal) != 0;
            Coverage coverage = Coverage::Outside;
            rocks::Vec3d local;
            if (deviceZ > 0.0f) {
                local = rocks::render::SvPositionToDecalLocal(transforms.svPositionToDecal, x + 0.5,
                                                              y + 0.5, deviceZ);
                coverage = CoverageOf(local);
            }

            if (coverage == Coverage::Uncertain) {
                ++uncertain;
                continue;
            }

            const bool sameAo =
                Same(baseline.screenAmbientOcclusion, decals.screenAmbientOcclusion, pixel * 4, 4);
            const bool sameColor = Same(baseline.color, decals.color, pixel * 8, 8);
            if (coverage == Coverage::Outside || !receives) {
                // 상자 안 수신 끔(둘째 cube — 개정 148)은 AO stage 스텐실이 거른다.
                receiveOff += coverage == Coverage::Outside ? 0u : 1u;
                unchangedMismatches += sameAo && sameColor ? 0u : 1u;
                continue;
            }

            // AO 대상: R = Dst × lerp(1, AO, opacity × fading)(G·B·A는 쓰기 mask 밖)이다.
            ++aoPixels;
            const float fading = rocks::render::ComputeDecalPixel(local, 1.0f).fading;
            const float source = 1.0f + (OcclusionDecalAmbientOcclusion - 1.0f) * fading;
            const int expected =
                Quantize(baseline.screenAmbientOcclusion[pixel * 4] / 255.0f * source, 255.0f);
            const bool aoOk =
                Distance(expected, decals.screenAmbientOcclusion[pixel * 4]) <= ByteTolerance &&
                Same(baseline.screenAmbientOcclusion, decals.screenAmbientOcclusion, pixel * 4 + 1,
                     3);
            aoMismatches += aoOk ? 0u : 1u;
            // 조명이 화면 AO를 읽는다(가려짐은 밝게 하지 않는다).
            changed += sameColor ? 0u : 1u;
            for (rocks::uint32 channel = 0; channel < 3; ++channel) {
                const float before = HalfAt(baseline.color, pixel * 4 + channel);
                const float after = HalfAt(decals.color, pixel * 4 + channel);
                brighter += after > before + ColorRelativeTolerance * rocks::math::Abs(before) +
                                        ColorAbsoluteTolerance
                                ? 1u
                                : 0u;
            }
        }
    }

    // Forward+는 AO decal을 그리지 않는다(UE forward에 AO stage가 없다).
    const rocks::render::RenderView& forwardView = forwardDecals.view;
    const bool forwardComparable = forwardBaseline.color.Size() == forwardDecals.color.Size() &&
                                   forwardBaseline.view.bufferSize.x == forwardView.bufferSize.x &&
                                   forwardBaseline.view.bufferSize.y == forwardView.bufferSize.y;
    rocks::uint32 forwardMismatches = 0;
    const rocks::usize forwardWidth = static_cast<rocks::usize>(forwardView.bufferSize.x);
    for (rocks::int32 y = forwardView.viewRectMin.y;
         forwardComparable && y < forwardView.viewRectMin.y + forwardView.renderSize.y; ++y) {
        for (rocks::int32 x = forwardView.viewRectMin.x;
             x < forwardView.viewRectMin.x + forwardView.renderSize.x; ++x) {
            const rocks::usize pixel =
                static_cast<rocks::usize>(y) * forwardWidth + static_cast<rocks::usize>(x);
            forwardMismatches +=
                Same(forwardBaseline.color, forwardDecals.color, pixel * 8, 8) ? 0u : 1u;
        }
    }

    if (aoMismatches != 0 || aoPixels < MinDecalPixels || unchangedMismatches != 0 ||
        brighter != 0 || changed < MinDecalPixels || depthStencilMismatches != 0 ||
        forwardMismatches != 0 || receiveOff < MinReceiveOffPixels) {
        printf("    %s AO decal: %u of %u pixels differ from the CPU blend, %u changed color, %u "
               "brighter channels, %u outside changed, %u depth or stencil changed, %u "
               "uncertain, %u Forward+ pixels changed, %u receive-off pixels\n",
               label, aoMismatches, aoPixels, changed, brighter, unchangedMismatches,
               depthStencilMismatches, uncertain, forwardMismatches, receiveOff);
    }

    check(receiveOff >= MinReceiveOffPixels,
          "the receive-off instance covers pixels inside the ambient occlusion decal box");

    check(aoPixels >= MinDecalPixels && aoMismatches == 0,
          "an ambient occlusion decal multiplies the Deferred screen AO like the CPU reference");
    check(unchangedMismatches == 0, "screen AO and scene color outside the ambient occlusion decal "
                                    "are bit-identical to the baseline");
    check(changed >= MinDecalPixels && brighter == 0,
          "Deferred lighting reads the decal-modified screen AO and only darkens");
    check(depthStencilMismatches == 0,
          "the ambient occlusion decal pass leaves scene depth and stencil unchanged");
    check(forwardComparable && forwardMismatches == 0,
          "Forward+ views draw no ambient occlusion decals");
}

} // namespace sandbox
