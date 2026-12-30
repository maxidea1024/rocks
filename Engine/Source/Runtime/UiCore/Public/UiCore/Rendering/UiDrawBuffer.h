#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <UiCore/Rendering/UiDrawTypes.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <UiCore/Rendering/UiScenePacket.h>

namespace rocks::ui {

class UiSceneExtract;

// 한 번 그리기의 대상 목록이다(UE FSlateDrawBuffer). 게임 lane에서 채우고 UiRenderer::DrawWindows에
// 넘긴다. 렌더러가 내용을 복사하므로 DrawWindows가 돌아온 뒤 다시 써도 된다. 담긴 DrawBatch는
// DrawWindows가 돌아올 때까지 살아 있어야 한다.
//
// 사용 예(창 하나):
//   UiDrawBuffer& buffer = renderer.AcquireDrawBuffer().Value();
//   recorder.Record(root, frame, width, height, buffer);      // 표면 pass를 먼저 쌓는다
//   buffer.AddWindow(surface, width, height, background, batch);
//   renderer.DrawWindows(buffer);
//   renderer.ReleaseDrawBuffer(buffer);
class ROCKS_UICORE_API UiDrawBuffer {
public:
    explicit UiDrawBuffer(Allocator& allocator) noexcept;

    UiDrawBuffer(const UiDrawBuffer&) = delete;
    UiDrawBuffer& operator=(const UiDrawBuffer&) = delete;

    void Clear() noexcept;

    // 다음 대상 앞에 그릴 보관 표면 pass를 쌓는다. 크기 0이나 빈 대상은 InvalidArgument다.
    Result<void> AddRetainedPass(UiTextureId target, uint32 width, uint32 height, LinearColor clear,
                                 const DrawBatch& content) noexcept;

    // 다음 대상 앞에 흐림 pass를 쌓는다(Docs/Design/UiToolkit 45.6절 5항). source는 아직 닫지 않은
    // 묶음에 앞서 쌓인 Retained pass의 타깃이고, target은 그와 같은 크기(width·height)의 다른
    // 타깃이다. sigma는 타깃 화소 단위 Gaussian σ다. 빈 타깃, source = target, 크기 0·다른 크기,
    // 유한하지 않거나 음수인 sigma, 앞에 source Retained pass가 없으면 InvalidArgument다.
    //
    // 사용 예(마스크를 그린 뒤 흐린다):
    //   buffer.AddRetainedPass(mask, width, height, {0, 0, 0, 0}, maskBatch);
    //   buffer.AddBlurPass(mask, blurred, width, height, 4.0f);
    Result<void> AddBlurPass(UiTextureId source, UiTextureId target, uint32 width, uint32 height,
                             float sigma) noexcept;
    // 다음 대상 앞에 그릴 장면 pass를 쌓고 그 pass에 packet을 게시하는 통로를 돌려준다. 통로는 다른
    // pass를 쌓기 전까지만 쓸 수 있다.
    Result<UiSceneExtract> AddScenePass(UiTextureId target, uint32 width, uint32 height,
                                        LinearColor clear) noexcept;

    // 쌓인 pass를 닫아 창 대상 하나를 더한다.
    Result<void> AddWindow(UiWindowSurfaceId window, uint32 width, uint32 height, LinearColor clear,
                           const DrawBatch& batch) noexcept;

    // 쌓인 pass를 닫아 오프스크린 대상 하나를 더한다(캡처·끌기 미리보기).
    Result<void> AddOffscreen(UiTextureId target, uint32 width, uint32 height, LinearColor clear,
                              const DrawBatch& batch) noexcept;

    // 쌓인 pass만 그리는 대상으로 닫는다. 창에 그릴 것 없이 보관 표면만 다시 그릴 때 쓴다(3D 장면이
    // 읽는 월드 위젯의 타깃). 쌓인 pass가 없으면 아무것도 더하지 않는다. 오류: 할당 실패.
    //
    // 사용 예(장면보다 먼저 그릴 월드 위젯):
    //   (void)widgets->Draw(frame, buffer);
    //   (void)buffer.AddSurfaces();
    Result<void> AddSurfaces() noexcept;

    // 머티리얼 시간을 넣는다(이 버퍼의 모든 대상이 쓴다). Clear는 지우지 않는다 — 호스트가
    // 프레임마다 넣는다. 기본은 모두 0이다.
    //
    // 사용 예(Application 프레임):
    //   buffer.SetMaterialTime({gameSeconds, realSeconds, deltaSeconds});
    void SetMaterialTime(const UiMaterialTime& time) noexcept;
    const UiMaterialTime& MaterialTime() const noexcept;

    // 대상으로 닫지 않은 pass를 버린다(기록 실패 뒤). keep을 주면 먼저 쌓은 keep개는 남긴다 — 다른
    // 화면의 pass가 같은 버퍼에 먼저 쌓여 있을 때 자기 pass만 버린다.
    //
    // 사용 예:
    //   const usize before = buffer.PendingPassCount();
    //   if (!recorder.Record(root, frame, width, height, buffer)) { buffer.DiscardPending(before);
    //   }
    void DiscardPending(usize keep = 0) noexcept;

    usize PendingPassCount() const noexcept;
    Span<const UiDrawTarget> Targets() const noexcept;
    Span<const UiSurfacePass> Passes() const noexcept;
    Span<UiScenePacket> Packets() noexcept;
    Allocator& GetAllocator() const noexcept;

private:
    friend class UiSceneExtract;

    Result<void> AddTarget(UiDrawTarget target, const DrawBatch& batch) noexcept;
    // target이 쌓인 pass를 갖게 하고 목록에 더한다.
    Result<void> CloseTarget(UiDrawTarget target) noexcept;
    Result<void> PostPacket(usize pass, UiScenePacket&& packet) noexcept;

    Allocator& allocator_;
    Array<UiDrawTarget> targets_;
    Array<UiSurfacePass> passes_;
    Array<UiScenePacket> packets_;
    usize closedPasses_ = 0;
    UiMaterialTime materialTime_;
};

} // namespace rocks::ui
