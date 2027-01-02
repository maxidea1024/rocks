#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/NativeClass.h>
#include <ScreenCanvas/ScreenCanvasSource.h>
#include <World/Actor.h>
#include <World/Textures/RenderTargetRef.h>
#include <World/World.h>

namespace sandbox {

// 화면에 바로 그리기의 견본이다(`--screen-canvas` — Docs/Design/ScreenCanvas 9장). 기본 맵에서
// 물체를 따라다니는 표시와 조준선, 글자, 도형, 섞는 방법, 그림, 자르기와 변환, 누르는 단추를 한
// 화면에 그린다. 팻말 하나는 render target에 1초마다 그려, 화면에 바로 그린 같은 팻말과 나란히
// 보인다. 그림은 TestContent 쿠킹이 있을 때만 보인다(`--sky hdri`).
//
// 스레드: World의 게임 스레드 전용이다.
class ScreenCanvasSample final : public rocks::Actor, private rocks::ScreenCanvasSource {
    ROCKS_NATIVE_TYPE(ScreenCanvasSample, rocks::Actor, 0x71c0d5a83e9b2f46ull,
                      0x9ad4167be05f83c2ull)

public:
    explicit ScreenCanvasSample(rocks::Allocator& allocator) noexcept;

    // 따라다닐 상자다(월드 cm).
    void Follow(const rocks::Vec3d& center, double halfSize) noexcept;

protected:
    rocks::Result<void> OnAwake() noexcept override;
    void OnTick(const rocks::TickContext& context) noexcept override;
    void OnDestroy(rocks::EndPlayReason reason) noexcept override;

private:
    void DrawScreen(rocks::ScreenCanvas& canvas) noexcept override;
    void OnHitArea(const rocks::ScreenHitEvent& event) noexcept override;
    void DrawTracking(rocks::ScreenCanvas& canvas) const noexcept;
    void DrawWords(rocks::ScreenCanvas& canvas) const noexcept;
    void DrawShapes(rocks::ScreenCanvas& canvas) const noexcept;
    void DrawBlends(rocks::ScreenCanvas& canvas) const noexcept;
    void DrawImages(rocks::ScreenCanvas& canvas) const noexcept;
    void DrawButton(rocks::ScreenCanvas& canvas) const noexcept;
    void DrawSigns(rocks::ScreenCanvas& canvas) const noexcept;
    // render target의 팻말을 지금 초로 다시 그린다.
    void UpdateSign() noexcept;

    rocks::Vec3d center_{};
    double halfSize_ = 0.0;
    double seconds_ = 0.0;
    rocks::AssetId texture_{};
    rocks::RuntimeRenderTargetId sign_{};
    // sign_에 그린 초다.
    rocks::int64 signSeconds_ = -1;
    // 단추를 가리키는 포인터와 누르는 포인터의 수, 누른 횟수다.
    rocks::uint32 pointing_ = 0;
    rocks::uint32 pressing_ = 0;
    rocks::uint32 clicks_ = 0;
};

// 견본을 놓는다. 오류: 스폰의 오류, ScreenCanvasSubsystem이 없음 NotFound.
rocks::Result<void> SpawnScreenCanvasSample(rocks::World& world, const rocks::Vec3d& center,
                                            double halfSize) noexcept;

} // namespace sandbox
