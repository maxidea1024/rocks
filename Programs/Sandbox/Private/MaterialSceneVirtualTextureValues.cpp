#include "MaterialSceneVirtualTextureValues.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/VirtualTextureEnums.h>
#include <Renderer/VirtualTextureViewColors.h>
#include <Shared/VirtualTextureViewColors.h>

namespace sandbox {

using namespace rocks;

namespace {

// make_virtual_texture.py의 상수다.
constexpr double Blue = 0.25;
constexpr double StampColor[3] = {0.9, 0.1, 0.6};
constexpr double WriterColor[3] = {0.3, 0.2, 0.1};
constexpr double BackgroundColor[3] = {0.05, 0.6, 0.9};
constexpr double HeightScale = 100.0;
constexpr uint32 BandCount = 5;

// level을 적은 가상 텍스처에서 읽는 level이다: log2(화면 픽셀의 texel 수). 볼륨 3840 cm가 2048
// texel이라 4 cm는 2.1333 texel이다.
constexpr double AutomaticLevel = 1.0931;
// 노드의 값 2.5를 내린 것이다.
constexpr double GivenLevel = 2.0;
constexpr double BiasedLevel = AutomaticLevel + 1.0;
// log2(4.4)다.
constexpr double DerivativeLevel = 2.1375;
constexpr double MaxLevel = 5.0;

// 값이 끊기는 자리에서 이만큼은 견주지 않는다(판의 폭에 대한 비율).
constexpr double PlateMargin = 0.03;
constexpr double BandMargin = 0.02;
constexpr double EdgeMargin = 0.08;

constexpr double UncompressedTolerance = 0.02;
constexpr double CompressedTolerance = 0.06;

void SetColor(double (&out)[3], double r, double g, double b) noexcept {
    out[0] = r;
    out[1] = g;
    out[2] = b;
}

void SetColor(double (&out)[3], const double (&color)[3]) noexcept {
    SetColor(out, color[0], color[1], color[2]);
}

double EncodeSrgb(double linear) noexcept {
    return linear <= 0.0031308 ? linear * 12.92
                               : 1.055 * platform::PlatformMath::Pow(linear, 1.0 / 2.4) - 0.055;
}

double DecodeSrgb(double encoded) noexcept {
    return encoded <= 0.04045 ? encoded / 12.92
                              : platform::PlatformMath::Pow((encoded + 0.055) / 1.055, 2.4);
}

double Saturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

bool IsNear(double value, double edge, double margin) noexcept {
    return math::Abs(value - edge) < margin;
}

// 판의 한 자리에서 읽는 속성이다. 처음 값은 비어 있는 가상 텍스처의 것이다.
struct Attributes {
    double color[3] = {0.0, 0.0, 0.0};
    double normal[3] = {0.0, 0.0, 1.0};
    double specular = 0.5;
    double roughness = 0.5;
    double mask = 1.0;
    // 세계 높이다.
    double height = 0.0;
    double displacement = 0.0;
    double mask4[4] = {0.0, 0.0, 0.0, 0.0};
};

// 종류가 담는 것이다.
bool HasColor(VirtualTextureContent content) noexcept {
    return content == VirtualTextureContent::BaseColor ||
           (content >= VirtualTextureContent::BaseColorNormalRoughness &&
            content <= VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg);
}

bool HasNormal(VirtualTextureContent content) noexcept {
    return HasColor(content) && content != VirtualTextureContent::BaseColor;
}

// 법선 z의 부호와 Specular는 함께 담는다.
bool HasSpecular(VirtualTextureContent content) noexcept {
    return HasNormal(content) && content != VirtualTextureContent::BaseColorNormalRoughness;
}

// 얼룩이 덮은 색이다. 이 종류만 sRGB로 바꾼 값을 섞는다(6.3절).
double StampedColor(VirtualTextureContent content, double below, double above) noexcept {
    return content == VirtualTextureContent::BaseColorNormalRoughness
               ? DecodeSrgb(0.5 * (EncodeSrgb(below) + EncodeSrgb(above)))
               : 0.5 * (below + above);
}

Attributes ReadAttributes(const VirtualTextureStage& stage, VirtualTextureContent content, double u,
                          double v) noexcept {
    Attributes out;
    if (!stage.isEnabled) {
        return out;
    }

    if (HasColor(content)) {
        SetColor(out.color, Saturate(u), Saturate(v), Blue);
        if (stage.stamp > 0.0 && IsNear(u, stage.stamp, 0.5 * VirtualTextureStampWidth)) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                out.color[channel] = StampedColor(content, out.color[channel], StampColor[channel]);
            }
        }
    }

    if (HasNormal(content)) {
        const double x = 0.6 * u - 0.3;
        const double y = 0.5 * v - 0.25;
        const double inverse = 1.0 / math::Sqrt(x * x + y * y + 1.0);
        out.normal[0] = x * inverse;
        out.normal[1] = y * inverse;
        // 부호를 담지 않는 종류는 늘 위를 본다.
        out.normal[2] = HasSpecular(content) && u >= 0.5 ? -inverse : inverse;
        out.roughness = Saturate(0.9 - 0.6 * v);
    }

    if (HasSpecular(content)) {
        out.specular = Saturate(0.2 + 0.5 * u);
    }

    if (content == VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg) {
        out.mask = Saturate(1.0 - 0.8 * u);
    } else if (content == VirtualTextureContent::WorldHeight) {
        out.height = VirtualTextureSceneCenter.z - VirtualTextureWriterDepth + 60.0 * u - 40.0 * v;
    } else if (content == VirtualTextureContent::Displacement) {
        out.displacement = Saturate(0.1 + 0.8 * u);
    } else if (content == VirtualTextureContent::Mask4) {
        out.mask4[0] = Saturate(u);
        out.mask4[1] = Saturate(v);
        out.mask4[2] = Saturate(1.0 - u);
        out.mask4[3] = Saturate(0.25 + 0.5 * v);
    }

    return out;
}

double HeightColor(double height) noexcept {
    return (height - VirtualTextureSceneCenter.z) / HeightScale + 0.5;
}

bool ExpectKind(const VirtualTextureStage& stage, uint32 kind, double u, double v,
                double (&out)[3]) noexcept {
    const uint32 band = math::Min(static_cast<uint32>(v * BandCount), BandCount - 1);
    for (uint32 edge = 1; edge < BandCount; ++edge) {
        if (IsNear(v, static_cast<double>(edge) / BandCount, BandMargin)) {
            return false;
        }
    }

    const auto content = static_cast<VirtualTextureContent>(kind);
    const bool hasSign = band == 1 && HasSpecular(content);
    const double half = 0.5 * VirtualTextureStampWidth;
    const bool hasStamp = band == 0 && stage.stamp > 0.0;
    if ((hasSign && IsNear(u, 0.5, EdgeMargin)) ||
        (hasStamp && (IsNear(u, stage.stamp - half, EdgeMargin) ||
                      IsNear(u, stage.stamp + half, EdgeMargin)))) {
        return false;
    }

    // 쓰는 판은 조금 낮다. 기울인 볼륨은 자기 축을 따라 내려간 자리를 읽는다.
    const Vec3d axis = VirtualTextureVolumeRotation(kind).RotateVector(Vec3d::UnitZ());
    const double drop = -VirtualTextureWriterDepth / axis.z / VirtualTexturePlateSize;
    const Attributes read = ReadAttributes(stage, content, u + axis.x * drop, v + axis.y * drop);
    switch (band) {
    case 0:
        SetColor(out, read.color);
        break;
    case 1:
        SetColor(out, 0.5 * read.normal[0] + 0.5, 0.5 * read.normal[1] + 0.5,
                 0.5 * read.normal[2] + 0.5);
        break;
    case 2:
        SetColor(out, read.specular, read.roughness, read.mask);
        break;
    case 3:
        SetColor(out, HeightColor(read.height), read.displacement, read.mask4[3]);
        break;
    default:
        SetColor(out, read.mask4[0], read.mask4[1], read.mask4[2]);
        break;
    }

    return true;
}

// level을 적은 가상 텍스처를 읽는 판의 색이다. 비어 있으면 검정이다.
void ExpectLevel(const VirtualTextureStage& stage, double level, double u,
                 double (&out)[3]) noexcept {
    if (stage.isEnabled) {
        SetColor(out, level / 8.0, MaxLevel / 8.0, u);
    } else {
        SetColor(out, 0.0, 0.0, 0.0);
    }
}

// 보기 모드에서 판이 읽는 level이다. 픽셀 셰이더가 가상 텍스처를 읽지 않으면 거짓이다. 데칼은 색을
// 더하지 않아 아래의 판이 보인다.
bool FindReadLevel(const VirtualTextureStage& stage, uint32 cell, uint32& level) noexcept {
    if (!stage.isEnabled) {
        return false;
    }

    level = static_cast<uint32>(AutomaticLevel);
    if (cell < VirtualTextureKindCount) {
        return true;
    }

    switch (static_cast<VirtualTextureCell>(cell)) {
    case VirtualTextureCell::Masked:
    case VirtualTextureCell::Translucent:
    case VirtualTextureCell::VolumeLit:
    case VirtualTextureCell::MipAutomatic:
        return true;
    case VirtualTextureCell::MipLevel:
        level = static_cast<uint32>(GivenLevel);
        return true;
    case VirtualTextureCell::MipBias:
        level = static_cast<uint32>(BiasedLevel);
        return true;
    case VirtualTextureCell::DerivativeUv:
    case VirtualTextureCell::DerivativeWorld:
        level = static_cast<uint32>(DerivativeLevel);
        return true;
    default:
        return false;
    }
}

// 칸에서 읽은 색 color가 화면에 남기는 색이다. 더하는 판 셋은 배경 위에 쌓인다.
void SetViewColor(uint32 cell, const Vec3& color, double (&out)[3]) noexcept {
    SetColor(out, color.x, color.y, color.z);
    if (static_cast<VirtualTextureCell>(cell) == VirtualTextureCell::Translucent) {
        const Vec3 background = render::VirtualTextureUnreadColor();
        SetColor(out, background.x + 3.0 * color.x, background.y + 3.0 * color.y,
                 background.z + 3.0 * color.z);
    }
}

// 자리 잡은 뒤의 보기 모드다. 읽는 판은 요청한 level을 그대로 얻는다.
bool ExpectView(const VirtualTextureStage& stage, uint32 cell, double u,
                double (&out)[3]) noexcept {
    uint32 level = 0;
    const bool isMasked = static_cast<VirtualTextureCell>(cell) == VirtualTextureCell::Masked;
    if (!FindReadLevel(stage, cell, level)) {
        // 가상 텍스처를 끄면 더하는 판도 회색을 더하고, 잘리는 판은 모두 잘린다.
        const bool drawsUnread = !isMasked;
        SetViewColor(drawsUnread ? cell : 0, render::VirtualTextureUnreadColor(), out);
        return true;
    }

    if (isMasked && IsNear(u, 0.5, EdgeMargin)) {
        return false;
    }

    if (isMasked && u < 0.5) {
        SetViewColor(cell, render::VirtualTextureUnreadColor(), out);
    } else if (stage.viewMode == render::RenderViewMode::VirtualTextureResidency) {
        SetViewColor(cell, render::VirtualTextureResidencyColor(0), out);
    } else {
        SetViewColor(cell, render::VirtualTextureLevelColor(level), out);
    }

    return true;
}

} // namespace

Vec3d VirtualTextureCellCenter(uint32 cell) noexcept {
    const double row = cell / VirtualTextureColumns;
    const double column = cell % VirtualTextureColumns;
    return VirtualTextureSceneCenter +
           Vec3d((0.5 * (VirtualTextureRows - 1) - row) * VirtualTextureCellPitch,
                 (column - 0.5 * (VirtualTextureColumns - 1)) * VirtualTextureCellPitch, 0.0);
}

Quatd VirtualTextureVolumeRotation(uint32 kind) noexcept {
    // 피치, 요, 롤이다.
    constexpr double Angles[VirtualTextureKindCount][3] = {
        {0.0, 0.0, 0.0},    {0.0, 90.0, 0.0},  {0.0, 30.0, 0.0},   {10.0, 0.0, 0.0},
        {0.0, -120.0, 0.0}, {0.0, 0.0, -10.0}, {10.0, 45.0, -5.0}, {-5.0, 180.0, 5.0},
    };
    const double (&angles)[3] = Angles[kind];
    return Rotator<double>(angles[0], angles[1], angles[2]).ToQuaternion();
}

bool ExpectVirtualTexturePixel(const VirtualTextureStage& stage, uint32 cell, double u, double v,
                               double (&out)[3]) noexcept {
    if (u < PlateMargin || u > 1.0 - PlateMargin || v < PlateMargin || v > 1.0 - PlateMargin) {
        return false;
    }

    if (stage.viewMode != render::RenderViewMode::Lit) {
        return ExpectView(stage, cell, u, out);
    }

    if (cell < VirtualTextureKindCount) {
        return ExpectKind(stage, cell, u, v, out);
    }

    switch (static_cast<VirtualTextureCell>(cell)) {
    case VirtualTextureCell::Masked:
        // 왼쪽 절반은 잘려 뒤가 보인다. 비어 있으면 모두 잘린다.
        if (!stage.isEnabled || u < 0.5) {
            SetColor(out, BackgroundColor);
        } else {
            ExpectLevel(stage, AutomaticLevel, u, out);
        }

        return !IsNear(u, 0.5, EdgeMargin);
    case VirtualTextureCell::Translucent:
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] =
                BackgroundColor[channel] + (stage.isEnabled ? AutomaticLevel / 8.0 : 0.0);
        }

        return true;
    case VirtualTextureCell::VertexHeight:
        // 가상 텍스처를 끄면 판은 세계 높이 0으로 내려가고, 가상 텍스처에만 그리던 판이 주 pass에
        // 나와 덮는다.
        if (stage.isEnabled) {
            SetColor(out,
                     HeightColor(VirtualTextureSceneCenter.z - VirtualTextureWriterDepth +
                                 60.0 * u - 40.0 * v),
                     0.0, 0.0);
        } else {
            SetColor(out, WriterColor);
        }

        return true;
    case VirtualTextureCell::VolumeLit:
    case VirtualTextureCell::Decal:
    case VirtualTextureCell::MipAutomatic:
        ExpectLevel(stage, AutomaticLevel, u, out);
        return true;
    case VirtualTextureCell::MipLevel:
        ExpectLevel(stage, GivenLevel, u, out);
        return true;
    case VirtualTextureCell::MipBias:
        ExpectLevel(stage, BiasedLevel, u, out);
        return true;
    case VirtualTextureCell::DerivativeUv:
    case VirtualTextureCell::DerivativeWorld:
        ExpectLevel(stage, DerivativeLevel, u, out);
        return true;
    case VirtualTextureCell::WrongKind:
    case VirtualTextureCell::NoVolume:
    default:
        SetColor(out, 0.0, 0.0, 0.0);
        return true;
    }
}

bool ExpectVirtualTextureBorder(const VirtualTextureStage& stage, uint32 cell,
                                double (&out)[3]) noexcept {
    uint32 level = 0;
    if (stage.viewMode != render::RenderViewMode::VirtualTexturePages ||
        !FindReadLevel(stage, cell, level)) {
        return false;
    }

    constexpr float Scale = render::virtual_texture_view_colors::VirtualTexturePageBorderScale;
    SetViewColor(cell, render::VirtualTextureLevelColor(level) * Scale, out);
    return true;
}

double VirtualTextureTolerance(const VirtualTextureStage& stage, uint32 cell) noexcept {
    return stage.isEnabled && stage.isCompressed && cell < VirtualTextureKindCount
               ? CompressedTolerance
               : UncompressedTolerance;
}

} // namespace sandbox
