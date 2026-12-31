#include "MaterialSceneTargetDraw.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Memory/FrameArena.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderTargetDraw.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>

#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

using graphics::PixelFormat;

// 가로와 세로가 달라야 축을 바꾼 것이 드러난다.
constexpr uint32 TargetWidth = 24;
constexpr uint32 TargetHeight = 10;
constexpr uint32 ChainSize = 16;
constexpr uint32 ChainMips = 5;
constexpr uint32 ScreenSize = 8;
constexpr int32 TargetViewSize = 64;
constexpr uint32 TargetViewCount = 2;

// make_target_draw.py의 상수다.
constexpr double DrawColor[3] = {0.6, 0.3, 0.1};
constexpr double DrawOpacity = 0.25;
constexpr double DrawUiOpacity = 0.5;
constexpr double DrawTransmittance[3] = {0.9, 0.6, 0.3};
constexpr double DrawBright = 1.0e6;
constexpr double DrawFresnelBase = 0.25;
constexpr double DrawOffsetPixels = 8.0;
constexpr double DrawScale = 1.0 / 32.0;
// 16 bit float 대상에서 자르는 값이다.
constexpr double DrawMaxHalf = 65504.0;

// 그리기 전에 지운 값이다. 0도 1도 아니어야 블렌드 식이 갈린다.
constexpr double ClearedColor[4] = {0.4, 0.2, 0.1, 0.5};
// 마지막 프레임에 화면이 읽는 대상을 지우는 값이다.
constexpr double ScreenColor[4] = {0.1, 0.7, 0.2, 1.0};
// 늦게 잇는 텍스처의 하나뿐인 픽셀이다.
constexpr uint8 LatePixel[4] = {51, 102, 204, 255};

// 값의 허용 차이다: 절대값 + 기대값 비례(16 bit float의 간격보다 크다). 8 bit는 반올림 한 칸
// 반이다.
constexpr double TargetAbsoluteTolerance = 0.002;
constexpr double TargetRelativeTolerance = 0.001;
constexpr double TargetByteTolerance = 1.5 / 255.0;

// 결과를 기다리는 횟수와 간격이다(장치가 끝낸 뒤라 대개 첫 번에 온다).
constexpr uint32 TargetWaitAttempts = 200;
constexpr uint32 TargetWaitMilliseconds = 5;

// 머티리얼의 그림 파라미터에 넣는 것이다.
enum class TargetImage : uint8 {
    None,
    Late,
    Chain,
    OwnTarget,
    Screen
};

// 렌더러에 더하는 머티리얼이다. 값이 렌더러 id의 slot이다.
enum class TargetUse : uint32 {
    Values,
    Constant,
    ImageLate,
    ImageChainMip0,
    ImageChainMip1,
    ImageOwnTarget,
    Translucent,
    Additive,
    Modulate,
    AlphaComposite,
    AlphaHoldout,
    Masked,
    Thin,
    Transmittance,
    ColoredTransmittance,
    Slab,
    Bright,
    BrightTranslucent,
    BrightAdditive,
    BrightModulate,
    Time,
    View,
    Offset,
    Object,
    UiChannels,
    UiAdditive,
    UiModulate,
    UiAlphaComposite,
    UiAlphaHoldout,
    UiMasked,
    UiBright,
    UiTime,
    // 화면의 plane이다.
    Screen,
    EngineDefault,
    Count
};

struct TargetUseDesc {
    const char* path;
    TargetImage image;
};

constexpr uint32 TargetUseCount = static_cast<uint32>(TargetUse::Count);
// TargetUse 순이다. 엔진 기본 머티리얼은 부르는 쪽이 준다.
constexpr TargetUseDesc TargetUses[] = {
    {"/Game/TargetDraw/M_TargetValues", TargetImage::None},
    {"/Game/TargetDraw/M_TargetConstant", TargetImage::None},
    {"/Game/TargetDraw/M_TargetImageMip0", TargetImage::Late},
    {"/Game/TargetDraw/M_TargetImageMip0", TargetImage::Chain},
    {"/Game/TargetDraw/M_TargetImageMip1", TargetImage::Chain},
    {"/Game/TargetDraw/M_TargetImageMip0", TargetImage::OwnTarget},
    {"/Game/TargetDraw/M_TargetTranslucent", TargetImage::None},
    {"/Game/TargetDraw/M_TargetAdditive", TargetImage::None},
    {"/Game/TargetDraw/M_TargetModulate", TargetImage::None},
    {"/Game/TargetDraw/M_TargetAlphaComposite", TargetImage::None},
    {"/Game/TargetDraw/M_TargetAlphaHoldout", TargetImage::None},
    {"/Game/TargetDraw/M_TargetMasked", TargetImage::None},
    {"/Game/TargetDraw/M_TargetThin", TargetImage::None},
    {"/Game/TargetDraw/M_TargetTransmittance", TargetImage::None},
    {"/Game/TargetDraw/M_TargetColoredTransmittance", TargetImage::None},
    {"/Game/TargetDraw/M_TargetSlab", TargetImage::None},
    {"/Game/TargetDraw/M_TargetBright", TargetImage::None},
    {"/Game/TargetDraw/M_TargetBrightTranslucent", TargetImage::None},
    {"/Game/TargetDraw/M_TargetBrightAdditive", TargetImage::None},
    {"/Game/TargetDraw/M_TargetBrightModulate", TargetImage::None},
    {"/Game/TargetDraw/M_TargetTime", TargetImage::None},
    {"/Game/TargetDraw/M_TargetView", TargetImage::None},
    {"/Game/TargetDraw/M_TargetOffset", TargetImage::None},
    {"/Game/TargetDraw/M_TargetObject", TargetImage::None},
    {"/Game/TargetDraw/M_TargetUiChannels", TargetImage::None},
    {"/Game/TargetDraw/M_TargetUiAdditive", TargetImage::None},
    {"/Game/TargetDraw/M_TargetUiModulate", TargetImage::None},
    {"/Game/TargetDraw/M_TargetUiAlphaComposite", TargetImage::None},
    {"/Game/TargetDraw/M_TargetUiAlphaHoldout", TargetImage::None},
    {"/Game/TargetDraw/M_TargetUiMasked", TargetImage::None},
    {"/Game/TargetDraw/M_TargetUiBright", TargetImage::None},
    {"/Game/TargetDraw/M_TargetUiTime", TargetImage::None},
    {"/Game/TargetDraw/M_TargetScreen", TargetImage::Screen},
};
static_assert(sizeof(TargetUses) / sizeof(TargetUses[0]) == TargetUseCount - 1,
              "TargetUses lists every use but the engine default material");

render::RenderMaterialId TargetMaterialIdOf(TargetUse use) noexcept {
    return render::RenderMaterialId{SlotHandle{static_cast<uint32>(use), 1}};
}

// 픽셀 하나의 자리다. x와 y는 픽셀 가운데이고 u와 v는 0..1이다.
struct TargetPixel {
    double x = 0.0;
    double y = 0.0;
    double u = 0.0;
    double v = 0.0;
    PixelFormat format = PixelFormat::RGBA16Float;
    bool hasDualSource = false;
    // 그 그리기 요청의 장면 시간이다.
    double time = 0.0;
};

// 대상마다 다른 요청의 시간이다. 16 bit float으로 정확한 값이다. 실제 시간은 그 두 배, 프레임
// 시간은 반이다.
double TargetTimeOf(uint32 target) noexcept {
    return 0.0625 * (target + 1);
}

// 기대값이다. 들어올 때는 지운 값이고, 그대로 두면 그리지 않은 것이다.
using TargetExpected = void (*)(const TargetPixel& pixel, double (&out)[4]) noexcept;

void SetTexel(double (&out)[4], double r, double g, double b, double a) noexcept {
    out[0] = r;
    out[1] = g;
    out[2] = b;
    out[3] = a;
}

void ExpectKept(const TargetPixel&, double (&)[4]) noexcept {
}

void ExpectValues(const TargetPixel& pixel, double (&out)[4]) noexcept {
    SetTexel(out, pixel.u, pixel.v, 0.5 * pixel.u + 0.25 * pixel.v, 1.0);
}

void ExpectConstant(const TargetPixel&, double (&out)[4]) noexcept {
    SetTexel(out, DrawColor[0], DrawColor[1], DrawColor[2], 1.0);
}

void ExpectLateImage(const TargetPixel&, double (&out)[4]) noexcept {
    SetTexel(out, LatePixel[0] / 255.0, LatePixel[1] / 255.0, LatePixel[2] / 255.0, 1.0);
}

// 원본의 mip은 가로와 세로로 고르게 느는 값이라 보간해도 UV와 같다. 가장자리만 첫 texel 가운데의
// 값에서 멈추고, 그 폭이 mip마다 다르다.
void ExpectChain(const TargetPixel& pixel, uint32 mip, double (&out)[4]) noexcept {
    const double edge = 0.5 / static_cast<double>(ChainSize >> mip);
    const double u = math::Clamp(pixel.u, edge, 1.0 - edge);
    const double v = math::Clamp(pixel.v, edge, 1.0 - edge);
    SetTexel(out, u, v, 0.5 * u + 0.25 * v, 1.0);
}

void ExpectChainMip0(const TargetPixel& pixel, double (&out)[4]) noexcept {
    ExpectChain(pixel, 0, out);
}

void ExpectChainMip1(const TargetPixel& pixel, double (&out)[4]) noexcept {
    ExpectChain(pixel, 1, out);
}

void ExpectTranslucent(const TargetPixel&, double (&out)[4]) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = DrawColor[channel] * DrawOpacity + out[channel] * (1.0 - DrawOpacity);
    }

    out[3] = DrawOpacity + out[3] * (1.0 - DrawOpacity);
}

void ExpectAdditive(const TargetPixel&, double (&out)[4]) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] += DrawColor[channel] * DrawOpacity;
    }
}

void ExpectModulate(const TargetPixel&, double (&out)[4]) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] *= DrawColor[channel];
    }
}

void ExpectAlphaComposite(const TargetPixel&, double (&out)[4]) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = DrawColor[channel] + out[channel] * (1.0 - DrawOpacity);
    }

    out[3] = DrawOpacity + out[3] * (1.0 - DrawOpacity);
}

void ExpectAlphaHoldout(const TargetPixel&, double (&out)[4]) noexcept {
    for (double& channel : out) {
        channel *= 1.0 - DrawOpacity;
    }
}

void ExpectMasked(const TargetPixel& pixel, double (&out)[4]) noexcept {
    if (pixel.u < 0.5) {
        ExpectConstant(pixel, out);
    }
}

// specular가 0이라 투과는 머티리얼의 투과 색 × (1 − Opacity)다.
void ExpectThin(const TargetPixel& pixel, double (&out)[4]) noexcept {
    double transmittance[3] = {};
    double mean = 0.0;
    for (uint32 channel = 0; channel < 3; ++channel) {
        transmittance[channel] = DrawTransmittance[channel] * (1.0 - DrawOpacity);
        mean += transmittance[channel] / 3.0;
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = DrawColor[channel] * DrawOpacity +
                       out[channel] * (pixel.hasDualSource ? transmittance[channel] : mean);
    }

    out[3] = (1.0 - mean) + out[3] * mean;
}

// 덮은 비율이 1이라 배경에 투과 색을 그대로 곱한다. 색 투과 블렌드가 아니면 회색이다.
void ExpectTransmittanceOf(bool colored, double (&out)[4]) noexcept {
    const double mean = (DrawTransmittance[0] + DrawTransmittance[1] + DrawTransmittance[2]) / 3.0;
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] =
            DrawColor[channel] + out[channel] * (colored ? DrawTransmittance[channel] : mean);
    }

    out[3] = (1.0 - mean) + out[3] * mean;
}

void ExpectTransmittance(const TargetPixel&, double (&out)[4]) noexcept {
    ExpectTransmittanceOf(false, out);
}

void ExpectColoredTransmittance(const TargetPixel& pixel, double (&out)[4]) noexcept {
    ExpectTransmittanceOf(pixel.hasDualSource, out);
}

void ExpectBright(const TargetPixel& pixel, double (&out)[4]) noexcept {
    SetTexel(out, pixel.format == PixelFormat::RGBA16Float ? DrawMaxHalf : DrawBright, 1.0, 0.0,
             1.0);
}

// 자르는 것은 블렌드 앞이다. Additive는 opacity를 곱한 값을 자른다.
void ExpectBrightTranslucent(const TargetPixel&, double (&out)[4]) noexcept {
    const double color[3] = {DrawMaxHalf, 1.0, 0.0};
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = color[channel] * DrawOpacity + out[channel] * (1.0 - DrawOpacity);
    }

    out[3] = DrawOpacity + out[3] * (1.0 - DrawOpacity);
}

void ExpectBrightAdditive(const TargetPixel&, double (&out)[4]) noexcept {
    out[0] = DrawMaxHalf;
    out[1] += DrawOpacity;
}

void ExpectBrightModulate(const TargetPixel&, double (&out)[4]) noexcept {
    out[0] *= DrawMaxHalf;
    out[2] = 0.0;
}

void ExpectTime(const TargetPixel& pixel, double (&out)[4]) noexcept {
    SetTexel(out, pixel.time, pixel.time * 2.0, pixel.time * 0.5, 1.0);
}

void ExpectView(const TargetPixel&, double (&out)[4]) noexcept {
    SetTexel(out, DrawFresnelBase, 1.0, 1.0, 1.0);
}

void ExpectOffset(const TargetPixel& pixel, double (&out)[4]) noexcept {
    if (pixel.x > DrawOffsetPixels) {
        SetTexel(out, pixel.x * DrawScale, pixel.y * DrawScale,
                 (pixel.x - DrawOffsetPixels) / TargetWidth, 1.0);
    }
}

// 물체는 대상 전체를 덮는 납작한 상자다.
void ExpectObject(const TargetPixel&, double (&out)[4]) noexcept {
    const double halfWidth = 0.5 * TargetWidth;
    const double halfHeight = 0.5 * TargetHeight;
    const double radius = math::Sqrt(halfWidth * halfWidth + halfHeight * halfHeight);
    SetTexel(out, halfWidth * DrawScale, radius * DrawScale, halfHeight * DrawScale, 1.0);
}

void ExpectUiChannels(const TargetPixel& pixel, double (&out)[4]) noexcept {
    const double color[3] = {TargetWidth * DrawScale, 0.5 * pixel.u + 0.25 * pixel.v,
                             0.25 + TargetHeight * DrawScale};
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = color[channel] * DrawUiOpacity + out[channel] * (1.0 - DrawUiOpacity);
    }

    out[3] = DrawUiOpacity + out[3] * (1.0 - DrawUiOpacity);
}

void ExpectUiAdditive(const TargetPixel&, double (&out)[4]) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] += DrawColor[channel] * DrawUiOpacity;
    }
}

// 자기 대상을 갖는 그리기 하나다.
struct TargetCase {
    const char* name;
    TargetUse use;
    PixelFormat format;
    ErrorCode error;
    TargetExpected expected;
};

constexpr TargetCase TargetCases[] = {
    // 앞의 둘은 첫 프레임에 보내 NotReady를 받고 다음 프레임에 다시 보낸다.
    {"late texture", TargetUse::ImageLate, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectLateImage},
    {"behind the late texture", TargetUse::Constant, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectConstant},
    {"uv channels", TargetUse::Values, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectValues},
    // 이 둘 앞에서 mip 대상에 Values를 그리고 뒤에서 Constant로 덮는다.
    {"mip 0 of a drawn target", TargetUse::ImageChainMip0, PixelFormat::RGBA16Float,
     ErrorCode::None, &ExpectChainMip0},
    {"mip 1 of a drawn target", TargetUse::ImageChainMip1, PixelFormat::RGBA16Float,
     ErrorCode::None, &ExpectChainMip1},
    {"own target", TargetUse::ImageOwnTarget, PixelFormat::RGBA16Float, ErrorCode::InvalidArgument,
     &ExpectKept},
    {"no usage", TargetUse::EngineDefault, PixelFormat::RGBA16Float,
     ErrorCode::UnsupportedCapability, &ExpectKept},
    {"translucent", TargetUse::Translucent, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectTranslucent},
    {"translucent on sRGB", TargetUse::Translucent, PixelFormat::RGBA8UnormSrgb, ErrorCode::None,
     &ExpectTranslucent},
    {"additive", TargetUse::Additive, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectAdditive},
    {"modulate", TargetUse::Modulate, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectModulate},
    {"alpha composite", TargetUse::AlphaComposite, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectAlphaComposite},
    {"alpha holdout", TargetUse::AlphaHoldout, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectAlphaHoldout},
    {"masked", TargetUse::Masked, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectMasked},
    {"thin translucent", TargetUse::Thin, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectThin},
    {"transmittance", TargetUse::Transmittance, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectTransmittance},
    {"colored transmittance", TargetUse::ColoredTransmittance, PixelFormat::RGBA16Float,
     ErrorCode::None, &ExpectColoredTransmittance},
    {"slab", TargetUse::Slab, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectTranslucent},
    {"bright", TargetUse::Bright, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectBright},
    {"bright on 32 bit", TargetUse::Bright, PixelFormat::RGBA32Float, ErrorCode::None,
     &ExpectBright},
    {"bright translucent", TargetUse::BrightTranslucent, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectBrightTranslucent},
    {"bright additive", TargetUse::BrightAdditive, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectBrightAdditive},
    {"bright modulate", TargetUse::BrightModulate, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectBrightModulate},
    {"time", TargetUse::Time, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectTime},
    {"time of another request", TargetUse::Time, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectTime},
    {"fresnel, two sided and camera", TargetUse::View, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectView},
    {"world position offset", TargetUse::Offset, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectOffset},
    {"object position and bounds", TargetUse::Object, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectObject},
    {"ui channels", TargetUse::UiChannels, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectUiChannels},
    {"ui additive", TargetUse::UiAdditive, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectUiAdditive},
    {"ui modulate", TargetUse::UiModulate, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectModulate},
    {"ui alpha composite", TargetUse::UiAlphaComposite, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectAlphaComposite},
    {"ui alpha holdout", TargetUse::UiAlphaHoldout, PixelFormat::RGBA16Float, ErrorCode::None,
     &ExpectAlphaHoldout},
    {"ui masked", TargetUse::UiMasked, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectMasked},
    {"ui time", TargetUse::UiTime, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectTime},
    {"ui bright", TargetUse::UiBright, PixelFormat::RGBA16Float, ErrorCode::None, &ExpectBright},
    {"ui bright on 32 bit", TargetUse::UiBright, PixelFormat::RGBA32Float, ErrorCode::None,
     &ExpectBright},
};
constexpr uint32 TargetCaseCount =
    static_cast<uint32>(sizeof(TargetCases) / sizeof(TargetCases[0]));
constexpr uint32 TargetResentCases = 2;
constexpr uint32 TargetFirstChainCase = 3;
constexpr uint32 TargetLastChainCase = 4;
// 복사하는 프레임이 다시 쓰는 시험의 자리다(값, 받는 것 둘, 형식이 다른 것).
constexpr uint32 CopySourceCase = 2;
constexpr uint32 CopyFirstCase = 0;
constexpr uint32 CopySecondCase = 1;
constexpr uint32 CopyWideCase = 19;
static_assert(TargetCases[CopySourceCase].use == TargetUse::Values &&
                  TargetCases[CopyWideCase].format == PixelFormat::RGBA32Float,
              "The copied targets are found by their place in TargetCases");
// 대상의 자리다: 시험마다 하나, mip을 만드는 것, 화면이 읽는 것, mip을 만드는 것에 복사하는 것.
constexpr uint32 ChainTarget = TargetCaseCount;
constexpr uint32 ScreenTarget = TargetCaseCount + 1;
constexpr uint32 ChainSourceTarget = TargetCaseCount + 2;
constexpr uint32 TargetTextureCount = TargetCaseCount + 3;
// 한 프레임의 요청 수의 상한이다.
constexpr uint32 TargetMaxRequests = TargetTextureCount + TargetResentCases + 3;

graphics::TextureDesc TargetTextureDesc(uint32 target) noexcept {
    graphics::TextureDesc desc;
    desc.usage = graphics::TextureUsage::RenderTarget;
    desc.format = PixelFormat::RGBA16Float;
    if (target == ChainTarget) {
        desc.width = ChainSize;
        desc.height = ChainSize;
        desc.mipLevels = ChainMips;
    } else if (target == ChainSourceTarget) {
        desc.width = ChainSize;
        desc.height = ChainSize;
    } else if (target == ScreenTarget) {
        desc.width = ScreenSize;
        desc.height = ScreenSize;
    } else {
        desc.width = TargetWidth;
        desc.height = TargetHeight;
        desc.format = TargetCases[target].format;
    }

    return desc;
}

uint32 TexelBytesOf(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::RGBA32Float:
        return 16;
    case PixelFormat::RGBA16Float:
        return 8;
    default:
        return 4;
    }
}

// 저장된 texel이다. sRGB는 부호화한 값 그대로다.
void DecodeTexel(PixelFormat format, const uint8* bytes, double (&out)[4]) noexcept {
    for (uint32 channel = 0; channel < 4; ++channel) {
        if (format == PixelFormat::RGBA32Float) {
            float value = 0.0f;
            platform::MemoryCopy(&value, bytes + channel * sizeof(value), sizeof(value));
            out[channel] = static_cast<double>(value);
        } else if (format == PixelFormat::RGBA16Float) {
            uint16 bits = 0;
            platform::MemoryCopy(&bits, bytes + channel * sizeof(bits), sizeof(bits));
            out[channel] = static_cast<double>(platform::PlatformMath::HalfToFloat(bits));
        } else {
            out[channel] = bytes[channel] / 255.0;
        }
    }
}

double EncodeSrgb(double linear) noexcept {
    return linear <= 0.0031308 ? linear * 12.92
                               : 1.055 * platform::PlatformMath::Pow(linear, 1.0 / 2.4) - 0.055;
}

// 보낸 요청과 기대하는 결과다.
struct TargetSent {
    const char* name = "";
    ErrorCode expected = ErrorCode::None;
    bool received = false;
};

class TargetDrawSceneRunner {
public:
    explicit TargetDrawSceneRunner(const TargetDrawSceneInput& input) noexcept
        : input_(input), pool_(*input.allocator, *input.device), arena_(*input.allocator),
          cache_(*input.allocator, *input.device), scheduler_(*input.allocator),
          renderer_(*input.allocator, MakeDesc(scheduler_)),
          gpu_(*input.allocator, renderer_, input.gpuDesc), leases_(*input.allocator) {
    }

    bool Open() noexcept {
        render::RenderHandleTable& handles = input_.lane->Handles();
        if (!gpu_.Open(*input_.engineShaders, input_.projectShaders, *input_.slots) ||
            !gpu_.InstallMaterialContext(handles)) {
            return false;
        }

        // 비어 있는 자리로 두고 두 번째 프레임에 잇는다.
        auto late = handles.Reserve(render::RenderResourceKind::Texture);
        if (!late) {
            return false;
        }

        late_ = late.Value();
        for (uint32 target = 0; target < TargetTextureCount; ++target) {
            auto handle = handles.Reserve(render::RenderResourceKind::Texture);
            if (!handle) {
                return false;
            }

            targets_[target] = handle.Value();
            if (!Bind(handle.Value(), TargetTextureDesc(target), {})) {
                return false;
            }

            targetsBound_ = target + 1;
        }

        return LoadMaterials();
    }

    bool BindLateTexture() noexcept {
        graphics::TextureDesc desc;
        desc.width = 1;
        desc.height = 1;
        desc.format = PixelFormat::RGBA8Unorm;
        lateBound_ = Bind(late_, desc, Span<const uint8>(LatePixel, sizeof(LatePixel)));
        return lateBound_;
    }

    // 모든 대상을 지우고, 아직 그릴 수 없는 둘을 보낸다.
    bool RunWaitingFrame() noexcept {
        BeginFrame();
        for (uint32 target = 0; target < TargetTextureCount; ++target) {
            AddClear(target, ClearedColor);
        }

        for (uint32 index = 0; index < TargetResentCases; ++index) {
            resentNumbers_[index] = nextNumber_;
            AddDraw(TargetCases[index].name, index, TargetCases[index].use, ErrorCode::NotReady);
        }

        render::RendererFramePacket packet;
        AddScene(packet);
        return Draw(packet) && Receive();
    }

    // 다시 보낸 둘과 나머지를 모두 그린다.
    bool RunDrawingFrame() noexcept {
        BeginFrame();
        for (uint32 index = 0; index < TargetCaseCount; ++index) {
            const TargetCase& test = TargetCases[index];
            if (index == TargetFirstChainCase) {
                AddDraw("mip target", ChainTarget, TargetUse::Values, ErrorCode::None);
            }

            if (index < TargetResentCases) {
                AddRequest(test.name, index, test.use, resentNumbers_[index], test.error);
            } else {
                AddDraw(test.name, index, test.use, test.error);
            }

            if (index == TargetLastChainCase) {
                AddDraw("mip target again", ChainTarget, TargetUse::Constant, ErrorCode::None);
            }
        }

        AddDraw("screen target", ScreenTarget, TargetUse::Constant, ErrorCode::None);
        render::RendererFramePacket packet;
        AddViews(packet);
        return Draw(packet) && Receive();
    }

    // 화면이 읽는 대상만 다른 색으로 지운다.
    bool RunScreenFrame() noexcept {
        BeginFrame();
        AddClear(ScreenTarget, ScreenColor);
        render::RendererFramePacket packet;
        AddViews(packet);
        return Draw(packet) && Receive();
    }

    // 그린 대상을 옮긴다. 옮긴 뒤 소스에 덮어 그리므로 차례가 바뀌면 값이 다르다.
    bool RunCopyFrame() noexcept {
        BeginFrame();
        AddCopy("copy", CopyFirstCase, CopySourceCase, ErrorCode::None);
        AddDraw("draw over the copied target", CopySourceCase, TargetUse::Constant,
                ErrorCode::None);
        AddCopy("copy of a copy", CopySecondCase, CopyFirstCase, ErrorCode::None);
        AddCopy("copy onto itself", CopySecondCase, CopySecondCase, ErrorCode::InvalidArgument);
        AddCopy("copy of another format", CopySecondCase, CopyWideCase, ErrorCode::InvalidArgument);
        AddCopy("copy of another size", CopySecondCase, ScreenTarget, ErrorCode::InvalidArgument);
        AddDraw("chain source", ChainSourceTarget, TargetUse::Values, ErrorCode::None);
        AddCopy("copy into a mip target", ChainTarget, ChainSourceTarget, ErrorCode::None);
        render::RendererFramePacket packet;
        return Draw(packet) && Receive();
    }

    // 대상의 mip 하나가 기대와 같은지 본다.
    bool CheckTarget(uint32 target, uint32 mip, const char* name,
                     TargetExpected expected) noexcept {
        const graphics::TextureDesc desc = TargetTextureDesc(target);
        const uint32 width = math::Max(desc.width >> mip, 1u);
        const uint32 height = math::Max(desc.height >> mip, 1u);
        const uint32 texelBytes = TexelBytesOf(desc.format);
        Array<uint8> bytes(*input_.allocator);
        if (!Read(targets_[target], mip, usize{width} * height * texelBytes, bytes)) {
            printf("    scene TD target \"%s\" mip %u could not be read\n", name, mip);
            return false;
        }

        const bool isByte = desc.format == PixelFormat::RGBA8UnormSrgb;
        TargetPixel pixel;
        pixel.format = desc.format;
        pixel.time = TargetTimeOf(target);
        pixel.hasDualSource = input_.projectShaders->Library().Facts().dualSourceBlending;
        uint32 wrong = 0;
        for (uint32 y = 0; y < height; ++y) {
            for (uint32 x = 0; x < width; ++x) {
                pixel.x = x + 0.5;
                pixel.y = y + 0.5;
                pixel.u = pixel.x / width;
                pixel.v = pixel.y / height;
                double wanted[4] = {ClearedColor[0], ClearedColor[1], ClearedColor[2],
                                    ClearedColor[3]};
                expected(pixel, wanted);
                double actual[4] = {};
                DecodeTexel(desc.format, bytes.Data() + (usize{y} * width + x) * texelBytes,
                            actual);
                bool same = true;
                for (uint32 channel = 0; channel < 4; ++channel) {
                    const double value =
                        isByte && channel < 3 ? EncodeSrgb(wanted[channel]) : wanted[channel];
                    const double tolerance =
                        isByte ? TargetByteTolerance
                               : TargetAbsoluteTolerance + value * TargetRelativeTolerance;
                    // NaN도 틀린 것이다.
                    same = same && math::Abs(actual[channel] - value) <= tolerance;
                }

                if (!same && wrong++ == 0) {
                    printf("    scene TD target \"%s\" mip %u at (%u, %u): (%g, %g, %g, %g), "
                           "expected linear (%g, %g, %g, %g)\n",
                           name, mip, x, y, actual[0], actual[1], actual[2], actual[3], wanted[0],
                           wanted[1], wanted[2], wanted[3]);
                }
            }
        }

        if (wrong != 0) {
            printf("    scene TD target \"%s\" mip %u: %u of %u pixels are wrong\n", name, mip,
                   wrong, width * height);
        }

        return wrong == 0;
    }

    // 두 view의 가운데 픽셀이 color인지 본다.
    bool CheckViews(const double (&color)[3]) noexcept {
        constexpr uint32 TexelBytes = 8;
        constexpr usize Center =
            (usize{TargetViewSize / 2} * TargetViewSize + TargetViewSize / 2) * TexelBytes;
        bool ok = true;
        for (uint32 view = 0; view < TargetViewCount; ++view) {
            Array<uint8> bytes(*input_.allocator);
            double actual[4] = {};
            if (!Read(viewColors_[view], 0, usize{TargetViewSize} * TargetViewSize * TexelBytes,
                      bytes)) {
                printf("    scene TD view %u could not be read\n", view);
                ok = false;
                continue;
            }

            DecodeTexel(PixelFormat::RGBA16Float, bytes.Data() + Center, actual);
            for (uint32 channel = 0; channel < 3; ++channel) {
                if (!(math::Abs(actual[channel] - color[channel]) <= TargetAbsoluteTolerance)) {
                    printf("    scene TD view %u channel %u is %g, expected %g\n", view, channel,
                           actual[channel], color[channel]);
                    ok = false;
                }
            }
        }

        return ok;
    }

    void Close() noexcept {
        Array<render::RenderHandle> closed(*input_.allocator);
        gpu_.Close(*input_.device, closed);
        for (const render::RenderHandle handle : closed) {
            Retire(handle);
        }

        RetireViews();
        for (uint32 target = 0; target < TargetTextureCount; ++target) {
            Release(targets_[target], target < targetsBound_);
        }

        Release(late_, lateBound_);
        leases_.Clear();
    }

private:
    static render::RendererDesc MakeDesc(WorkerScheduler& scheduler) noexcept {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 64;
        return desc;
    }

    bool Bind(render::RenderHandle handle, const graphics::TextureDesc& desc,
              Span<const uint8> pixels) noexcept {
        auto texture = input_.device->CreateTexture(desc, pixels);
        if (!texture) {
            printf("    scene TD texture could not be created: %s\n",
                   ErrorCodeName(texture.Error()));
            return false;
        }

        if (!input_.lane->Handles().BindTexture(handle, texture.Value())) {
            input_.device->Retire(texture.Value());
            return false;
        }

        return true;
    }

    render::RenderHandle ImageOf(TargetUse use) const noexcept {
        switch (TargetUses[static_cast<uint32>(use)].image) {
        case TargetImage::Late:
            return late_;
        case TargetImage::Chain:
            return targets_[ChainTarget];
        case TargetImage::Screen:
            return targets_[ScreenTarget];
        case TargetImage::OwnTarget:
            for (uint32 index = 0; index < TargetCaseCount; ++index) {
                if (TargetCases[index].use == use) {
                    return targets_[index];
                }
            }

            break;
        case TargetImage::None:
            break;
        }

        return {};
    }

    // 그림 파라미터에 넣는 텍스처의 크기다.
    static render::RenderTextureExtent ImageExtentOf(TargetImage image) noexcept {
        switch (image) {
        case TargetImage::Late:
            return {1, 1, 1};
        case TargetImage::Chain:
            return {ChainSize, ChainSize, 1};
        case TargetImage::OwnTarget:
            return {TargetWidth, TargetHeight, 1};
        case TargetImage::Screen:
            return {ScreenSize, ScreenSize, 1};
        case TargetImage::None:
            break;
        }

        return {};
    }

    // 쿠킹한 머티리얼을 읽어 렌더러에 더할 것을 채운다. 읽은 것은 Close까지 쥔다.
    bool LoadMaterials() noexcept {
        bool ok = true;
        for (uint32 index = 0; index + 1 < TargetUseCount; ++index) {
            const TargetUse use = static_cast<TargetUse>(index);
            const TargetUseDesc& desc = TargetUses[index];
            const Material* const material = LoadMaterial(desc.path);
            const uint32 images = desc.image == TargetImage::None ? 0 : 1;
            if (material == nullptr || material->referencedTextures.Size() != images ||
                !material->parameterCollections.IsEmpty()) {
                printf("    scene TD material %s is missing or has unexpected references\n",
                       desc.path);
                ok = false;
                continue;
            }

            render::RenderMaterialAdd& add = materials_[index];
            add.id = TargetMaterialIdOf(use);
            add.desc.parameters = material->parameters.View();
            add.desc.artifacts = material->artifacts.View();
            add.desc.formatArtifacts = material->formatArtifacts.View();
            add.desc.referencedTextureCount = images;
            images_[index] = render::RenderTextureRef{ImageOf(use).slot};
            imageExtents_[index] = ImageExtentOf(desc.image);
            add.desc.textures = Span<const render::RenderTextureRef>(&images_[index], images);
            add.desc.textureExtents =
                Span<const render::RenderTextureExtent>(&imageExtents_[index], images);
        }

        render::RenderMaterialAdd& engineDefault = materials_[TargetUseCount - 1];
        engineDefault.id = TargetMaterialIdOf(TargetUse::EngineDefault);
        engineDefault.desc = input_.defaultMaterial;
        return ok;
    }

    const Material* LoadMaterial(const char* path) noexcept {
        AssetRequest request;
        request.expectedType = GeneratedType<Material>::Id();
        for (const CookedManifestEntry& entry : input_.manifest->entries) {
            if (entry.pathHint.View() == StringView(path)) {
                request.id = entry.asset;
            }
        }

        if (request.id.IsNull()) {
            return nullptr;
        }

        auto lease = input_.assets->LoadBlocking(request, "MaterialSceneTargetDraw");
        if (!lease || !leases_.TryPushBack(Move(lease.Value()))) {
            return nullptr;
        }

        const Material* material = nullptr;
        (void)input_.assets->With(leases_[leases_.Size() - 1], [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = input_.assets->Registry();
            auto resolved = registry.Resolve<Material>(registry.OwnerAccess(), object);
            auto value =
                resolved ? resolved.Value().Get() : Result<Material*>::Failure(resolved.Error());
            material = value ? value.Value() : nullptr;
        });
        return material;
    }

    void BeginFrame() noexcept {
        requestCount_ = 0;
    }

    render::RenderTargetDrawTarget DrawTargetOf(uint32 target) const noexcept {
        const graphics::TextureDesc desc = TargetTextureDesc(target);
        render::RenderTargetDrawTarget out;
        out.texture = render::RenderTextureRef{targets_[target].slot};
        out.format = desc.format;
        out.width = desc.width;
        out.height = desc.height;
        out.mips = desc.mipLevels;
        return out;
    }

    void AddRequest(const char* name, uint32 target, TargetUse use, uint64 number,
                    ErrorCode expected) noexcept {
        render::RenderTargetDrawRequest& request = requests_[requestCount_];
        request = render::RenderTargetDrawRequest{};
        request.number = number;
        request.target = DrawTargetOf(target);
        request.generatesMips = request.target.mips > 1;
        request.material = TargetMaterialIdOf(use);
        request.time = static_cast<float>(TargetTimeOf(target));
        request.realTime = request.time * 2.0f;
        request.deltaTime = request.time * 0.5f;
        request.realDeltaTime = request.time;
        sent_[requestCount_++] = TargetSent{name, expected, false};
    }

    void AddDraw(const char* name, uint32 target, TargetUse use, ErrorCode expected) noexcept {
        AddRequest(name, target, use, nextNumber_++, expected);
    }

    void AddClear(uint32 target, const double (&color)[4]) noexcept {
        AddDraw("clear", target, TargetUse::Count, ErrorCode::None);
        render::RenderTargetDrawRequest& request = requests_[requestCount_ - 1];
        request.kind = render::RenderTargetDrawKind::Clear;
        request.generatesMips = false;
        request.material = {};
        request.color = LinearColor(static_cast<float>(color[0]), static_cast<float>(color[1]),
                                    static_cast<float>(color[2]), static_cast<float>(color[3]));
    }

    void AddCopy(const char* name, uint32 target, uint32 source, ErrorCode expected) noexcept {
        AddDraw(name, target, TargetUse::Count, expected);
        render::RenderTargetDrawRequest& request = requests_[requestCount_ - 1];
        request.kind = render::RenderTargetDrawKind::Copy;
        request.source = DrawTargetOf(source);
        request.material = {};
    }

    // 첫 packet에 머티리얼, plane과 그 인스턴스를 싣는다. 인스턴스는 GPU 장면의 첫 행이고 단위
    // 행렬이 아니다. 그리기가 그 행을 읽으면 위치와 바운드가 어긋난다.
    void AddScene(render::RendererFramePacket& packet) noexcept {
        mesh_.id = render::RenderMeshId{SlotHandle{0, 1}};
        mesh_.desc = input_.plane;
        screenMaterial_ = TargetMaterialIdOf(TargetUse::Screen);
        const Vec3d location(300.0, 0.0, 0.0);
        instance_.id = render::RenderInstanceId{SlotHandle{0, 1}};
        instance_.desc.mesh = mesh_.id;
        // Rotator(90, 0, 0)인 plane은 앞면이 +X를 보는 카메라를 본다.
        instance_.desc.localToWorld = MakeRotation(Rotator<double>(90.0, 0.0, 0.0).ToQuaternion()) *
                                      Mat4d::Translation(location);
        instance_.desc.actorWorldPosition = location;
        instance_.desc.flags = render::RenderInstanceVisible;
        instance_.desc.sectionMaterials = Span<const render::RenderMaterialId>(&screenMaterial_, 1);
        packet.changes.materialAdds =
            Span<const render::RenderMaterialAdd>(materials_, TargetUseCount);
        packet.changes.engineDefaultMaterial = TargetMaterialIdOf(TargetUse::EngineDefault);
        packet.changes.meshAdds = Span<const render::RenderMeshAdd>(&mesh_, 1);
        packet.changes.adds = Span<const render::RenderInstanceAdd>(&instance_, 1);
    }

    void AddViews(render::RendererFramePacket& packet) noexcept {
        constexpr render::RenderPath Paths[TargetViewCount] = {render::RenderPath::ForwardPlus,
                                                               render::RenderPath::Deferred};
        for (uint32 index = 0; index < TargetViewCount; ++index) {
            render::ViewDesc& view = views_[index];
            view = render::ViewDesc{};
            view.id = render::ViewId{SlotHandle{index, 1}};
            view.cameraLocation = Vec3d(100.0, 0.0, 0.0);
            view.renderSize = IntVec2(TargetViewSize, TargetViewSize);
            view.bufferSize = view.renderSize;
            view.renderPath = Paths[index];
            view.post.antiAliasing = render::AntiAliasingMethod::None;
            view.post.ambientOcclusionIntensity = 0.0f;
            view.post.screenSpaceReflectionIntensity = 0.0f;
        }

        packet.views = Span<const render::ViewDesc>(views_, TargetViewCount);
    }

    bool Draw(render::RendererFramePacket& packet) noexcept {
        graphics::Device& device = *input_.device;
        render::RenderHandleTable& handles = input_.lane->Handles();
        packet.scene = TargetDrawSceneId;
        packet.targetDraws.requests =
            Span<const render::RenderTargetDrawRequest>(requests_, requestCount_);
        // 앞 프레임의 결과를 모두 받았으므로 가장 작은 번호는 이 프레임에 있다.
        packet.targetDraws.oldestLive = requests_[0].number;
        RetireViews();
        ++frame_;
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = frame_;
        Array<render::RenderHandle> retired(*input_.allocator);
        bool ok = false;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(*input_.allocator);
            ok = renderer_.ApplyFrame(packet, frame_).IsOk() &&
                 gpu_.UploadScene(device, handles, packet.scene).IsOk() &&
                 gpu_.AddScenePasses(device, handles, graph, cache_, packet.scene, outputs, retired)
                     .IsOk() &&
                 outputs.Size() == packet.views.Size();
            for (usize index = 0; ok && index < outputs.Size(); ++index) {
                auto color = outputs[index].sceneColor.IsNull()
                                 ? Result<render::RenderHandle>::Failure(ErrorCode::NotFound)
                                 : graph.ExportTexture(outputs[index].sceneColor);
                ok = color.IsOk();
                viewColors_[index] = color ? color.Value() : render::RenderHandle{};
            }

            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            if (!executed) {
                printf("    scene TD graph error: %.*s\n",
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        // 렌더 lane 처리기(RendererLaneScenes)가 프레임 끝에 하는 일이다.
        gpu_.PostTargetDrawResults(*input_.lane, ok,
                                   Span<const render::RendererFramePacket>(&packet, 1));
        ok = device.WaitIdle().IsOk() && ok;
        for (const render::RenderHandle handle : retired) {
            Retire(handle);
        }

        return ok;
    }

    // 요청마다 결과가 하나씩 오고 기대와 같은지 본다.
    bool Receive() noexcept {
        Array<render::RenderNotice> notices(*input_.allocator);
        uint32 count = 0;
        bool ok = true;
        for (uint32 attempt = 0; attempt < TargetWaitAttempts && count < requestCount_; ++attempt) {
            if (attempt != 0) {
                platform::SleepFor(TargetWaitMilliseconds);
            }

            notices.Clear();
            if (!input_.lane->Drain(render::RenderDrainReason::Test) ||
                !input_.lane->Notices().TakeAll(notices)) {
                return false;
            }

            for (const render::RenderNotice& notice : notices) {
                render::RenderTargetDrawTag tag;
                if (notice.kind != render::RenderNoticeKind::ReadbackReady ||
                    !render::DecodeRenderTargetDrawTag(notice.value, tag)) {
                    continue;
                }

                ok = input_.lane->TakeReadback(notice.frame).IsOk() && Accept(tag) && ok;
                ++count;
            }
        }

        if (count != requestCount_) {
            printf("    scene TD got %u results for %u requests\n", count, requestCount_);
        }

        return ok && count == requestCount_;
    }

    bool Accept(const render::RenderTargetDrawTag& tag) noexcept {
        for (uint32 index = 0; index < requestCount_; ++index) {
            if (requests_[index].number != tag.number) {
                continue;
            }

            TargetSent& sent = sent_[index];
            const bool isWritten = sent.expected == ErrorCode::None;
            const bool same =
                !sent.received && tag.error == sent.expected && tag.isWritten == isWritten;
            if (!same) {
                printf("    scene TD request \"%s\": %s (written %d%s), expected %s\n", sent.name,
                       ErrorCodeName(tag.error), tag.isWritten ? 1 : 0,
                       sent.received ? ", again" : "", ErrorCodeName(sent.expected));
            }

            sent.received = true;
            return same;
        }

        printf("    scene TD got a result for an unknown request\n");
        return false;
    }

    bool Read(render::RenderHandle handle, uint32 mip, usize bytes, Array<uint8>& out) noexcept {
        auto texture = input_.lane->Handles().Texture(handle);
        return texture && out.TryResize(bytes) &&
               input_.device->ReadTexture(texture.Value(), mip, 0, out.View()).IsOk();
    }

    void RetireViews() noexcept {
        for (render::RenderHandle& color : viewColors_) {
            Retire(color);
            color = {};
        }
    }

    // 텍스처를 잇지 못한 예약은 놓을 장치 자원이 없다.
    void Release(render::RenderHandle handle, bool isBound) noexcept {
        if (isBound) {
            Retire(handle);
        } else if (!handle.IsNull() && input_.lane->Handles().BeginRetire(handle)) {
            (void)input_.lane->Handles().Remove(handle);
        }
    }

    void Retire(render::RenderHandle handle) noexcept {
        auto retired = handle.IsNull()
                           ? Result<render::RenderHandleTable::RetiredResource>::Failure(
                                 ErrorCode::StaleHandle)
                           : input_.lane->Handles().BeginRetire(handle);
        if (!retired) {
            return;
        }

        render::ReleaseRetiredResource(*input_.device, handle, retired.Value());
        if (!input_.removals->TryPushBack(handle)) {
            printf("    scene TD could not record a retired render handle\n");
        }
    }

    const TargetDrawSceneInput& input_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    WorkerScheduler scheduler_;
    render::Renderer renderer_;
    render::RendererGpu gpu_;
    Array<AssetLease> leases_;
    render::RenderHandle late_;
    render::RenderHandle targets_[TargetTextureCount] = {};
    render::RenderHandle viewColors_[TargetViewCount] = {};
    uint32 targetsBound_ = 0;
    bool lateBound_ = false;
    render::RenderMaterialAdd materials_[TargetUseCount];
    render::RenderTextureRef images_[TargetUseCount];
    render::RenderTextureExtent imageExtents_[TargetUseCount];
    render::RenderMaterialId screenMaterial_;
    render::RenderMeshAdd mesh_;
    render::RenderInstanceAdd instance_;
    render::ViewDesc views_[TargetViewCount];
    render::RenderTargetDrawRequest requests_[TargetMaxRequests];
    TargetSent sent_[TargetMaxRequests];
    uint32 requestCount_ = 0;
    uint64 nextNumber_ = 1;
    uint64 resentNumbers_[TargetResentCases] = {};
    uint64 frame_ = 0;
};

bool CheckClearedTargets(TargetDrawSceneRunner& runner) noexcept {
    bool ok = true;
    for (uint32 target = 0; target < TargetTextureCount; ++target) {
        const uint32 mips = TargetTextureDesc(target).mipLevels;
        for (uint32 mip = 0; mip < mips; ++mip) {
            ok = runner.CheckTarget(target, mip, "cleared", &ExpectKept) && ok;
        }
    }

    return ok;
}

bool CheckDrawnTargets(TargetDrawSceneRunner& runner) noexcept {
    bool ok = true;
    for (uint32 index = 0; index < TargetCaseCount; ++index) {
        ok = runner.CheckTarget(index, 0, TargetCases[index].name, TargetCases[index].expected) &&
             ok;
    }

    return ok;
}

bool CheckMipTarget(TargetDrawSceneRunner& runner, TargetExpected expected) noexcept {
    bool ok = true;
    for (uint32 mip = 0; mip < ChainMips; ++mip) {
        ok = runner.CheckTarget(ChainTarget, mip, "mip target", expected) && ok;
    }

    return ok;
}

bool CheckCopiedTargets(TargetDrawSceneRunner& runner) noexcept {
    bool ok = runner.CheckTarget(CopyFirstCase, 0, "copy", &ExpectValues);
    ok = runner.CheckTarget(CopySecondCase, 0, "copy of a copy", &ExpectValues) && ok;
    return runner.CheckTarget(CopySourceCase, 0, "copied target", &ExpectConstant) && ok;
}

void RunFrames(TargetDrawSceneRunner& runner, void (*check)(bool, const char*) noexcept) noexcept {
    const bool waited = runner.RunWaitingFrame();
    check(waited, "scene TD clears every target without a view, and a draw whose texture is not "
                  "there yet holds back the draws behind it");
    if (!waited) {
        return;
    }

    check(CheckClearedTargets(runner),
          "a render target clear fills every mip and a waiting draw writes nothing");
    const bool drawn = runner.BindLateTexture() && runner.RunDrawingFrame();
    check(drawn, "scene TD draws in order and reports a material that reads its own target and one "
                 "without the usage");
    if (!drawn) {
        return;
    }

    check(CheckDrawnTargets(runner), "materials drawn to render targets match the CPU values");
    check(CheckMipTarget(runner, &ExpectConstant),
          "the mips of a drawn target follow its last draw");
    check(runner.CheckViews(DrawColor), "the views read a render target drawn in the same frame");
    const bool cleared = runner.RunScreenFrame();
    check(cleared, "scene TD clears a target that a view reads");
    const double screen[3] = {ScreenColor[0], ScreenColor[1], ScreenColor[2]};
    check(cleared && runner.CheckViews(screen),
          "the views read a render target cleared in the same frame");
    const bool copied = runner.RunCopyFrame();
    check(copied, "scene TD copies targets in order and reports a copy that does not fit");
    if (!copied) {
        return;
    }

    check(CheckCopiedTargets(runner), "a copied render target keeps the values it had at the copy");
    // 고르게 느는 값은 평균을 내도 그 mip의 UV와 같다.
    check(CheckMipTarget(runner, &ExpectValues), "the mips of a copied target follow the copy");
}

} // namespace

void RunTargetDrawScene(const TargetDrawSceneInput& input,
                        void (*check)(bool, const char*) noexcept) noexcept {
    printf("  scene TD\n");
    TargetDrawSceneRunner runner(input);
    const bool opened = runner.Open();
    check(opened, "scene TD opens its renderer, targets and materials");
    if (opened) {
        RunFrames(runner, check);
    }

    runner.Close();
}

} // namespace sandbox
