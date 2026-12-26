#include <EditorViewport/EditorViewportViewFill.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

// view 채우기·물리 크기·Frame Selected 틀이다(Docs/Design/RocksStrata 37.11절 4·5).
namespace rocks::editor {

namespace {

// 직교 Frame Selected의 확대 배수(UE FocusViewportOnBox의 15 — 짧은 축 × 15)다.
constexpr double FrameOrthoZoomFactor = 15.0;

int32 RoundPixels(float value) noexcept {
    if (!math::IsFinite(value) || value <= 0.0f) {
        return 0;
    }

    const double rounded = math::Floor(static_cast<double>(value) + 0.5);
    constexpr double Largest = static_cast<double>(NumericLimits<int32>::Max());
    return static_cast<int32>(math::Min(rounded, Largest));
}

} // namespace

bool FillEditorViewportView(const EditorViewportCamera& camera,
                            const EditorViewportViewInput& input, render::ViewDesc& view) noexcept {
    if (input.size.x <= 0 || input.size.y <= 0 || input.target.IsNull()) {
        return false;
    }

    view.id = input.id;
    view.editorView = input.editorView;
    view.viewMode = input.viewMode;
    ApplyEditorViewportVisualization(input.visualization, view);
    view.layeredVisualizationPixel = input.pointerPixel;
    // 고정 노출은 편집 view만이다(UE FEditorViewportClient가 자기 ViewFamily에만 싣는다).
    view.fixedExposure = input.editorView && input.exposure.fixed;
    view.fixedExposureEv100 = input.exposure.ev100;
    view.cameraRotation = camera.ViewRotation();
    if (camera.IsPerspective()) {
        view.projection = render::ViewProjection::Perspective;
        view.cameraLocation = camera.perspective.location;
        view.horizontalFov = math::DegreesToRadians(camera.fovDegrees);
    } else {
        // 렌더러는 음수 near를 받지 않는다 — 카메라를 뒤로 물려 앞뒤가 다 보이게 한다.
        view.projection = render::ViewProjection::Orthographic;
        view.cameraLocation = camera.ortho.location -
                              view.cameraRotation.Vector() * EditorViewportOrthoDepthHalfRange;
        view.orthoWidth = camera.OrthoUnitsPerPixel() * static_cast<double>(input.size.x);
        view.orthoNearPlane = 0.0;
        view.orthoFarPlane = EditorViewportOrthoDepthHalfRange * 2.0;
    }

    view.renderSize = input.size;
    view.bufferSize = input.size;
    view.outputTarget = render::RenderTextureRef{input.target.slot};
    view.outputTargetSize = input.size;
    view.frameIndex = input.frameIndex;
    view.cut = input.cut;
    return true;
}

IntVec2 EditorViewportPixelSize(Vec2 layoutSize, float scale) noexcept {
    if (!math::IsFinite(scale) || scale <= 0.0f) {
        return IntVec2();
    }

    return IntVec2(RoundPixels(layoutSize.x * scale), RoundPixels(layoutSize.y * scale));
}

Result<EditorViewportCamera> FrameEditorViewportBox(const EditorViewportCamera& camera,
                                                    const Vec3d& center, const Vec3d& extent,
                                                    IntVec2 viewSize, bool keepOrthoZoom) noexcept {
    double radius = extent.Length();
    if (!center.IsFinite() || !math::IsFinite(radius) || !math::IsFinite(camera.fovDegrees)) {
        return Result<EditorViewportCamera>::Failure(ErrorCode::InvalidArgument);
    }

    EditorViewportCamera framed = camera;
    radius = math::Max(radius, EditorViewportMinFocusRadius);
    const bool sized = viewSize.x > 0 && viewSize.y > 0;
    const double aspect =
        sized ? static_cast<double>(viewSize.x) / static_cast<double>(viewSize.y) : 1.0;
    if (camera.IsPerspective()) {
        // 높이가 폭보다 덜 보이면 그만큼 반경을 키운다.
        if (aspect > 1.0) {
            radius *= aspect;
        }

        const double halfFov = math::DegreesToRadians(camera.fovDegrees * 0.5);
        // UE 거리(구가 높이에 꼭 맞음)에 여백을 곱한다(37.15절 4 — STD235).
        const double distance = radius / math::Tan(halfFov) * EditorViewportFocusPadding;
        framed.perspective.lookAt = center;
        framed.perspective.location = center - camera.perspective.rotation.Vector() * distance;
        if (!framed.perspective.location.IsFinite()) {
            return Result<EditorViewportCamera>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<EditorViewportCamera>::Success(framed);
    }

    framed.ortho.location = center;
    framed.ortho.lookAt = center;
    if (keepOrthoZoom) {
        return Result<EditorViewportCamera>::Success(framed);
    }

    double zoom = EditorViewportDefaultOrthoZoom;
    if (sized) {
        const double minAxis = static_cast<double>(aspect > 1.0 ? viewSize.y : viewSize.x);
        zoom = radius / (minAxis * 0.5) * (minAxis * FrameOrthoZoomFactor);
    }

    framed.orthoZoom = math::Clamp(zoom, EditorViewportMinOrthoZoom, EditorViewportMaxOrthoZoom);
    return Result<EditorViewportCamera>::Success(framed);
}

} // namespace rocks::editor
