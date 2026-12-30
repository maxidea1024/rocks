#include "TerrainDisplayJudge.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Display/TerrainDisplayMaterials.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogTerrainDisplayJudge{"Sandbox.TerrainDisplay"};

// 견줄 픽셀의 간격이다(가로와 세로).
constexpr int32 DisplayProbeStep = 4;

// component 가장자리에서 빼는 너비(quad)다. 가장자리 한 칸은 칠과 영역이 0으로 줄어든다.
constexpr double DisplayEdgeMargin = 1.5;

// component마다 이보다 적게 보이면 카메라가 잘못된 것이다.
constexpr uint32 DisplayMinimumPerComponent = 200;

// 보기 화면이 바탕과 이만큼(0–255) 다른 픽셀이 이 수보다 많아야 견준 것이 뜻이 있다.
constexpr double DisplayTellingDifference = 24.0;
constexpr uint32 DisplayMinimumTelling = 500;

// 있어야 할 색과의 채널 차이 상한이다(0–255). 게임 view는 같은 그림이라 더 좁다.
constexpr double DisplayColorTolerance = 8.0;
constexpr double DisplayGameTolerance = 3.0;

// 표시 없는 지형(M_TerrainHoles)이 Unlit 보기에서 내는 값이다: 바탕 색 (0.08, 0.4, 0.12)에 반사
// 0.45 · F0(specular 0.5)과 발광 0.01을 더한다.
constexpr float DisplayPlainExtra = 0.45f * 0.08f * 0.5f + 0.01f;
constexpr LinearColor DisplayPlainColor(0.08f + DisplayPlainExtra, 0.4f + DisplayPlainExtra,
                                        0.12f + DisplayPlainExtra, 1.0f);

// 줄무늬와 붓 테두리의 경계에서 빼는 너비(quad)다. 1280 × 720 화면에서 2 픽셀쯤이다.
constexpr double DisplayStripeMargin = 0.2;
constexpr double DisplayRingMargin = 0.4;

// Layer Usage의 줄 수다(M_TerrainLayerUsage — UE와 같다).
constexpr double DisplayStripesPerComponent = 16.0;

// 표시 값의 지수다. Unlit 보기는 선형 색에 이 지수만 쓴다.
constexpr double DisplayGamma = 2.2;

// 조명을 받는 표시 머티리얼(specular 0.2)이 Unlit 보기에서 바탕 색에 더하는 값이다: 0.45 · F0.
constexpr float DisplayLitSpecular = 0.45f * 0.08f * 0.2f;

// make_terrain_editor.py의 색과 opacity다.
constexpr LinearColor DisplayRegionColor(1.0f, 0.5f, 0.5f, 1.0f);
constexpr LinearColor DisplayComponentColor(1.0f, 0.45f, 0.05f, 1.0f);
constexpr LinearColor DisplayContributionColor(0.05f, 0.8f, 0.1f, 1.0f);
constexpr LinearColor DisplayBrushColor(0.05f, 0.35f, 1.0f, 1.0f);
constexpr LinearColor DisplayRefusedColor(1.0f, 0.05f, 0.02f, 1.0f);
constexpr LinearColor DisplayBlack(0.0f, 0.0f, 0.0f, 1.0f);
constexpr float DisplayRegionOpacity = 0.5f;
constexpr float DisplayComponentOpacity = 0.35f;
constexpr float DisplayMaskOpacity = 0.6f;
constexpr float DisplayContributionOpacity = 0.6f;
constexpr float DisplayBrushOpacity = 0.45f;

// wireframe 화면에서 모서리로 바뀐 픽셀의 비율이다. 모서리는 한 픽셀이라, quad 하나가 p 픽셀이면
// 가로와 세로와 대각선이 (2 + √2) / p만큼 덮는다. 모서리의 깊이가 면과 같아 일부는 가려지므로
// LOD 0에서 그 값의 1/3부터 받는다. LOD 3으로 고정한 component는 삼각형이 커서 LOD 0의 절반보다
// 적다.
constexpr double DisplayWireEdgesPerQuad = 3.41421356;
constexpr double DisplayWireMinimumShare = 1.0 / 3.0;
constexpr double DisplayWireMaximum = 0.7;
constexpr double DisplayWireCoarseRatio = 0.5;
constexpr int32 DisplayWireCoarseLod = 3;

// LOD가 다른 component의 경계에서 비어도 되는 픽셀 수다. 정점의 격자 반올림이 만드는 틈은 1/512
// 픽셀쯤이라 화면 전체에서 몇 개뿐이다(1920 × 1080에서 하나). 진짜 틈은 이보다 훨씬 많다.
constexpr uint32 DisplayMaximumJunctionPixels = 8;

// Error로 자세히 남기는 어긋난 픽셀 수의 상한이다.
constexpr uint32 DisplayMaxReported = 6;

float DisplayToLinear(uint8 value) noexcept {
    return static_cast<float>(platform::PlatformMath::Pow(value / 255.0, DisplayGamma));
}

double DisplayToByte(float value) noexcept {
    const double clamped = math::Clamp(static_cast<double>(value), 0.0, 1.0);
    return platform::PlatformMath::Pow(clamped, 1.0 / DisplayGamma) * 255.0;
}

LinearColor DisplayColorAt(const ShowcasePicture& picture,
                           const TerrainDisplayProbe& probe) noexcept {
    const uint8* const pixel = picture.At(probe.pixelX, probe.pixelY);
    return LinearColor(DisplayToLinear(pixel[0]), DisplayToLinear(pixel[1]),
                       DisplayToLinear(pixel[2]), 1.0f);
}

// 화면 값(0–255)으로 가장 크게 벌어진 채널의 차이다.
double DisplayDistance(const LinearColor& a, const LinearColor& b) noexcept {
    return math::Max(math::Abs(DisplayToByte(a.r) - DisplayToByte(b.r)),
                     math::Max(math::Abs(DisplayToByte(a.g) - DisplayToByte(b.g)),
                               math::Abs(DisplayToByte(a.b) - DisplayToByte(b.b))));
}

LinearColor DisplayOver(const LinearColor& base, const LinearColor& color, float opacity) noexcept {
    return LinearColor(base.r + (color.r - base.r) * opacity, base.g + (color.g - base.g) * opacity,
                       base.b + (color.b - base.b) * opacity, 1.0f);
}

LinearColor DisplayLit(float red, float green, float blue) noexcept {
    return LinearColor(red + DisplayLitSpecular, green + DisplayLitSpecular,
                       blue + DisplayLitSpecular, 1.0f);
}

// 표시 텍스처가 담는 값이다(8 bit).
float DisplayStored(float value) noexcept {
    return static_cast<float>(static_cast<int32>(value * 255.0f + 0.5f)) / 255.0f;
}

} // namespace

StringView TerrainDisplayJudge::NameOf(TerrainDisplayStage stage) noexcept {
    switch (stage) {
    case TerrainDisplayStage::Plain:
        return "Plain";
    case TerrainDisplayStage::LayerDebug:
        return "LayerDebug";
    case TerrainDisplayStage::LayerDensity:
        return "LayerDensity";
    case TerrainDisplayStage::LayerUsage:
        return "LayerUsage";
    case TerrainDisplayStage::Lod:
        return "Lod";
    case TerrainDisplayStage::Wireframe:
        return "Wireframe";
    case TerrainDisplayStage::Contribution:
        return "Contribution";
    case TerrainDisplayStage::Selection:
        return "Selection";
    case TerrainDisplayStage::Mask:
        return "Mask";
    case TerrainDisplayStage::MaskInverted:
        return "MaskInverted";
    case TerrainDisplayStage::Brush:
        return "Brush";
    case TerrainDisplayStage::BrushHard:
        return "BrushHard";
    case TerrainDisplayStage::BrushAlpha:
        return "BrushAlpha";
    case TerrainDisplayStage::BrushPattern:
        return "BrushPattern";
    case TerrainDisplayStage::ComponentBrush:
        return "ComponentBrush";
    case TerrainDisplayStage::GameView:
        return "GameView";
    case TerrainDisplayStage::Lit:
        return "Lit";
    case TerrainDisplayStage::Count:
        break;
    }

    return "Unknown";
}

Result<void> TerrainDisplayJudge::Gather(const CameraView& camera, const Transform& terrainToWorld,
                                         int32 width, int32 height) noexcept {
    probes_.Clear();
    pixelsPerQuad_ = 0.0;
    auto map = TerrainDisplayScreenMap::Make(camera, terrainToWorld, width, height);
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    map_ = map.Value();
    uint32 counts[TerrainDisplayFacts::ComponentCount] = {};
    for (int32 y = DisplayProbeStep / 2; y < height; y += DisplayProbeStep) {
        for (int32 x = DisplayProbeStep / 2; x < width; x += DisplayProbeStep) {
            TerrainDisplayProbe probe;
            probe.pixelX = x;
            probe.pixelY = y;
            if (!map_.VertexAt(x, y, probe.vertexX, probe.vertexY)) {
                continue;
            }

            constexpr double Quads = TerrainDisplayFacts::ComponentQuads;
            if (probe.vertexX < 0.0 || probe.vertexY < 0.0 ||
                probe.vertexX >= TerrainDisplayFacts::SideQuads ||
                probe.vertexY >= TerrainDisplayFacts::SideQuads) {
                continue;
            }

            const auto column = static_cast<int32>(probe.vertexX / Quads);
            const auto row = static_cast<int32>(probe.vertexY / Quads);
            const double insideX = probe.vertexX - column * Quads;
            const double insideY = probe.vertexY - row * Quads;
            if (math::Min(insideX, insideY) < DisplayEdgeMargin ||
                math::Max(insideX, insideY) > Quads - DisplayEdgeMargin) {
                continue;
            }

            probe.component =
                static_cast<usize>(row * TerrainDisplayFacts::ComponentsPerSide + column);
            ++counts[probe.component];
            if (pixelsPerQuad_ == 0.0 && !probes_.IsEmpty() && probes_.Last().pixelY == y &&
                probes_.Last().pixelX == x - DisplayProbeStep) {
                const double across = probe.vertexX - probes_.Last().vertexX;
                const double down = probe.vertexY - probes_.Last().vertexY;
                pixelsPerQuad_ = DisplayProbeStep / math::Sqrt(across * across + down * down);
            }

            if (auto pushed = probes_.TryPushBack(probe); !pushed) {
                return pushed;
            }
        }
    }

    for (const uint32 count : counts) {
        if (count < DisplayMinimumPerComponent) {
            Log::Error(LogTerrainDisplayJudge,
                       "The camera does not show every terrain component ({Count} pixels of one, "
                       "at least {Minimum})",
                       count, DisplayMinimumPerComponent);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

bool TerrainDisplayJudge::ExpectStripe(const TerrainDisplayProbe& probe,
                                       LinearColor& out) const noexcept {
    const TerrainDisplayComponentFacts& facts = facts_.components[probe.component];
    if (facts.layerCount == 0) {
        out = DisplayLit(0.0f, 0.0f, 0.0f);
        return true;
    }

    // 이웃한 component는 방향이 바뀌고, 줄은 component의 첫 정점부터 센다.
    const bool vertical = ((facts.key.x ^ facts.key.y) & 1) != 0;
    const double origin =
        (vertical ? facts.key.y : facts.key.x) * double{TerrainDisplayFacts::ComponentQuads};
    const double width = TerrainDisplayFacts::ComponentQuads / DisplayStripesPerComponent;
    const double along = (vertical ? probe.vertexY : probe.vertexX) - origin;
    const auto stripe = static_cast<int32>(along / width);
    const double inside = along - stripe * width;
    if (inside < DisplayStripeMargin || inside > width - DisplayStripeMargin) {
        return false;
    }

    const LinearColor& color = facts.usageColors[static_cast<usize>(stripe) % facts.layerCount];
    out = DisplayLit(color.r, color.g, color.b);
    return true;
}

bool TerrainDisplayJudge::ExpectBrush(const TerrainBrushDisplay& brush,
                                      const TerrainDisplayProbe& probe, const LinearColor& base,
                                      LinearColor& out) const noexcept {
    const double x = probe.vertexX - brush.center.x;
    const double y = probe.vertexY - brush.center.y;
    const double distance = math::Sqrt(x * x + y * y);
    if (math::Abs(distance - brush.radius) < DisplayRingMargin) {
        return false;
    }

    // 8.1절의 Smooth 식이다. 안쪽 원 안은 1, 바깥 원 밖은 0이다. 그림이 있으면 곱한다.
    const double fade = double{brush.radius} * brush.falloff;
    double left = distance < brush.radius ? 1.0 : 0.0;
    if (fade > 0.0) {
        left = math::Clamp((brush.radius - distance) / fade, 0.0, 1.0);
        left = left * left * (3.0 - 2.0 * left);
    }

    if (brush.image) {
        const TerrainImagePlacement& placed = brush.placement;
        const Vec2d texel = placed.TexelAt(Vec2d(probe.vertexX, probe.vertexY));
        // 한 번 찍는 그림은 끝 texel의 가운데에서 바로 0이 된다. 그 경계는 견주지 않는다.
        const double margin = DisplayRingMargin * math::Sqrt(placed.axisX.x * placed.axisX.x +
                                                             placed.axisX.y * placed.axisX.y);
        const auto isNearEnd = [margin](double at, int32 size) noexcept {
            return math::Abs(at) < margin || math::Abs(at - (size - 1)) < margin;
        };
        if (!placed.repeats &&
            (isNearEnd(texel.x, placed.size.x) || isNearEnd(texel.y, placed.size.y))) {
            return false;
        }

        left *= placed.Covers(texel) ? double{brush.image->Sample(texel)} : 0.0;
    }

    out = DisplayOver(base, brush.canPaint ? DisplayBrushColor : DisplayRefusedColor,
                      static_cast<float>(left) * DisplayBrushOpacity);
    return true;
}

bool TerrainDisplayJudge::Expect(TerrainDisplayStage stage, const TerrainDisplayProbe& probe,
                                 const LinearColor& base, LinearColor& out) const noexcept {
    const TerrainDisplayComponentFacts& facts = facts_.components[probe.component];
    const float region = DisplayStored(facts.region);
    out = base;
    switch (stage) {
    case TerrainDisplayStage::LayerDebug: {
        const auto weight = [&](mountain::MountainLayer layer) noexcept {
            return static_cast<float>(
                merged_.SampleWeight(static_cast<usize>(layer), probe.vertexX, probe.vertexY) /
                255.0);
        };
        out = DisplayLit(weight(mountain::MountainLayer::Grass),
                         weight(mountain::MountainLayer::Rock),
                         weight(mountain::MountainLayer::Snow));
        return true;
    }

    case TerrainDisplayStage::LayerDensity:
        out = TerrainDisplayMaterials::DensityColor(facts.layerCount);
        return true;
    case TerrainDisplayStage::LayerUsage:
        return ExpectStripe(probe, out);
    case TerrainDisplayStage::Lod:
        out = TerrainDisplayMaterials::LodColor(
            facts.forcedLod >= 0 ? static_cast<usize>(facts.forcedLod) : 0, facts.forcedLod >= 0);
        return true;
    case TerrainDisplayStage::Contribution:
        // 풀을 칠한 곳은 그만큼 초록이고, 나머지는 어둡다.
        out = facts.grassWeight != 0
                  ? DisplayOver(base, DisplayContributionColor,
                                facts.grassWeight / 255.0f * DisplayContributionOpacity)
                  : DisplayOver(base, DisplayBlack, DisplayContributionOpacity);
        return true;
    case TerrainDisplayStage::Selection:
        out = DisplayOver(out, DisplayRegionColor, region * DisplayRegionOpacity);
        out =
            facts.selected ? DisplayOver(out, DisplayComponentColor, DisplayComponentOpacity) : out;
        return true;
    case TerrainDisplayStage::Mask:
        out = DisplayOver(base, DisplayBlack, (1.0f - region) * DisplayMaskOpacity);
        return true;
    case TerrainDisplayStage::MaskInverted:
        out = DisplayOver(base, DisplayBlack, region * DisplayMaskOpacity);
        return true;
    case TerrainDisplayStage::Brush:
        return ExpectBrush(facts_.softBrush, probe, base, out);
    case TerrainDisplayStage::BrushHard:
        return ExpectBrush(facts_.hardBrush, probe, base, out);
    case TerrainDisplayStage::BrushAlpha:
        return ExpectBrush(facts_.alphaBrush, probe, base, out);
    case TerrainDisplayStage::BrushPattern:
        return ExpectBrush(facts_.patternBrush, probe, base, out);
    case TerrainDisplayStage::ComponentBrush:
        out = facts.pointed ? DisplayOver(base, TerrainDisplayMaterials::ComponentBrushColor(true),
                                          DisplayComponentOpacity)
                            : base;
        return true;
    case TerrainDisplayStage::GameView:
        return true;
    case TerrainDisplayStage::Plain:
    case TerrainDisplayStage::Wireframe:
    case TerrainDisplayStage::Lit:
    case TerrainDisplayStage::Count:
        break;
    }

    return false;
}

bool TerrainDisplayJudge::AcceptPlain(const ShowcasePicture& plain) const noexcept {
    double sums[3] = {};
    uint32 wrong = 0;
    for (const TerrainDisplayProbe& probe : probes_) {
        const uint8* const pixel = plain.At(probe.pixelX, probe.pixelY);
        for (usize channel = 0; channel < 3; ++channel) {
            sums[channel] += pixel[channel];
        }

        const LinearColor seen = DisplayColorAt(plain, probe);
        wrong += DisplayDistance(seen, DisplayPlainColor) > DisplayColorTolerance ? 1 : 0;
    }

    const double count = static_cast<double>(probes_.Size());
    if (wrong != 0) {
        Log::Error(LogTerrainDisplayJudge,
                   "The terrain without an editor display should be ({WantedRed}, {WantedGreen}, "
                   "{WantedBlue}): {Wrong} of {Count} pixels are not, and the mean is ({Red}, "
                   "{Green}, {Blue})",
                   DisplayToByte(DisplayPlainColor.r), DisplayToByte(DisplayPlainColor.g),
                   DisplayToByte(DisplayPlainColor.b), wrong, probes_.Size(), sums[0] / count,
                   sums[1] / count, sums[2] / count);
        return false;
    }

    Log::Info(LogTerrainDisplayJudge, "Plain: {Compared} pixels match", probes_.Size());
    return AcceptCoverage(plain);
}

bool TerrainDisplayJudge::IsLodBorder(double vertexX, double vertexY,
                                      double margin) const noexcept {
    constexpr double Quads = TerrainDisplayFacts::ComponentQuads;
    int32 finest = 0;
    int32 coarsest = 0;
    bool found = false;
    for (const TerrainDisplayComponentFacts& facts : facts_.components) {
        const double x = vertexX - facts.key.x * Quads;
        const double y = vertexY - facts.key.y * Quads;
        if (math::Min(x, y) < -margin || math::Max(x, y) > Quads + margin) {
            continue;
        }

        // 고정하지 않은 component는 이 카메라에서 LOD 0이다(Lod 화면이 확인한다).
        const int32 lod = math::Max(facts.forcedLod, 0);
        finest = found ? math::Min(finest, lod) : lod;
        coarsest = found ? math::Max(coarsest, lod) : lod;
        found = true;
    }

    return finest != coarsest;
}

bool TerrainDisplayJudge::AcceptCoverage(const ShowcasePicture& plain) const noexcept {
    // 지형의 바깥 가장자리에서 한 픽셀은 배경과 섞이므로 뺀다.
    const double margin = 1.0 / pixelsPerQuad_;
    constexpr double Side = TerrainDisplayFacts::SideQuads;
    uint32 compared = 0;
    uint32 junctions = 0;
    uint32 holes = 0;
    for (int32 y = 0; y < map_.Height(); ++y) {
        for (int32 x = 0; x < map_.Width(); ++x) {
            TerrainDisplayProbe probe;
            probe.pixelX = x;
            probe.pixelY = y;
            if (!map_.VertexAt(x, y, probe.vertexX, probe.vertexY) ||
                math::Min(probe.vertexX, probe.vertexY) < margin ||
                math::Max(probe.vertexX, probe.vertexY) > Side - margin) {
                continue;
            }

            ++compared;
            if (DisplayDistance(DisplayColorAt(plain, probe), DisplayPlainColor) <=
                DisplayColorTolerance) {
                continue;
            }

            if (IsLodBorder(probe.vertexX, probe.vertexY, margin)) {
                ++junctions;
                continue;
            }

            ++holes;
            if (holes <= DisplayMaxReported) {
                Log::Error(LogTerrainDisplayJudge,
                           "The terrain has a hole at the pixel ({X}, {Y}), vertex ({VertexX}, "
                           "{VertexY})",
                           x, y, probe.vertexX, probe.vertexY);
            }
        }
    }

    if (holes != 0 || junctions > DisplayMaximumJunctionPixels) {
        Log::Error(LogTerrainDisplayJudge,
                   "The terrain does not cover {Holes} of {Compared} pixels, and {Junctions} more "
                   "between forced LODs (at most {Maximum})",
                   holes, compared, junctions, DisplayMaximumJunctionPixels);
        return false;
    }

    Log::Info(LogTerrainDisplayJudge,
              "Plain: the terrain covers {Compared} pixels, except {Junctions} between forced LODs",
              compared, junctions);
    return true;
}

bool TerrainDisplayJudge::AcceptWireframe(const ShowcasePicture& picture,
                                          const ShowcasePicture& plain) const noexcept {
    uint32 fineCount = 0;
    uint32 fineEdges = 0;
    uint32 coarseCount = 0;
    uint32 coarseEdges = 0;
    uint32 wrongColor = 0;
    for (const TerrainDisplayProbe& probe : probes_) {
        const LinearColor before = DisplayColorAt(plain, probe);
        const LinearColor after = DisplayColorAt(picture, probe);
        const bool edge = DisplayDistance(before, after) >= DisplayTellingDifference;
        // 모서리는 파랑이라 파랑이 늘고 초록이 준다.
        wrongColor += edge && (after.b <= before.b || after.g >= before.g) ? 1 : 0;
        const int32 lod = facts_.components[probe.component].forcedLod;
        if (lod == DisplayWireCoarseLod) {
            ++coarseCount;
            coarseEdges += edge ? 1 : 0;
        } else if (lod <= 0) {
            ++fineCount;
            fineEdges += edge ? 1 : 0;
        }
    }

    const double fine = fineCount != 0 ? static_cast<double>(fineEdges) / fineCount : 0.0;
    const double coarse = coarseCount != 0 ? static_cast<double>(coarseEdges) / coarseCount : 1.0;
    const double expected =
        pixelsPerQuad_ > 0.0 ? DisplayWireEdgesPerQuad / pixelsPerQuad_ : DisplayWireMaximum;
    const double minimum = expected * DisplayWireMinimumShare;
    if (fine >= minimum && fine <= DisplayWireMaximum && coarse <= fine * DisplayWireCoarseRatio &&
        wrongColor == 0) {
        Log::Info(LogTerrainDisplayJudge,
                  "Wireframe: edges cover {Fine} of the finest triangles (about {Expected} "
                  "expected) and {Coarse} of the coarsest",
                  fine, expected, coarse);
        return true;
    }

    Log::Error(LogTerrainDisplayJudge,
               "The wireframe is wrong: edges cover {Fine} of the finest triangles (at least "
               "{Minimum}) and {Coarse} of the coarsest, {Wrong} edge pixels are not blue",
               fine, minimum, coarse, wrongColor);
    return false;
}

bool TerrainDisplayJudge::Accept(TerrainDisplayStage stage, const ShowcasePicture& picture,
                                 const ShowcasePicture& plain) const noexcept {
    if (stage == TerrainDisplayStage::Plain) {
        return AcceptPlain(plain);
    }

    if (stage == TerrainDisplayStage::Wireframe) {
        return AcceptWireframe(picture, plain);
    }

    if (stage == TerrainDisplayStage::Lit) {
        Log::Info(LogTerrainDisplayJudge, "Lit: saved for a person to look at, not judged");
        return true;
    }

    const bool game = stage == TerrainDisplayStage::GameView;
    const double tolerance = game ? DisplayGameTolerance : DisplayColorTolerance;
    const StringView name = NameOf(stage);
    uint32 compared = 0;
    uint32 telling = 0;
    uint32 mismatches = 0;
    double largest = 0.0;
    for (const TerrainDisplayProbe& probe : probes_) {
        const LinearColor base = DisplayColorAt(plain, probe);
        LinearColor expected;
        if (!Expect(stage, probe, base, expected)) {
            continue;
        }

        const LinearColor seen = DisplayColorAt(picture, probe);
        const double difference = DisplayDistance(seen, expected);
        ++compared;
        telling += DisplayDistance(expected, base) >= DisplayTellingDifference ? 1 : 0;
        largest = math::Max(largest, difference);
        if (difference <= tolerance) {
            continue;
        }

        ++mismatches;
        if (mismatches <= DisplayMaxReported) {
            Log::Error(LogTerrainDisplayJudge,
                       "{Stage}: the pixel ({X}, {Y}) at vertex ({VertexX}, {VertexY}) is "
                       "({Red}, {Green}, {Blue}) but should be ({WantedRed}, {WantedGreen}, "
                       "{WantedBlue})",
                       name, probe.pixelX, probe.pixelY, probe.vertexX, probe.vertexY,
                       DisplayToByte(seen.r), DisplayToByte(seen.g), DisplayToByte(seen.b),
                       DisplayToByte(expected.r), DisplayToByte(expected.g),
                       DisplayToByte(expected.b));
        }
    }

    const bool enough = compared != 0 && (game || telling >= DisplayMinimumTelling);
    if (!enough) {
        Log::Error(LogTerrainDisplayJudge,
                   "{Stage}: only {Telling} of {Compared} pixels should differ from the plain "
                   "terrain (at least {Minimum})",
                   name, telling, compared, DisplayMinimumTelling);
    }

    if (mismatches != 0) {
        Log::Error(LogTerrainDisplayJudge, "{Stage}: {Mismatches} of {Compared} pixels are wrong",
                   name, mismatches, compared);
    }

    if (!enough || mismatches != 0) {
        return false;
    }

    Log::Info(LogTerrainDisplayJudge,
              "{Stage}: {Compared} pixels match (largest difference {Largest} of 255)", name,
              compared, largest);
    return true;
}

} // namespace sandbox
