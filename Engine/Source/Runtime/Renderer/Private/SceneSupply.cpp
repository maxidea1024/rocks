#include <Renderer/SceneSupply.h>

#include <Core/Math/MathUtility.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <Platform/PlatformMath.h>
#include <Shared/SceneSupplyLayout.h>

// 반투명 pass scene 공급의 CPU 기준이다(Docs/Design/Renderer 28.7절 RS5f).
namespace rocks::render {

static_assert(SceneTextureIdSceneDepth == static_cast<uint32>(material::SceneTextureId::SceneDepth),
              "shader scene depth id matches the material schema");
static_assert(SceneTextureIdSeparateTranslucency ==
                  static_cast<uint32>(material::SceneTextureId::SeparateTranslucency),
              "shader separate translucency id matches the material schema");
static_assert(SceneTextureIdCustomDepth ==
                  static_cast<uint32>(material::SceneTextureId::CustomDepth),
              "shader custom depth id matches the material schema");
static_assert(SceneTextureIdAmbientOcclusion ==
                  static_cast<uint32>(material::SceneTextureId::AmbientOcclusion),
              "shader ambient occlusion id matches the material schema");
static_assert(SceneTextureIdCustomStencil ==
                  static_cast<uint32>(material::SceneTextureId::CustomStencil),
              "shader custom stencil id matches the material schema");

namespace {

double SceneSupplySaturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

double SceneSupplyEncodeChannel(double value) noexcept {
    const double scaled =
        (value > 0.0 ? value : 0.0) * static_cast<double>(SceneColorCopyEncodeScale);
    return SceneSupplySaturate(
        platform::PlatformMath::Pow(scaled, static_cast<double>(SceneColorCopyEncodeExponent)));
}

double SceneSupplyDecodeChannel(double value, double oneOverPreExposure) noexcept {
    return platform::PlatformMath::Pow(value, static_cast<double>(SceneColorCopyDecodeExponent)) *
           static_cast<double>(SceneColorCopyDecodeScale) * oneOverPreExposure;
}

} // namespace

Vec4d EncodeSceneColorCopy(const Vec4d& sceneColor) noexcept {
    return Vec4d(SceneSupplyEncodeChannel(sceneColor.x), SceneSupplyEncodeChannel(sceneColor.y),
                 SceneSupplyEncodeChannel(sceneColor.z), SceneSupplySaturate(sceneColor.w));
}

Vec4d DecodeSceneColorCopy(const Vec4d& encoded, double oneOverPreExposure) noexcept {
    return Vec4d(SceneSupplyDecodeChannel(encoded.x, oneOverPreExposure),
                 SceneSupplyDecodeChannel(encoded.y, oneOverPreExposure),
                 SceneSupplyDecodeChannel(encoded.z, oneOverPreExposure), encoded.w);
}

Vec4d SceneScreenPositionScaleBias(const SceneSupplyView& view) noexcept {
    return Vec4d(view.renderSize.x / view.bufferSize.x * 0.5,
                 -view.renderSize.y / view.bufferSize.y * 0.5,
                 (view.renderSize.y * 0.5 + view.viewRectMin.y) / view.bufferSize.y,
                 (view.renderSize.x * 0.5 + view.viewRectMin.x) / view.bufferSize.x);
}

Vec4d SceneBufferBilinearUvMinMax(const SceneSupplyView& view) noexcept {
    return Vec4d((view.viewRectMin.x + 0.5) / view.bufferSize.x,
                 (view.viewRectMin.y + 0.5) / view.bufferSize.y,
                 (view.viewRectMin.x + view.renderSize.x - 0.5) / view.bufferSize.x,
                 (view.viewRectMin.y + view.renderSize.y - 0.5) / view.bufferSize.y);
}

Vec2d SceneScreenAlignedUv(const Vec4d& clipPosition, const SceneSupplyView& view) noexcept {
    const Vec4d scaleBias = SceneScreenPositionScaleBias(view);
    return Vec2d(clipPosition.x / clipPosition.w * scaleBias.x + scaleBias.w,
                 clipPosition.y / clipPosition.w * scaleBias.y + scaleBias.z);
}

Vec2d SceneScreenUvFromOffsetFraction(const Vec4d& clipPosition, const Vec2d& offsetFraction,
                                      const SceneSupplyView& view) noexcept {
    const Vec4d scaleBias = SceneScreenPositionScaleBias(view);
    const double limit = static_cast<double>(SceneScreenUvOffsetNdcLimit);
    const double ndcX =
        math::Clamp(clipPosition.x / clipPosition.w +
                        offsetFraction.x * static_cast<double>(SceneScreenUvOffsetNdcScaleX),
                    -limit, limit);
    const double ndcY =
        math::Clamp(clipPosition.y / clipPosition.w +
                        offsetFraction.y * static_cast<double>(SceneScreenUvOffsetNdcScaleY),
                    -limit, limit);
    return Vec2d(ndcX * scaleBias.x + scaleBias.w, ndcY * scaleBias.y + scaleBias.z);
}

Vec2d SceneViewportUvToBufferUv(const Vec2d& viewportUv, const SceneSupplyView& view) noexcept {
    return Vec2d((viewportUv.x * view.renderSize.x + view.viewRectMin.x) / view.bufferSize.x,
                 (viewportUv.y * view.renderSize.y + view.viewRectMin.y) / view.bufferSize.y);
}

Vec2d SceneClampToBufferBilinear(const Vec2d& bufferUv, const SceneSupplyView& view) noexcept {
    const Vec4d bounds = SceneBufferBilinearUvMinMax(view);
    return Vec2d(math::Clamp(bufferUv.x, bounds.x, bounds.z),
                 math::Clamp(bufferUv.y, bounds.y, bounds.w));
}

Vec2d SceneSvPositionToBufferUv(const Vec2d& svPosition, const SceneSupplyView& view) noexcept {
    return Vec2d(svPosition.x / view.bufferSize.x, svPosition.y / view.bufferSize.y);
}

IntVec2 ScenePointTexel(const Vec2d& bufferUv, IntVec2 size) noexcept {
    const auto axis = [](double uv, int32 extent) noexcept {
        const double texel = math::Floor(uv * static_cast<double>(extent));
        return static_cast<int32>(math::Clamp(texel, 0.0, static_cast<double>(extent - 1)));
    };
    return IntVec2(axis(bufferUv.x, size.x), axis(bufferUv.y, size.y));
}

Vec4d SceneTextureLookupValue(uint32 sceneTextureId, double sceneDepth,
                              double customDepth) noexcept {
    if (sceneTextureId == SceneTextureIdSceneDepth) {
        return Vec4d(sceneDepth, sceneDepth, sceneDepth, sceneDepth);
    }

    if (sceneTextureId == SceneTextureIdCustomDepth) {
        return Vec4d(customDepth, customDepth, customDepth, customDepth);
    }

    if (sceneTextureId == SceneTextureIdSeparateTranslucency ||
        sceneTextureId == SceneTextureIdAmbientOcclusion) {
        return Vec4d(1.0, 1.0, 1.0, 1.0);
    }

    return Vec4d(0.0, 0.0, 0.0, 0.0);
}

} // namespace rocks::render
