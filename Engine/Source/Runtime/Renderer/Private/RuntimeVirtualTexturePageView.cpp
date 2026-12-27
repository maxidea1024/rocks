#include <Renderer/RuntimeVirtualTexturePageView.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector4.h>
#include <Renderer/RuntimeVirtualTextureSpace.h>
#include <Renderer/RuntimeVirtualTextures.h>
#include <RendererShaders/RendererShaderParameters.h>

namespace rocks::render {

namespace {

// 볼륨의 윗면과 아랫면에 놓인 표면이 정점 오차로 잘리지 않게 깊이를 양쪽으로 넓히는
// 거리다(볼륨 두께에 대한 비율과 하한 cm). 두께가 없는 볼륨도 이 덕분에 그려진다.
constexpr double PageViewPaddingRatio = 1.0e-4;
constexpr double PageViewMinPadding = 0.01;

} // namespace

RadiaCardView MakeRuntimeVirtualTexturePageView(const RuntimeVirtualTextureShape& shape,
                                                const VirtualTexturePage& page,
                                                IntVec2 origin) noexcept {
    const RuntimeVirtualTextureSpace space(shape.localToWorld);
    const Box<double> bounds = space.PageBox(shape.tiles, shape.layout.pool, page);
    const Vec3d size = bounds.Size();
    const Vec3d right = space.axes[0];
    const Vec3d up = space.axes[1] * -1.0;
    const Vec3d forward = space.axes[2] * -1.0;
    const double padding = math::Max(size.z * PageViewPaddingRatio, PageViewMinPadding);
    const double depth = size.z + 2.0 * padding;

    RadiaCardView view;
    const uint32 padded = shape.layout.pool.PaddedTileSize();
    view.rect.x = static_cast<uint32>(origin.x);
    view.rect.y = static_cast<uint32>(origin.y);
    view.rect.width = padded;
    view.rect.height = padded;
    view.cameraLocation =
        space.ToWorld(Vec3d(0.5 * (bounds.min.x + bounds.max.x),
                            0.5 * (bounds.min.y + bounds.max.y), bounds.max.z + padding));
    // 행 벡터 p·M = (dot(p, 오른쪽), dot(p, 위), dot(p, 앞))이다.
    view.translatedWorldToView = Mat4d::FromColumns(
        Vector4<double>(right.x, right.y, right.z, 0.0), Vector4<double>(up.x, up.y, up.z, 0.0),
        Vector4<double>(forward.x, forward.y, forward.z, 0.0), Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.viewToTranslatedWorld = view.translatedWorldToView.Transposed();
    // reversed-Z다: 카메라에서 1, 가장 먼 곳에서 0이다.
    view.viewToClip = Mat4d::FromColumns(
        Vector4<double>(2.0 / size.x, 0.0, 0.0, 0.0), Vector4<double>(0.0, 2.0 / size.y, 0.0, 0.0),
        Vector4<double>(0.0, 0.0, -1.0 / depth, 1.0), Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.clipToView = Mat4d::FromColumns(
        Vector4<double>(0.5 * size.x, 0.0, 0.0, 0.0), Vector4<double>(0.0, 0.5 * size.y, 0.0, 0.0),
        Vector4<double>(0.0, 0.0, -depth, depth), Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.translatedWorldToClip = view.translatedWorldToView * view.viewToClip;
    view.clipToTranslatedWorld = view.clipToView * view.viewToTranslatedWorld;
    return view;
}

void MakeRuntimeVirtualTexturePageViewConstants(const RadiaCardView& view, IntVec2 gridSize,
                                                const ViewConstants& scene,
                                                ViewConstants& out) noexcept {
    // 노출은 읽는 화면이 정하므로 타일에는 넣지 않는다.
    constexpr float NoExposure = 1.0f;
    MakeRadiaCardViewConstants(view, static_cast<uint32>(gridSize.x), NoExposure, scene, out);
    out.invBufferSize = {1.0f / static_cast<float>(gridSize.x),
                         1.0f / static_cast<float>(gridSize.y)};
    // 음수 배율이 홀수인 볼륨은 화면의 감는 방향이 뒤집힌다. 양면 머티리얼의 앞뒤를 바로잡는다.
    if (view.translatedWorldToView.Determinant() < 0.0) {
        out.viewFlags |= ViewFlagMirrored;
    }
}

RuntimeVirtualTexturePassConstants
MakeRuntimeVirtualTexturePassConstants(const RuntimeVirtualTextureShape& shape,
                                       const VirtualTexturePage& page) noexcept {
    const RuntimeVirtualTextureSpace space(shape.localToWorld);
    const Vec3d size = space.PageBox(shape.tiles, shape.layout.pool, page).Size();
    const double padded = static_cast<double>(shape.layout.pool.PaddedTileSize());
    const RuntimeVirtualTextureSpace::HeightRange height = space.WorldHeight();
    const Vec4 custom = shape.values.customMaterialData;

    RuntimeVirtualTexturePassConstants constants = {};
    constants.runtimeVirtualTextureCustomData = {custom.x, custom.y, custom.z, custom.w};
    constants.runtimeVirtualTexturePage = {
        static_cast<float>(size.x / padded), static_cast<float>(size.y / padded),
        static_cast<float>(page.level), static_cast<float>(shape.maxLevel)};
    constants.runtimeVirtualTextureHeight = {static_cast<float>(1.0 / height.size),
                                             static_cast<float>(height.lowest), 0.0f, 0.0f};
    return constants;
}

} // namespace rocks::render
