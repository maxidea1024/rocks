#include "../Private/RendererDecalConstants.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <Renderer/DecalRendering.h>
#include <Renderer/ReflectionCapture.h>
#include <Renderer/RenderView.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <TestSupport/Test.h>

// decal 규칙·CPU 참조 시험이다(Docs/Design/Renderer 30.5절 RS7d1b2 — UE DRC·DRS·PDD·DBS·DD). 블렌드
// 상태는 UE 표(DecalRenderingCommon.cpp)의 항목을 옮겨 적어 대조한다.
using namespace rocks;
using namespace rocks::render;
namespace decal_rendering_tests_file {

namespace {

using graphics::BlendFactor;
using graphics::ColorTargetBlend;
using graphics::ColorWriteMask;

constexpr uint8 BaseColor = material::MaterialDecalWriteBaseColor;
constexpr uint8 Normal = material::MaterialDecalWriteNormal;
constexpr uint8 Roughness = material::MaterialDecalWriteRoughness;
constexpr uint8 Emissive = material::MaterialDecalWriteEmissive;
constexpr uint8 Occlusion = material::MaterialDecalWriteAmbientOcclusion;

constexpr uint8 Bit(DecalRenderStage stage) noexcept {
    return static_cast<uint8>(1u << static_cast<uint32>(stage));
}

constexpr ColorWriteMask Rgb = ColorWriteMask::Red | ColorWriteMask::Green | ColorWriteMask::Blue;

// UE TStaticBlendState 한 대상(쓰기 mask, 색 src·dst, 알파 src·dst — 식은 모두 Add)이다.
struct UeTarget {
    ColorWriteMask mask;
    BlendFactor source;
    BlendFactor destination;
    BlendFactor sourceAlpha;
    BlendFactor destinationAlpha;
};

constexpr UeTarget None{ColorWriteMask::None, BlendFactor::Zero, BlendFactor::One,
                        BlendFactor::Zero, BlendFactor::One};

bool Matches(const ColorTargetBlend& actual, const UeTarget& expected) noexcept {
    return actual.enable && actual.writeMask == expected.mask &&
           actual.sourceColor == expected.source &&
           actual.destinationColor == expected.destination &&
           actual.colorOperation == graphics::BlendOperation::Add &&
           actual.sourceAlpha == expected.sourceAlpha &&
           actual.destinationAlpha == expected.destinationAlpha &&
           actual.alphaOperation == graphics::BlendOperation::Add;
}

bool StatesMatch(const DecalBlendDesc& desc, DecalRenderStage stage,
                 Span<const UeTarget> expected) noexcept {
    ColorTargetBlend out[DecalMaxRenderTargets];
    const DecalRenderTargetMode mode = DecalRenderTargetModeOf(desc, stage);
    const uint32 count = DecalBlendStates(desc, stage, mode, out);
    if (count != expected.Size()) {
        return false;
    }

    for (uint32 target = 0; target < count; ++target) {
        if (!Matches(out[target], expected[target])) {
            return false;
        }
    }

    return true;
}

bool Near(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

ViewDesc PerspectiveView() noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1920, 1080);
    desc.bufferSize = IntVec2(1920, 1080);
    return desc;
}

// scale (x, y, z)·위치 origin인 decal 행렬이다.
Mat4d DecalMatrix(const Vec3d& scale, const Vec3d& origin) noexcept {
    return Mat4d::FromRows(Vec4d(scale.x, 0.0, 0.0, 0.0), Vec4d(0.0, scale.y, 0.0, 0.0),
                           Vec4d(0.0, 0.0, scale.z, 0.0), Vec4d(origin.x, origin.y, origin.z, 1.0));
}

} // namespace

// 블렌드 desc(UE FinalizeBlendDesc): 블렌드 제한, DBuffer Modulate, AlphaComposite 법선, stage.
TEST(DecalRendering_BlendDesc) {
    DecalBlendDesc desc = ComputeDecalBlendDesc(BlendMode::Opaque, BaseColor, DecalPath::GBuffer);
    CHECK(desc.blendMode == BlendMode::Translucent);
    CHECK(desc.renderStageMask == Bit(DecalRenderStage::BeforeLighting));
    CHECK(DecalBaseRenderStage(desc) == DecalRenderStage::BeforeLighting);

    CHECK(ComputeDecalBlendDesc(BlendMode::Additive, BaseColor, DecalPath::GBuffer).blendMode ==
          BlendMode::Translucent);
    CHECK(ComputeDecalBlendDesc(BlendMode::TranslucentColoredTransmittance, BaseColor,
                                DecalPath::GBuffer)
              .blendMode == BlendMode::TranslucentColoredTransmittance);
    CHECK(ComputeDecalBlendDesc(BlendMode::Modulate, BaseColor, DecalPath::GBuffer).blendMode ==
          BlendMode::Modulate);
    CHECK(ComputeDecalBlendDesc(BlendMode::Modulate, BaseColor, DecalPath::DBuffer).blendMode ==
          BlendMode::Translucent);

    desc = ComputeDecalBlendDesc(BlendMode::AlphaComposite, BaseColor | Normal, DecalPath::GBuffer);
    CHECK(desc.blendMode == BlendMode::AlphaComposite);
    CHECK(!desc.writeNormal);
    CHECK(DecalRenderTargetModeOf(desc, DecalRenderStage::BeforeLighting) ==
          DecalRenderTargetMode::SceneColorAndGBufferNoNormal);

    // Forward+(DBuffer): 표면 속성은 BeforeBasePass, emissive는 Emissive stage도.
    desc = ComputeDecalBlendDesc(BlendMode::Translucent, BaseColor | Emissive, DecalPath::DBuffer);
    CHECK(desc.renderStageMask ==
          (Bit(DecalRenderStage::BeforeBasePass) | Bit(DecalRenderStage::Emissive)));
    CHECK(DecalBaseRenderStage(desc) == DecalRenderStage::BeforeBasePass);
    // emissive만이면 UE처럼 BeforeLighting 비트도 갖는다(Forward+는 그리지 않는다).
    desc = ComputeDecalBlendDesc(BlendMode::Translucent, Emissive, DecalPath::DBuffer);
    CHECK(desc.renderStageMask ==
          (Bit(DecalRenderStage::BeforeLighting) | Bit(DecalRenderStage::Emissive)));
    // Deferred emissive는 BeforeLighting 하나다.
    desc = ComputeDecalBlendDesc(BlendMode::Translucent, Emissive, DecalPath::GBuffer);
    CHECK(desc.renderStageMask == Bit(DecalRenderStage::BeforeLighting));
    // AO만: AO stage만이고 기본 stage는 없다.
    desc = ComputeDecalBlendDesc(BlendMode::Translucent, Occlusion, DecalPath::GBuffer);
    CHECK(desc.renderStageMask == Bit(DecalRenderStage::AmbientOcclusion));
    CHECK(DecalBaseRenderStage(desc) == DecalRenderStage::None);
    CHECK(DecalStageCompatible(desc, DecalRenderStage::AmbientOcclusion));
    CHECK(!DecalStageCompatible(desc, DecalRenderStage::None));
    // 아무것도 쓰지 않으면 stage가 없다.
    CHECK(ComputeDecalBlendDesc(BlendMode::Translucent, 0, DecalPath::GBuffer).renderStageMask ==
          0);

    // packed 배치는 UE FDecalBlendDesc와 같다(블렌드 0–7, stage 8–15, 쓰기 16–20).
    desc = ComputeDecalBlendDesc(BlendMode::Modulate, BaseColor | Normal | Occlusion,
                                 DecalPath::GBuffer);
    CHECK(PackDecalBlendDesc(desc) == (static_cast<uint32>(BlendMode::Modulate) |
                                       (static_cast<uint32>(Bit(DecalRenderStage::BeforeLighting) |
                                                            Bit(DecalRenderStage::AmbientOcclusion))
                                        << 8) |
                                       (1u << 16) | (1u << 17) | (1u << 20)));
}

// 대상 모드·수·쓰기 mask(UE GetRenderTargetMode·Count·WriteMask).
TEST(DecalRendering_TargetsAndWriteMask) {
    const DecalBlendDesc all = ComputeDecalBlendDesc(
        BlendMode::Translucent, BaseColor | Normal | Roughness | Emissive | Occlusion,
        DecalPath::GBuffer);
    CHECK(DecalRenderTargetModeOf(all, DecalRenderStage::BeforeLighting) ==
          DecalRenderTargetMode::SceneColorAndGBuffer);
    CHECK(DecalRenderTargetWriteMask(all, DecalRenderStage::BeforeLighting,
                                     DecalRenderTargetMode::SceneColorAndGBuffer) == 15);
    CHECK(DecalRenderTargetModeOf(all, DecalRenderStage::AmbientOcclusion) ==
          DecalRenderTargetMode::AmbientOcclusion);
    CHECK(DecalRenderTargetWriteMask(all, DecalRenderStage::AmbientOcclusion,
                                     DecalRenderTargetMode::AmbientOcclusion) == 1);

    const DecalBlendDesc rough =
        ComputeDecalBlendDesc(BlendMode::Translucent, Roughness | Emissive, DecalPath::GBuffer);
    CHECK(DecalRenderTargetModeOf(rough, DecalRenderStage::BeforeLighting) ==
          DecalRenderTargetMode::SceneColorAndGBufferNoNormal);
    CHECK(DecalRenderTargetWriteMask(rough, DecalRenderStage::BeforeLighting,
                                     DecalRenderTargetMode::SceneColorAndGBufferNoNormal) == 3);

    const DecalBlendDesc dbuffer = ComputeDecalBlendDesc(
        BlendMode::Translucent, BaseColor | Roughness | Emissive, DecalPath::DBuffer);
    CHECK(DecalRenderTargetModeOf(dbuffer, DecalRenderStage::BeforeBasePass) ==
          DecalRenderTargetMode::DBuffer);
    CHECK(DecalRenderTargetWriteMask(dbuffer, DecalRenderStage::BeforeBasePass,
                                     DecalRenderTargetMode::DBuffer) == 5);
    CHECK(DecalRenderTargetModeOf(dbuffer, DecalRenderStage::Emissive) ==
          DecalRenderTargetMode::SceneColor);
    CHECK(DecalRenderTargetWriteMask(dbuffer, DecalRenderStage::Emissive,
                                     DecalRenderTargetMode::SceneColor) == 1);
    CHECK(DecalRenderTargetModeOf(dbuffer, DecalRenderStage::None) == DecalRenderTargetMode::None);

    CHECK(DecalRenderTargetCount(DecalRenderTargetMode::DBuffer) == 3);
    CHECK(DecalRenderTargetCount(DecalRenderTargetMode::SceneColorAndGBuffer) == 4);
    CHECK(DecalRenderTargetCount(DecalRenderTargetMode::SceneColorAndGBufferNoNormal) == 3);
    CHECK(DecalRenderTargetCount(DecalRenderTargetMode::SceneColor) == 1);
    CHECK(DecalRenderTargetCount(DecalRenderTargetMode::AmbientOcclusion) == 1);
    CHECK(DecalRenderTargetCount(DecalRenderTargetMode::None) == 0);
}

// 블렌드 상태(UE GetDecalBlendState 표 항목을 옮겨 적은 것).
TEST(DecalRendering_BlendStatesMatchUeTable) {
    const UeTarget translucentDBuffer{ColorWriteMask::All, BlendFactor::SourceAlpha,
                                      BlendFactor::InverseSourceAlpha, BlendFactor::Zero,
                                      BlendFactor::InverseSourceAlpha};
    const UeTarget compositeDBuffer{ColorWriteMask::All, BlendFactor::One,
                                    BlendFactor::InverseSourceAlpha, BlendFactor::Zero,
                                    BlendFactor::InverseSourceAlpha};
    const UeTarget emissive{Rgb, BlendFactor::SourceAlpha, BlendFactor::One, BlendFactor::Zero,
                            BlendFactor::One};
    const UeTarget lerp{Rgb, BlendFactor::SourceAlpha, BlendFactor::InverseSourceAlpha,
                        BlendFactor::Zero, BlendFactor::One};
    const UeTarget premultiplied{Rgb, BlendFactor::One, BlendFactor::InverseSourceAlpha,
                                 BlendFactor::Zero, BlendFactor::One};
    const UeTarget modulate{Rgb, BlendFactor::DestinationColor, BlendFactor::InverseSourceAlpha,
                            BlendFactor::Zero, BlendFactor::One};

    // DBuffer Translucent case 5(BaseColor·Roughness).
    const UeTarget dbuffer5[] = {translucentDBuffer, None, translucentDBuffer};
    CHECK(StatesMatch(
        ComputeDecalBlendDesc(BlendMode::Translucent, BaseColor | Roughness, DecalPath::DBuffer),
        DecalRenderStage::BeforeBasePass, dbuffer5));
    // DBuffer AlphaComposite case 4(Roughness).
    const UeTarget dbuffer4[] = {None, None, compositeDBuffer};
    CHECK(
        StatesMatch(ComputeDecalBlendDesc(BlendMode::AlphaComposite, Roughness, DecalPath::DBuffer),
                    DecalRenderStage::BeforeBasePass, dbuffer4));
    // GBuffer Translucent case 15.
    const UeTarget gbuffer15[] = {emissive, lerp, lerp, lerp};
    CHECK(StatesMatch(ComputeDecalBlendDesc(BlendMode::Translucent,
                                            BaseColor | Normal | Roughness | Emissive,
                                            DecalPath::GBuffer),
                      DecalRenderStage::BeforeLighting, gbuffer15));
    // GBuffer Modulate case 11(Emissive·Normal·BaseColor).
    const UeTarget gbuffer11[] = {emissive, lerp, None, modulate};
    CHECK(StatesMatch(ComputeDecalBlendDesc(BlendMode::Modulate, BaseColor | Emissive | Normal,
                                            DecalPath::GBuffer),
                      DecalRenderStage::BeforeLighting, gbuffer11));
    // AlphaComposite는 법선을 버려 NoNormal case 7이다.
    const UeTarget noNormalComposite7[] = {emissive, premultiplied, premultiplied};
    CHECK(StatesMatch(ComputeDecalBlendDesc(BlendMode::AlphaComposite,
                                            BaseColor | Roughness | Emissive | Normal,
                                            DecalPath::GBuffer),
                      DecalRenderStage::BeforeLighting, noNormalComposite7));
    // DBuffer AlphaComposite case 1·5.
    const UeTarget dbufferComposite1[] = {compositeDBuffer, None, None};
    CHECK(StatesMatch(
        ComputeDecalBlendDesc(BlendMode::AlphaComposite, BaseColor | Normal, DecalPath::DBuffer),
        DecalRenderStage::BeforeBasePass, dbufferComposite1));
    const UeTarget dbufferComposite5[] = {compositeDBuffer, None, compositeDBuffer};
    CHECK(StatesMatch(
        ComputeDecalBlendDesc(BlendMode::AlphaComposite, BaseColor | Roughness, DecalPath::DBuffer),
        DecalRenderStage::BeforeBasePass, dbufferComposite5));
    // NoNormal Translucent case 1(emissive만)·5(emissive·base color).
    const UeTarget noNormalTranslucent1[] = {emissive, None, None};
    CHECK(StatesMatch(ComputeDecalBlendDesc(BlendMode::Translucent, Emissive, DecalPath::GBuffer),
                      DecalRenderStage::BeforeLighting, noNormalTranslucent1));
    const UeTarget noNormalTranslucent5[] = {emissive, None, lerp};
    CHECK(StatesMatch(
        ComputeDecalBlendDesc(BlendMode::Translucent, Emissive | BaseColor, DecalPath::GBuffer),
        DecalRenderStage::BeforeLighting, noNormalTranslucent5));
    // NoNormal Modulate case 6.
    const UeTarget noNormalModulate6[] = {None, lerp, modulate};
    CHECK(StatesMatch(
        ComputeDecalBlendDesc(BlendMode::Modulate, BaseColor | Roughness, DecalPath::GBuffer),
        DecalRenderStage::BeforeLighting, noNormalModulate6));
    // SceneColor(Emissive stage)와 AO.
    const UeTarget sceneColor[] = {
        {Rgb, BlendFactor::SourceAlpha, BlendFactor::One, BlendFactor::One, BlendFactor::Zero}};
    CHECK(StatesMatch(
        ComputeDecalBlendDesc(BlendMode::Translucent, BaseColor | Emissive, DecalPath::DBuffer),
        DecalRenderStage::Emissive, sceneColor));
    const UeTarget occlusion[] = {{ColorWriteMask::Red, BlendFactor::DestinationColor,
                                   BlendFactor::Zero, BlendFactor::One, BlendFactor::Zero}};
    CHECK(StatesMatch(ComputeDecalBlendDesc(BlendMode::Translucent, Occlusion, DecalPath::GBuffer),
                      DecalRenderStage::AmbientOcclusion, occlusion));

    // 표에 없는 조합(UE ensure): 쓰는 대상 없음, DBuffer AlphaComposite 법선, 작은 out.
    ColorTargetBlend out[DecalMaxRenderTargets];
    const DecalBlendDesc empty =
        ComputeDecalBlendDesc(BlendMode::Translucent, 0, DecalPath::GBuffer);
    CHECK(DecalBlendStates(empty, DecalRenderStage::BeforeLighting,
                           DecalRenderTargetMode::SceneColorAndGBuffer, out) == 0);
    DecalBlendDesc forced;
    forced.blendMode = BlendMode::AlphaComposite;
    forced.writeNormal = true;
    CHECK(DecalBlendStates(forced, DecalRenderStage::BeforeBasePass, DecalRenderTargetMode::DBuffer,
                           out) == 0);
    const DecalBlendDesc full = ComputeDecalBlendDesc(
        BlendMode::Translucent, BaseColor | Normal | Roughness | Emissive, DecalPath::GBuffer);
    CHECK(DecalBlendStates(full, DecalRenderStage::BeforeLighting,
                           DecalRenderTargetMode::SceneColorAndGBuffer,
                           Span<ColorTargetBlend>(out, 3)) == 0);
}

// 정렬(UE SortDecalList): sortOrder → 법선 먼저 → packed 내림차순 → 머티리얼·decal 내림차순.
TEST(DecalRendering_SortOrder) {
    DecalSortKey a;
    DecalSortKey b;
    a.desc = ComputeDecalBlendDesc(BlendMode::Translucent, BaseColor, DecalPath::GBuffer);
    b.desc = a.desc;
    a.sortOrder = -1;
    CHECK(DecalSortsBefore(a, b));
    CHECK(!DecalSortsBefore(b, a));
    a.sortOrder = 0;
    a.desc = ComputeDecalBlendDesc(BlendMode::Translucent, Normal, DecalPath::GBuffer);
    CHECK(DecalSortsBefore(a, b));
    a.desc = ComputeDecalBlendDesc(BlendMode::Modulate, BaseColor, DecalPath::GBuffer);
    CHECK(PackDecalBlendDesc(a.desc) > PackDecalBlendDesc(b.desc));
    CHECK(DecalSortsBefore(a, b));
    a.desc = b.desc;
    a.material = 3;
    b.material = 2;
    CHECK(DecalSortsBefore(a, b));
    b.material = 3;
    a.decal = 7;
    b.decal = 9;
    CHECK(DecalSortsBefore(b, a));
    CHECK(!DecalSortsBefore(a, b));
    CHECK(!DecalSortsBefore(a, a));
    // 단계마다 반대 방향은 거짓이다(strict weak ordering).
    a.decal = b.decal;
    a.material = 4;
    CHECK(DecalSortsBefore(a, b) && !DecalSortsBefore(b, a));
    a.material = b.material;
    a.desc = ComputeDecalBlendDesc(BlendMode::Modulate, BaseColor, DecalPath::GBuffer);
    CHECK(DecalSortsBefore(a, b) && !DecalSortsBefore(b, a));
    a.desc = ComputeDecalBlendDesc(BlendMode::Translucent, Normal, DecalPath::GBuffer);
    CHECK(DecalSortsBefore(a, b) && !DecalSortsBefore(b, a));
}

// 가시성·화면 크기 fade(UE BuildVisibleDecalList·CalculateDecalFadeAlpha)와 수명 alpha.
TEST(DecalRendering_VisibilityAndFade) {
    const RenderView view = MakeRenderView(PerspectiveView()).Value();
    RenderDecalDesc decal;
    decal.decalToWorld = DecalMatrix(Vec3d(50.0, 100.0, 200.0), Vec3d(1000.0, 0.0, 0.0));
    decal.fadeScreenSize = 0.0f;
    DecalVisibility visibility = ComputeDecalVisibility(decal, view);
    CHECK(visibility.visible);
    CHECK(Near(visibility.conservativeRadius,
               math::Sqrt(50.0 * 50.0 + 100.0 * 100.0 + 200.0 * 200.0), 1e-9));
    CHECK(visibility.fadeAlpha == 1.0f);

    // 카메라 뒤·숨김·반지름 아주 작음은 보이지 않는다.
    RenderDecalDesc behind = decal;
    behind.decalToWorld = DecalMatrix(Vec3d(50.0, 50.0, 50.0), Vec3d(-1000.0, 0.0, 0.0));
    CHECK(!ComputeDecalVisibility(behind, view).visible);
    RenderDecalDesc hidden = decal;
    hidden.visible = false;
    CHECK(!ComputeDecalVisibility(hidden, view).visible);
    RenderDecalDesc tiny = decal;
    tiny.decalToWorld = DecalMatrix(Vec3d(1e-10, 1e-10, 1e-10), Vec3d(1000.0, 0.0, 0.0));
    CHECK(!ComputeDecalVisibility(tiny, view).visible);

    // fade 식: 화면 크기 = 최대 축 ÷ 거리, 계수 = fadeScreenSize × (2 ÷ M00 ÷ 폭) × 600.
    decal.fadeScreenSize = 0.01f;
    const double coefficient = 0.01 * (2.0 / view.viewToClip.m[0] / 1920.0) * 600.0;
    const double expected =
        math::Clamp((200.0 / 1000.0 - coefficient) / (coefficient * 0.5), 0.0, 1.0);
    visibility = ComputeDecalVisibility(decal, view);
    CHECK(Near(visibility.fadeAlpha, expected, 1e-5));
    // 중간값: 최대 축(200 — 보수 반지름 229가 아니다) ÷ 거리 25600 = 1.25 × 계수라 alpha
    // 0.5다(×600·×0.5 range·폭을 빠뜨리면 어긋난다).
    RenderDecalDesc middle = decal;
    middle.decalToWorld = DecalMatrix(Vec3d(50.0, 100.0, 200.0), Vec3d(25600.0, 0.0, 0.0));
    const double middleExpected = (200.0 / 25600.0 - coefficient) / (coefficient * 0.5);
    CHECK(Near(middleExpected, 0.5, 1e-9));
    CHECK(Near(ComputeDecalVisibility(middle, view).fadeAlpha, middleExpected, 1e-4));
    // 멀어지면 fade alpha가 0이 되어 버린다.
    RenderDecalDesc far = decal;
    far.decalToWorld = DecalMatrix(Vec3d(1.0, 1.0, 1.0), Vec3d(100000.0, 0.0, 0.0));
    CHECK(ComputeDecalFadeAlpha(0.01f, far.decalToWorld, view.cameraLocation, view.viewToClip.m[0],
                                1920, 1.0f) == 0.0f);
    CHECK(!ComputeDecalVisibility(far, view).visible);

    // 수명: fading 거짓이면 기본값(늘 1), 지속 0은 UE 기본, time 0은 1.
    RenderDecalDesc lifetime = decal;
    CHECK(ComputeDecalLifetimeAlpha(ComputeDecalFadeParameters(lifetime), 5.0f) == 1.0f);
    lifetime.fading = true;
    lifetime.fadeOutSpawnTime = 10.0;
    lifetime.fadeInSpawnTime = 10.0;
    lifetime.fadeStartDelay = 2.0f;
    lifetime.fadeDuration = 4.0f;
    lifetime.fadeInStartDelay = 1.0f;
    lifetime.fadeInDuration = 2.0f;
    const DecalFadeParameters fade = ComputeDecalFadeParameters(lifetime);
    CHECK(fade.invFadeDuration == 0.25f);
    CHECK(fade.fadeStartDelayNormalized == 16.0f * 0.25f);
    CHECK(fade.invFadeInDuration == 0.5f);
    CHECK(fade.fadeInStartDelayNormalized == 11.0f * -0.5f);
    CHECK(ComputeDecalLifetimeAlpha(fade, 10.5f) == 0.0f);
    CHECK(ComputeDecalLifetimeAlpha(fade, 12.0f) == 0.5f);
    // 13초: 페이드인 끝(1)·페이드아웃 1초째(0.75)의 min이다.
    CHECK(ComputeDecalLifetimeAlpha(fade, 13.0f) == 0.75f);
    CHECK(ComputeDecalLifetimeAlpha(fade, 14.0f) == 0.5f);
    CHECK(ComputeDecalLifetimeAlpha(fade, 17.0f) == 0.0f);
    CHECK(ComputeDecalLifetimeAlpha(fade, 0.0f) == 1.0f);
    // 시작 시각은 방향마다 따로다: 나타난 지 오래된 decal에 사라지기를 걸어도 다시 나타나지 않는다.
    RenderDecalDesc restarted = lifetime;
    restarted.fadeOutSpawnTime = 30.0;
    const DecalFadeParameters again = ComputeDecalFadeParameters(restarted);
    CHECK(ComputeDecalLifetimeAlpha(again, 30.5f) == 1.0f);
    CHECK(ComputeDecalLifetimeAlpha(again, 34.0f) == 0.5f);
    // 음수 지연은 이미 그만큼 지난 상태다: 지연 −1, 지속 4면 0.75에서 시작해 3초에 끝난다.
    RenderDecalDesc late = lifetime;
    late.fadeInDuration = 0.0;
    late.fadeStartDelay = -1.0;
    const DecalFadeParameters lateFade = ComputeDecalFadeParameters(late);
    CHECK(ComputeDecalLifetimeAlpha(lateFade, 10.0f) == 0.75f);
    CHECK(ComputeDecalLifetimeAlpha(lateFade, 13.0f) == 0.0f);
    lifetime.fadeDuration = 0.0f;
    lifetime.fadeInDuration = 0.0f;
    const DecalFadeParameters none = ComputeDecalFadeParameters(lifetime);
    CHECK(none.invFadeDuration == -1.0f);
    CHECK(none.fadeStartDelayNormalized == 1.0f);
    CHECK(none.invFadeInDuration == 1.0f);
    CHECK(none.fadeInStartDelayNormalized == 0.0f);
}

// SvPositionToDecal 왕복: decal 점 → clip → 픽셀·device z → decal 점, 픽셀 식, 래스터 판정.
TEST(DecalRendering_SvPositionRoundTripAndRaster) {
    ViewDesc desc = PerspectiveView();
    desc.viewRectMin = IntVec2(32, 16);
    desc.bufferSize = IntVec2(2048, 1152);
    auto made = MakeRenderView(desc);
    REQUIRE(made);
    const RenderView view = made.Value();
    const Mat4d decalToWorld = DecalMatrix(Vec3d(50.0, 100.0, 80.0), Vec3d(1000.0, 30.0, -20.0));
    const auto transforms = ComputeDecalTransforms(decalToWorld, view);
    REQUIRE(transforms);
    const Vec3d points[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, -1.0, 1.0), Vec3d(-0.5, 0.25, -0.75)};
    for (const Vec3d& point : points) {
        const Vec4d clip = Vec4d(point.x, point.y, point.z, 1.0) * transforms.Value().decalToClip;
        const double ndcX = clip.x / clip.w;
        const double ndcY = clip.y / clip.w;
        const double pixelX = (ndcX * 0.5 + 0.5) * 1920.0 + 32.0;
        const double pixelY = (0.5 - ndcY * 0.5) * 1080.0 + 16.0;
        const Vec3d back = SvPositionToDecalLocal(transforms.Value().svPositionToDecal, pixelX,
                                                  pixelY, clip.z / clip.w);
        CHECK(Near(back.x, point.x, 1e-6) && Near(back.y, point.y, 1e-6) &&
              Near(back.z, point.z, 1e-6));
    }

    CHECK(Near(transforms.Value().invScale.x, 1.0 / 50.0, 1e-12));
    CHECK(Near(transforms.Value().invScale.z, 1.0 / 80.0, 1e-12));
    CHECK(Near(transforms.Value().orientation.x, 1.0, 1e-12));
    CHECK(!ComputeDecalTransforms(DecalMatrix(Vec3d(0.0, 1.0, 1.0), Vec3d()), view));

    // 픽셀 식: 중심은 UV 0.5·fading = fadeAlpha, 투영축 끝은 fading 0, 3/4 지점은 4 − 4 × 0.5 = 2
    // → 1.
    const DecalPixel center = ComputeDecalPixel(Vec3d(0.0, 0.0, 0.0), 0.5f);
    CHECK(center.u == 0.5f && center.v == 0.5f && center.fading == 0.5f);
    CHECK(ComputeDecalPixel(Vec3d(1.0, 0.0, 0.0), 1.0f).fading == 0.0f);
    CHECK(ComputeDecalPixel(Vec3d(0.5, 0.0, 0.0), 1.0f).fading == 1.0f);
    const DecalPixel corner = ComputeDecalPixel(Vec3d(0.0, -1.0, 1.0), 1.0f);
    CHECK(corner.u == 1.0f && corner.v == 0.0f);

    // 래스터: 밖은 뒷면 제거(감김 기준 CCW 제거 — UE CM_CCW)·깊이 검사, 안은 CW 제거·깊이 없음.
    // 음수 scale·view 반전은 감김을 뒤집는다.
    DecalRasterState state = ComputeDecalRasterState(decalToWorld, 150.0, view, false);
    CHECK(!state.inside && state.depthTest && state.cull == graphics::CullMode::Front);
    state = ComputeDecalRasterState(decalToWorld, 2000.0, view, false);
    CHECK(state.inside && !state.depthTest && state.cull == graphics::CullMode::Back);
    state = ComputeDecalRasterState(decalToWorld, 2000.0, view, true);
    CHECK(state.cull == graphics::CullMode::Front);
    const Mat4d mirrored = DecalMatrix(Vec3d(-50.0, 100.0, 80.0), Vec3d(1000.0, 30.0, -20.0));
    CHECK(ComputeDecalRasterState(mirrored, 150.0, view, false).cull == graphics::CullMode::Back);
    // 눈이 반지름 × 1.05 + near × 2 경계 바로 안·밖이다(거리 ≈ 1000.65, near 10).
    const double distance = decalToWorld.GetTranslation().Length();
    CHECK(
        ComputeDecalRasterState(decalToWorld, (distance - 20.0) / 1.05 + 1e-6, view, false).inside);
    CHECK(!ComputeDecalRasterState(decalToWorld, (distance - 20.0) / 1.05 - 1e-6, view, false)
               .inside);
}

// view 감김 반전(30.5절 개정 148 — UE bReverseCulling = WorldToView 행렬식 < 0): 일반 view와
// capture face 여섯 view(UE CalcCubeFaceViewRotationMatrix — right = up × dir)는 반전이 아니고, 한
// 축을 뒤집은 거울 view는 반전이며 그때 decal 래스터 감김이 뒤집힌다.
TEST(DecalRendering_ViewReverseCulling) {
    const RenderView view = MakeRenderView(PerspectiveView()).Value();
    CHECK(!ViewReverseCulling(view));
    ViewDesc face = PerspectiveView();
    face.horizontalFov = math::HalfPi<double>;
    face.renderSize = IntVec2(64, 64);
    face.bufferSize = face.renderSize;
    face.outputSize = face.renderSize;
    for (uint32 index = 0; index < ReflectionCaptureFaceCount; ++index) {
        auto made = MakeRenderView(face, ReflectionCaptureFaceRotation(index));
        REQUIRE(made);
        CHECK(!ViewReverseCulling(made.Value()));
    }

    // 행 벡터 회전 행렬의 view x 열(오른쪽)을 뒤집는다(행렬식 −1).
    const Mat4d mirror = ReflectionCaptureFaceRotation(0) * Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0));
    auto mirrored = MakeRenderView(face, mirror);
    REQUIRE(mirrored);
    CHECK(ViewReverseCulling(mirrored.Value()));
    const Mat4d decalToWorld = DecalMatrix(Vec3d(50.0, 100.0, 80.0), Vec3d(1000.0, 30.0, -20.0));
    CHECK(ComputeDecalRasterState(decalToWorld, 150.0, mirrored.Value(),
                                  ViewReverseCulling(mirrored.Value()))
              .cull == graphics::CullMode::Back);
    CHECK(ComputeDecalRasterState(decalToWorld, 150.0, view, ViewReverseCulling(view)).cull ==
          graphics::CullMode::Front);
}

// 법선 변환(UE MT:4225–4237)과 DBuffer 인코딩·블렌드·적용(UE DBS).
TEST(DecalRendering_NormalAndDBuffer) {
    const Mat4d decalToWorld = DecalMatrix(Vec3d(2.0, 4.0, 8.0), Vec3d(5.0, 0.0, 0.0));
    const Vec3d invScale(0.5, 0.25, 0.125);
    // tangent +Z는 decal −X(투영 방향의 반대)다.
    const Vec3d up = TransformDecalNormal(Vec3d(0.0, 0.0, 1.0), invScale, decalToWorld);
    CHECK(Near(up.x, -1.0, 1e-12) && Near(up.y, 0.0, 1e-12) && Near(up.z, 0.0, 1e-12));
    // 축 scale은 상쇄된다(n.x → decal Z, n.y → decal Y).
    const Vec3d tilted = TransformDecalNormal(Vec3d(1.0, 1.0, 0.0), invScale, decalToWorld);
    CHECK(Near(tilted.y, math::Sqrt(0.5), 1e-12) && Near(tilted.z, math::Sqrt(0.5), 1e-12));

    // decal 하나를 DBuffer clear 값에 블렌드한다: RGB = Src × α + Dst × (1 − α), A = Dst × (1 − α).
    const float alpha = 0.75f;
    const Vec3 decalColor(0.2f, 0.4f, 0.6f);
    const Vec3 decalNormal(0.0f, 0.6f, 0.8f);
    const DBufferTexels source =
        EncodeDBuffer(decalColor, decalNormal, 0.9f, 0.3f, 0.1f, Vec3(alpha, alpha, alpha));
    CHECK(source.b.x == 128.0f / 255.0f && source.a.w == alpha && source.c.z == 0.1f);
    const auto blend = [alpha](const Vec4& src, const Vec4& dst) noexcept {
        return Vec4(src.x * alpha + dst.x * (1.0f - alpha), src.y * alpha + dst.y * (1.0f - alpha),
                    src.z * alpha + dst.z * (1.0f - alpha), dst.w * (1.0f - alpha));
    };
    constexpr float Half = 128.0f / 255.0f;
    DBufferTexels blended;
    blended.a = blend(source.a, Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    blended.b = blend(source.b, Vec4(Half, Half, Half, 1.0f));
    blended.c = blend(source.c, Vec4(0.0f, 0.0f, 0.0f, 1.0f));

    DBufferSurface surface;
    surface.baseColor = Vec3(1.0f, 1.0f, 1.0f);
    surface.subsurfaceColor = Vec3(1.0f, 1.0f, 1.0f);
    surface.worldNormal = Vec3(0.0f, 0.0f, 1.0f);
    surface.roughness = 0.5f;
    surface.metallic = 0.0f;
    surface.specular = 0.5f;
    DBufferSurface all = surface;
    ApplyDBuffer(blended,
                 material::MaterialDecalResponseColor | material::MaterialDecalResponseNormal |
                     material::MaterialDecalResponseRoughness,
                 all);
    // 하나의 decal은 lerp(표면, decal, α)다(법선은 정규화).
    CHECK(Near(all.baseColor.x, 1.0 * 0.25 + 0.2 * 0.75, 1e-6));
    CHECK(Near(all.subsurfaceColor.y, 0.25, 1e-6));
    CHECK(Near(all.roughness, 0.5 * 0.25 + 0.1 * 0.75, 1e-6));
    CHECK(Near(all.metallic, 0.9 * 0.75, 1e-6));
    CHECK(Near(all.specular, 0.5 * 0.25 + 0.3 * 0.75, 1e-6));
    const Vec3 mixed(0.0f, 0.6f * 0.75f, 0.25f + 0.8f * 0.75f);
    const float length = mixed.Length();
    CHECK(Near(all.worldNormal.y, mixed.y / length, 1e-5) &&
          Near(all.worldNormal.z, mixed.z / length, 1e-5));
    // 응답 비트가 없는 속성은 그대로다.
    DBufferSurface colorOnly = surface;
    ApplyDBuffer(blended, material::MaterialDecalResponseColor, colorOnly);
    CHECK(colorOnly.roughness == 0.5f && colorOnly.worldNormal.z == 1.0f);
    DBufferSurface noneApplied = surface;
    ApplyDBuffer(blended, 0, noneApplied);
    CHECK(noneApplied.baseColor.x == 1.0f);
}

// view의 DBuffer stage 판정(prepass 강제 — 30.5절 RS7d3)과 대상 블렌드 동일 판정(독립 블렌드가
// 필요한가)이다.
TEST(DecalRendering_ViewStageAndUniformBlend) {
    const auto viewDecal = [](BlendMode blend, uint8 writes, DecalPath path) noexcept {
        ViewDecal decal;
        decal.desc = ComputeDecalBlendDesc(blend, writes, path);
        return decal;
    };
    CHECK(!ViewHasDecalStage(Span<const ViewDecal>(), DecalRenderStage::BeforeBasePass));
    // Forward+ emissive만이면 DBuffer가 없다(prepass를 강제하지 않는다).
    ViewDecal decals[] = {viewDecal(BlendMode::Translucent, BaseColor, DecalPath::GBuffer),
                          viewDecal(BlendMode::Translucent, Emissive, DecalPath::DBuffer),
                          viewDecal(BlendMode::Translucent, Roughness, DecalPath::DBuffer)};
    CHECK(!ViewHasDecalStage(Span<const ViewDecal>(decals, 2), DecalRenderStage::BeforeBasePass));
    CHECK(ViewHasDecalStage(Span<const ViewDecal>(decals, 2), DecalRenderStage::Emissive));
    CHECK(ViewHasDecalStage(Span<const ViewDecal>(decals, 3), DecalRenderStage::BeforeBasePass));
    CHECK(!ViewHasDecalStage(Span<const ViewDecal>(decals, 3), DecalRenderStage::AmbientOcclusion));

    const auto uniform = [](const DecalBlendDesc& desc, DecalRenderStage stage) noexcept {
        const DecalRenderTargetMode mode = DecalRenderTargetModeOf(desc, stage);
        ColorTargetBlend blends[DecalMaxRenderTargets];
        const uint32 count = DecalBlendStates(
            desc, stage, mode, Span<ColorTargetBlend>(blends, DecalMaxRenderTargets));
        return count != 0 && DecalBlendStatesUniform(Span<const ColorTargetBlend>(blends, count));
    };
    CHECK(DecalBlendStatesUniform(Span<const ColorTargetBlend>()));
    // DBuffer 셋을 모두 쓰면 대상 상태가 같고, base color만이면 B·C 쓰기 mask가 None이라 다르다.
    CHECK(uniform(ComputeDecalBlendDesc(BlendMode::Translucent, BaseColor | Normal | Roughness,
                                        DecalPath::DBuffer),
                  DecalRenderStage::BeforeBasePass));
    CHECK(!uniform(ComputeDecalBlendDesc(BlendMode::Translucent, BaseColor, DecalPath::DBuffer),
                   DecalRenderStage::BeforeBasePass));
    // GBuffer 모드는 장면 색(가산)과 GBuffer(lerp)가 다르다.
    CHECK(!uniform(ComputeDecalBlendDesc(BlendMode::Translucent, BaseColor | Normal | Emissive,
                                         DecalPath::GBuffer),
                   DecalRenderStage::BeforeLighting));
    // Emissive stage는 대상 하나다.
    CHECK(uniform(ComputeDecalBlendDesc(BlendMode::Translucent, Emissive, DecalPath::DBuffer),
                  DecalRenderStage::Emissive));
}

// 셰이더 타입 거르기(RendererShaders stage 판정 — 생성 원문 전처리와 같은 규칙)가 C++ desc의
// stage와 같다(블렌드 모드 넷 × 쓰기 32 × 두 경로).
TEST(DecalRendering_ShaderTypeStagesMatchDesc) {
    const BlendMode blends[] = {BlendMode::Translucent, BlendMode::AlphaComposite,
                                BlendMode::Modulate,    BlendMode::Opaque,
                                BlendMode::Additive,    BlendMode::TranslucentColoredTransmittance};
    for (const BlendMode blend : blends) {
        for (uint32 writes = 0; writes <= material::MaterialDecalWriteMask; ++writes) {
            material::MaterialShaderTraitsFixed traits;
            traits.domain = MaterialDomain::DeferredDecal;
            traits.blendMode = blend;
            traits.decalWrites = static_cast<uint8>(writes);
            const DecalBlendDesc deferred =
                ComputeDecalBlendDesc(blend, traits.decalWrites, DecalPath::GBuffer);
            const DecalBlendDesc forward =
                ComputeDecalBlendDesc(blend, traits.decalWrites, DecalPath::DBuffer);
            CHECK(DeferredDecalPassNeeded(traits) ==
                  DecalStageCompatible(deferred, DecalRenderStage::BeforeLighting));
            CHECK(DecalAmbientOcclusionPassNeeded(traits) ==
                  DecalStageCompatible(deferred, DecalRenderStage::AmbientOcclusion));
            CHECK(DBufferDecalPassNeeded(traits) ==
                  DecalStageCompatible(forward, DecalRenderStage::BeforeBasePass));
            CHECK(DecalEmissivePassNeeded(traits) ==
                  DecalStageCompatible(forward, DecalRenderStage::Emissive));
            // 표면 영역은 decal stage가 없다.
            traits.domain = MaterialDomain::Surface;
            CHECK(!DeferredDecalPassNeeded(traits) && !DBufferDecalPassNeeded(traits) &&
                  !DecalEmissivePassNeeded(traits) && !DecalAmbientOcclusionPassNeeded(traits));
        }
    }
}

// 겹친 데칼은 번호로 가상 텍스처의 피드백을 적을 칸을 나눈다(Docs/Design/VirtualTexture 7.8절).
TEST(DecalRendering_ConstantsCarryTheDecalNumber) {
    ViewDecal decal;
    decal.id = RenderDecalId{SlotHandle{41, 3}};
    decal.fadeAlpha = 0.5f;
    decal.lifetimeAlpha = 0.25f;
    decal.transforms.decalToTranslatedWorld = Mat4d::Identity();
    const DecalConstants constants = MakeDecalConstants(decal, RenderView{});
    CHECK(constants.decalParams.x == 0.5f && constants.decalParams.y == 0.25f);
    CHECK(constants.decalParams.z == 41.0f);
}

} // namespace decal_rendering_tests_file
