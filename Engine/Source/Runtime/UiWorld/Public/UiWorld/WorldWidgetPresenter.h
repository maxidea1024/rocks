#pragma once

#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiFramework/Statistics/UiStatisticsPublisher.h>
#include <UiWorld/WorldWidgetComponent.h>

namespace rocks::ui {

// 월드 위젯 한 개의 게임 lane 쪽 기록기다(Docs/Design/UiToolkit 18.4절 UiWorld). 위젯 트리를 보관
// 렌더 타깃에 그리는 pass(와 그 안 표면 pass)를 draw buffer에 쌓는다. UI 캐시와 자식 표면이
// 그대로면 다시 그리지 않는다. 그린 타깃을 장면에 보이는 일은 WorldWidgetSubsystem과
// WorldWidgetComponent::ShowSurface가 한다.
//
// 사용 예(게임 lane, 한 프레임):
//   auto changed = presenter.Prepare(component, frame, time, buffer);   // 보관 pass를 쌓는다
//   (void)buffer.AddSurfaces();   // pass를 닫는다(창 대상을 더하면 그것이 닫는다)
//   ... buffer를 렌더러에 넘긴다 ...
//   ... presenter.Resource()를 장면이나 다른 그리기가 쓴다 ...
//
// 수명: renderer는 이 객체보다 오래 산다. 쌓은 pass의 DrawBatch는 이 객체가 소유한다(DrawWindows가
// 끝날 때까지 다시 Prepare하지 않는다).
class ROCKS_UIWORLD_API WorldWidgetPresenter {
public:
    WorldWidgetPresenter(Allocator& allocator, UiRenderer& renderer) noexcept;
    ~WorldWidgetPresenter() noexcept;

    WorldWidgetPresenter(const WorldWidgetPresenter&) = delete;
    WorldWidgetPresenter& operator=(const WorldWidgetPresenter&) = delete;

    // 위젯을 배치하고, 바뀌었으면 보관 pass를 buffer에 쌓는다. true면 이번에 다시 그린다. time은
    // 위젯 창의 시각이다: current는 줄지 않는 값이고 delta는 앞 그리기부터 지난 시간이다(자르지
    // 않는다 — 드물게 그리는 위젯의 애니메이션도 제 속도로 간다).
    Result<bool> Prepare(WorldWidgetComponent& component, uint64 frame, const FrameTime& time,
                         UiDrawBuffer& buffer) noexcept;

    // 다음 Prepare에서 위젯이 그대로여도 모두 다시 그린다. 쌓은 pass를 렌더러에 넘기지 못했거나,
    // 거리장으로 바뀐 글리프처럼 그리기 목록은 그대로인데 그림이 바뀌었을 때 부른다.
    void Invalidate() noexcept;
    // 보관 타깃의 내용이 비었거나 낡아 다시 그려야 하는지다(Invalidate, 렌더 lane이 버린 대상).
    // 참이면 다시 그리는 간격과 상관없이 Prepare한다. 늘 버려지는 대상은 Prepare가 시도 사이를
    // 늘린다(SurfaceRecorder::CaptureChangedContent).
    bool NeedsRedraw() const noexcept;
    // 글리프·아이콘 올리기로 오른 텍스처 내용 revision을 지난 것으로 친다. beforeUpload는 올리기 전
    // UiRenderer::TextureContentRevision()이다.
    void AdvanceTextureContentSeen(uint64 beforeUpload) noexcept;

    // 이번 프레임에 Prepare하지 않는 위젯(화면 밖·숨김·간격·수동)이다. UI 통계의 한 일을 0으로
    // 내고, 버려진 대상을 다시 그린 뒤의 기다림을 한 프레임 줄인다. Prepare하지 않는 프레임마다
    // 부른다.
    void SkipFrame() noexcept;
    const UiFrameStatistics& Statistics() const noexcept {
        return statistics_.Statistics();
    }

    // 마지막 pass가 보관 타깃을 지운 색이다(WorldWidgetComponent::SurfaceClearColor).
    const LinearColor& ClearColor() const noexcept {
        return clear_;
    }

    // 보관 렌더 타깃이다(Premultiplied). Prepare 전에는 빈 id다.
    UiTextureId Resource() const noexcept;

private:
    UiRenderer& renderer_;
    SurfaceRecorder children_;
    DrawBatch batch_;
    UiTextureId surface_{};
    WeakPtr<Element> root_;
    uint64 revision_ = 0;
    Vec2 size_{};
    LinearColor clear_{0.0f, 0.0f, 0.0f, 0.0f};
    // 렌더 lane이 앞 프레임의 대상을 버렸거나 Invalidate를 불러 surface_도 다시 그려야 한다.
    bool redraw_ = false;
    // 마지막으로 본 텍스처 내용 revision이다(DrawsChangedContent).
    uint64 textureContentSeen_ = 0;
    UiStatisticsPublisher statistics_;
};

} // namespace rocks::ui
