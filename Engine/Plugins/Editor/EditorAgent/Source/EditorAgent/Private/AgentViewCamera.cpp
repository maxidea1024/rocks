#include "AgentViewCamera.h"

#include "AgentObjectText.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorViewport/EditorViewportViewFill.h>

namespace rocks::editor {

namespace {

// 사용자의 화면을 모를 때 보는 방향이다(비스듬히 내려다본다).
constexpr double DefaultPitch = -30.0;
constexpr double DefaultYaw = -135.0;
constexpr double DefaultAspect = 16.0 / 9.0;
// 아주 길쭉한 화면도 짧은 변을 남긴다.
constexpr int32 MinShortSide = 16;

IntVec2 SizeOf(int32 side, const Optional<SceneViewCamera>& user) noexcept {
    double aspect = DefaultAspect;
    if (user.HasValue() && user.Value().size.x > 0 && user.Value().size.y > 0) {
        aspect =
            static_cast<double>(user.Value().size.x) / static_cast<double>(user.Value().size.y);
    }

    const double longSide = static_cast<double>(side);
    const int32 shortSide = math::Max(
        MinShortSide,
        static_cast<int32>(math::Round(aspect >= 1.0 ? longSide / aspect : longSide * aspect)));
    return aspect >= 1.0 ? IntVec2(side, shortSide) : IntVec2(shortSide, side);
}

EditorViewportType OrthoTypeOf(const Rotator<double>& rotation) noexcept {
    const Vec3d forward = rotation.Vector();
    EditorViewportType nearest = EditorViewportType::Top;
    double best = -1.0;
    for (const EditorViewportType type :
         {EditorViewportType::Top, EditorViewportType::Bottom, EditorViewportType::Left,
          EditorViewportType::Right, EditorViewportType::Front, EditorViewportType::Back}) {
        const double along = Dot(forward, EditorViewportOrthoRotation(type).Vector());
        if (along > best) {
            best = along;
            nearest = type;
        }
    }

    return nearest;
}

} // namespace

Result<AgentViewShot> MakeAgentViewShot(const AgentViewWish& wish,
                                        const Optional<SceneViewCamera>& user) noexcept {
    using Made = Result<AgentViewShot>;
    AgentViewShot shot;
    shot.size = SizeOf(wish.side, user);
    EditorViewportCamera& camera = shot.camera;
    camera.perspective.rotation = Rotator<double>(DefaultPitch, DefaultYaw, 0.0);
    if (user.HasValue()) {
        const SceneViewCamera& seen = user.Value();
        if (seen.IsPerspective()) {
            camera.perspective.location = seen.location;
            camera.perspective.rotation = seen.rotation;
            camera.fovDegrees = seen.fovDegrees;
        } else if (!wish.at.HasValue() && !wish.rotation.HasValue()) {
            camera.type = OrthoTypeOf(seen.rotation);
            camera.ortho.location = seen.location;
            camera.orthoZoom =
                seen.orthoWidth / static_cast<double>(shot.size.x) * EditorViewportOrthoZoomDivisor;
        }
    }

    if (wish.at.HasValue()) {
        camera.perspective.location = wish.at.Value();
    }

    if (wish.rotation.HasValue()) {
        camera.perspective.rotation = wish.rotation.Value();
    }

    if (wish.focus.HasValue()) {
        const Box<double>& box = wish.focus.Value();
        const auto framed =
            FrameEditorViewportBox(camera, box.Center(), box.HalfExtents(), shot.size, false);
        if (!framed) {
            return Made::Failure(framed.Error());
        }

        camera = framed.Value();
    }

    const Vec3d forward = camera.ViewRotation().Vector();
    return camera.ViewLocation().IsFinite() && forward.IsFinite()
               ? Made::Success(shot)
               : Made::Failure(ErrorCode::InvalidArgument);
}

void WriteAgentView(const SceneViewCamera& camera, IntVec2 size, StringBuilderBase& out) noexcept {
    out.AppendFormat("{}x{} from @{},{},{} rot [{},{},{}]", size.x, size.y,
                     AgentShortNumber(camera.location.x), AgentShortNumber(camera.location.y),
                     AgentShortNumber(camera.location.z), AgentShortNumber(camera.rotation.pitch),
                     AgentShortNumber(camera.rotation.yaw), AgentShortNumber(camera.rotation.roll));
    if (camera.IsPerspective()) {
        out.AppendFormat(" fov {}", AgentShortNumber(camera.fovDegrees));
    } else {
        out.AppendFormat(" orthographic, {} cm wide", AgentShortNumber(camera.orthoWidth));
    }
}

void WriteAgentView(const AgentViewShot& shot, StringBuilderBase& out) noexcept {
    SceneViewCamera camera;
    camera.location = shot.camera.ViewLocation();
    camera.rotation = shot.camera.ViewRotation();
    camera.fovDegrees = shot.camera.fovDegrees;
    if (!shot.camera.IsPerspective()) {
        camera.orthoWidth = shot.camera.OrthoUnitsPerPixel() * static_cast<double>(shot.size.x);
    }

    WriteAgentView(camera, shot.size, out);
}

} // namespace rocks::editor
