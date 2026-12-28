#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <World/Camera/NearClipPlane.h>

namespace rocks {

namespace {

// 콘솔과 설정이 넣을 수 있는 범위(cm)다. 아래 끝은 UE SetNearClipPlane의 MinClipPlane이다.
constexpr float MinNearClipPlane = 1.0f;
constexpr float MaxNearClipPlane = 100000.0f;

constinit CVar<float> NearClipPlaneVar =
    cvar::Var("world.camera.near_clip_plane", 10.0f)
        .Help("Near clip distance in cm of perspective cameras that do not set their own (UE "
              "r.SetNearClipPlane).")
        .Range(MinNearClipPlane, MaxNearClipPlane)
        .Clamp();

} // namespace

double GlobalPerspectiveNearClipPlane() noexcept {
    // 설정 문맥 없이 도는 도구와 시험은 기본값을 쓴다.
    return static_cast<double>(NearClipPlaneVar.GetOrDefault());
}

double ResolvePerspectiveNearClipPlane(double nearClipPlane) noexcept {
    return nearClipPlane > 0.0 ? nearClipPlane : GlobalPerspectiveNearClipPlane();
}

Result<void> RegisterCameraSettings(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("world");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(NearClipPlaneVar);
}

} // namespace rocks
