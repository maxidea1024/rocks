#pragma once

#include "TextureViewLayout.h"
#include "TextureViewState.h"

#include <Core/Delegate.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorTexture/TextureEditorSettings.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>
#include <UiCore/Rendering/UiTexture.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class ActivityIndicator;
class CommandList;
class Frame;
class TextLabel;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class ShellSceneRendering;
class ShellTexturePreview;
class TextureEditorPreferences;

// 텍스처 화면의 재료다. 포인터는 모두 Release까지 산다.
struct TexturePreviewPanelArgs {
    AssetId texture;
    // 셸 렌더 서비스다(null이면 안내 글만 보인다 — 셸 밖·시험).
    ShellSceneRendering* scenes = nullptr;
    ShellTexturePreview* textures = nullptr;
    // 저장·저장 전 변경을 아는 패키지 집합이다(null이면 알리지 않는다).
    const EditorPackageSet* packages = nullptr;
    // 모든 창이 나누는 보기 설정이다(필수).
    const TextureEditorPreferences* preferences = nullptr;
    // 창을 열 때의 채널이다(단독 켜기에서 돌아갈 값).
    uint32 channels = render::TextureInspectorColorChannels;
};

// 화면에 글로 보이는 상태다. 그림이 없으면 가운데에, 앞 그림이 남아 있으면 아래 알림 자리에
// 보인다.
enum class TexturePreviewStatus : uint8 {
    None,
    // 쿠킹·로드·업로드를 기다린다.
    Compiling,
    // 텍스처를 만들지 못했다.
    Failed,
    // CPU에만 두는 텍스처라 GPU 그림이 없다.
    CpuOnly,
    // 텍스처는 있지만 그리지 못했다(표시 셰이더가 없는 형식 등).
    DrawFailed,
    // 셸 렌더 서비스가 없다.
    Unavailable
};

// 화면 아래 오른쪽 알림이다(TXD3·7.3절).
enum class TexturePreviewNotice : uint8 {
    None,
    // 고친 값이 아직 화면에 없다 — 저장하면 다시 쿠킹한다.
    Unsaved
};

// 텍스처 편집기의 Viewport 탭 내용이다(Docs/Design/TextureEditor.ko.md 3장 3 — UE
// STextureEditorViewport와 FTextureEditorViewportClient). 셸 텍스처 캐시에서 쿠킹한 텍스처를 얻어
// 요소 크기의 렌더 타깃에 그리고, 휠(포인터 자리 확대·축소)과 오른쪽·가운데 끌기(이동)를 받는다.
//
// 그리는 때: 텍스처·크기·보기 상태·설정이 바뀔 때만 그린다. 텍스처 상태와 설정은 짧은 주기로
// 본다(캐시가 통지하지 않는다).
//
// 사용 예:
//   auto panel = SharedPtr<TexturePreviewPanel>::TryMake(allocator, allocator, shaper, args);
//   if (auto ready = panel.Value()->Initialize(); !ready) { return ready; }
//   panel.Value()->SetOnInfoChanged(...);    // 툴바·세부를 다시 짓는다
//   ...
//   panel.Value()->Release();                // 문서를 닫기 전
//
// 수명: 요소는 창이 더 쥘 수 있다(Release 뒤에는 아무 서비스도 쓰지 않는다). 스레드: UI 스레드
// 전용이다.
class TexturePreviewPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(TexturePreviewPanel, Element)

public:
    using InfoChangedHandler = Delegate<void()>;

    TexturePreviewPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                        const TexturePreviewPanelArgs& args) noexcept;
    ~TexturePreviewPanel() noexcept override;

    // 글 요소를 만들고 설정의 맞춤 방식을 받는다. 오류: 두 번 AlreadyExists, shaper·preferences가
    // 없음 InvalidArgument, 요소 만들기의 오류.
    Result<void> Initialize() noexcept;
    // 텍스처·렌더 타깃을 놓는다(여러 번 불러도 된다).
    void Release() noexcept;

    // 텍스처 정보(형식·크기·mip)나 상태가 바뀌면 부른다.
    void SetOnInfoChanged(InfoChangedHandler&& handler) noexcept;
    // 단축키를 받을 명령 목록이다(화면이 키 초점일 때 처리한다).
    void SetCommands(SharedPtr<ui::CommandList> commands) noexcept;

    bool IsReleased() const noexcept {
        return released_;
    }

    const TextureViewState& State() const noexcept {
        return state_;
    }

    const TextureViewLayout& Layout() const noexcept {
        return layout_;
    }

    // 준비된 텍스처의 정보다(준비되기 전에는 null — 다시 쿠킹하는 동안은 앞 정보다).
    const TextureRenderInfo* Info() const noexcept {
        return ready_ ? &info_ : nullptr;
    }

    // 채널 단추가 듣는가다(텍스처를 모르면 참).
    bool UsesChannels() const noexcept;

    TexturePreviewStatus Status() const noexcept {
        return status_;
    }

    // Failed·DrawFailed의 원인이다(그 밖에는 None).
    ErrorCode StatusError() const noexcept {
        return statusError_;
    }

    TexturePreviewNotice Notice() const noexcept {
        return notice_;
    }

    // 지금 보이는 mip이다(준비되기 전에는 0).
    uint32 ShownMip() const noexcept;

    // 채널을 켜고 끈다. solo면 그 채널만 켠다(이미 그것만이면 창을 열 때의 채널로 돌아간다).
    void PressChannel(render::TextureInspectorChannel channel, bool solo) noexcept;
    // mip을 고정하거나(켤 때 지금 보이는 mip에서 시작한다) 배율에 맡긴다.
    void SetMipFixed(bool isFixed) noexcept;
    // mip을 고르고 고정한다(올라간 mip 범위로 자른다).
    void SetMip(uint32 mip) noexcept;
    // 지금 보이는 mip에서 delta만큼 옮겨 고정한다.
    void StepMip(int32 delta) noexcept;
    void SetExposure(float stops) noexcept;
    void SetSlice(uint32 slice) noexcept;
    // cube 면이다(0 펼침, 1–6). 그림 크기가 바뀌므로 맞춤을 다시 한다.
    void SetFace(uint32 face) noexcept;
    // 마지막으로 고른 면을 보이거나(처음은 +X) 펼친다.
    void SetFaceFixed(bool isFixed) noexcept;

    // 마지막으로 고른 면이다(1–6 — 펼친 동안에도 남는다).
    uint32 ChosenFace() const noexcept {
        return chosenFace_;
    }

    void SetDesaturated(bool isDesaturated) noexcept;

    // 맞춤 방식·배율이다(저장은 부르는 쪽 몫 — TextureEditorPreferences).
    void SetFit(TextureViewFit fit) noexcept;
    void SetZoomStep(int32 step) noexcept;
    // viewport 가운데를 붙잡고 단계를 바꾼다.
    void ZoomBy(int32 steps) noexcept;

    // 텍스처 상태·저장·설정을 지금 본다(주기 확인이 부른다 — 설정을 바꾼 쪽은 바로 부른다).
    void Refresh() noexcept;

    // 그린 그림이 화면에 있는가다(self-test).
    bool HasImage() const noexcept {
        return hasImage_;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                              uint32 pointer) noexcept override;

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

private:
    // 글 하나와 그 바탕이다.
    struct Caption {
        SharedPtr<ui::Frame> frame{};
        SharedPtr<ui::TextLabel> label{};
    };

    Result<void> BuildCaption(Caption& out) noexcept;
    // 글을 바꾸고 보인다(빈 글이면 숨긴다). 묶지 못하면 Warning이고 앞 글이 남는다.
    void ShowCaption(Caption& caption, const Text& text) noexcept;

    void StartTimer() noexcept;
    // 아무 데도 초점이 없으면 가져온다(한 번).
    void TakeFirstFocus() noexcept;
    void UpdateTexture() noexcept;
    void UpdateSave() noexcept;
    // 캐시에서 얻는다. 못 얻으면 그 오류다.
    Result<void> AcquireTexture() noexcept;
    void ReleaseTexture() noexcept;
    // 상태가 바뀌었으면 참이다(알림은 부른 쪽 몫).
    bool SetStatus(TexturePreviewStatus status, ErrorCode error = ErrorCode::None) noexcept;
    void SetNotice(TexturePreviewNotice notice) noexcept;
    // 상태·알림 글을 자리에 맞게 보인다.
    void UpdateMessages() noexcept;
    void EnsureTarget() noexcept;
    // 그림 크기를 지금 정보·면으로 다시 정한다.
    void UpdateContentSize() noexcept;
    // 그릴 것이 바뀌었다 — 바로 걸고 정보 글을 고친다.
    void ViewChanged() noexcept;
    void DrawTexture() noexcept;
    void UpdateInfoText() noexcept;
    Result<void> PaintBorder(ui::PaintList& list, int32 layer) const noexcept;
    // 창 좌표를 viewport 물리 픽셀로 바꾼다(자기 자리를 모르면 거짓).
    bool PixelOf(Vec2 position, Vec2d& pixel) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    TexturePreviewPanelArgs args_;
    InfoChangedHandler onInfoChanged_{};
    SharedPtr<ui::CommandList> commands_{};
    Caption infoCaption_{};
    Caption noticeCaption_{};
    SharedPtr<ui::TextLabel> statusLabel_{};
    SharedPtr<ui::ActivityIndicator> activity_{};
    SharedPtr<ui::UiTimer> timer_{};

    TextureViewLayout layout_{};
    TextureViewState state_{};
    uint32 chosenFace_ = 1;
    // 마지막으로 그린 설정이다(바뀌면 다시 그린다).
    TextureEditorSettings settings_{};
    // 마지막 Ready의 정보다(ready_가 참일 때).
    TextureRenderInfo info_{};

    ui::UiTextureId target_{};
    IntVec2 targetSize_{};
    IntVec2 pixelSize_{};
    float dpiScale_ = 1.0f;
    // 휠의 남은 조각이다(정밀 휠은 한 칸보다 작게 온다).
    float wheelRemainder_ = 0.0f;
    // 끌고 있는 단추와 직전 자리(viewport 픽셀)다.
    input::MouseButton dragButton_ = input::MouseButton::Right;
    Vec2d dragPixel_{};
    TexturePreviewStatus status_ = TexturePreviewStatus::None;
    ErrorCode statusError_ = ErrorCode::None;
    // 다시 걸어도 같은 그리기 오류다(보기나 텍스처가 바뀌면 다시 해 본다).
    ErrorCode drawError_ = ErrorCode::None;
    TexturePreviewNotice notice_ = TexturePreviewNotice::None;
    // 같은 오류가 이어지면 한 번만 남긴다.
    ErrorCode reportedTargetError_ = ErrorCode::None;
    ErrorCode reportedDrawError_ = ErrorCode::None;
    ErrorCode reportedTimerError_ = ErrorCode::None;
    bool initialized_ = false;
    bool released_ = false;
    bool acquired_ = false;
    bool ready_ = false;
    bool dragging_ = false;
    // 지금 크기의 타깃에 그리기를 걸었다.
    bool hasImage_ = false;
    bool drawPending_ = false;
    // 캐시에 그릴 판이 있다(마지막으로 본 상태가 Ready다).
    bool drawable_ = false;
    // 창이 열린 뒤 키 초점을 한 번 가져왔다(바로 단축키를 쓴다).
    bool focusTaken_ = false;
};

} // namespace rocks::editor
