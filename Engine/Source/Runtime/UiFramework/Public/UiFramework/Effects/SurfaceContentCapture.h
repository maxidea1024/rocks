#pragma once

#include <UiCore/CacheRoot.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

// 보관 표면에 자식을 기록할 때의 값이다(SurfaceContentCapture).
struct SurfaceContentState {
    // 기록할 자식이다. 없으면 빈 표면이다.
    const Element* content = nullptr;
    // 표면을 가진 요소의 render 변환이다. 자식의 창 좌표를 요소 로컬로 되돌린다.
    AffineTransform2D render{};
    // 표면이 덮는 로컬 사각형과 로컬 단위당 표면 화소 수다(WidgetSurface::SurfaceBounds·
    // SurfaceScale).
    Box2<float> bounds{};
    float scale = 1.0f;
    float blurSigma = 0.0f;
    // 자식이 물려받는 전경색과 비활성이다.
    LinearColor foreground{1, 1, 1, 1};
    bool disabled = false;
    // 창에서 찾은 테마와 그 revision이다(Element::FindTheme).
    const ThemeColors* theme = nullptr;
    uint64 themeRevision = 0;
};

// 자식을 표면 좌표로 기록하고 마지막 캡처와 비교한다(OffscreenLayer·ShadowBox 공용 —
// Docs/Design/UiToolkit 45.6절 4항·45.7절 SH-F1·SH-F2·53.10.3절). 표면 좌표 기록은 요소가
// 옮겨지거나 회전해도 같으므로, 이동·스크롤만 한 프레임을 다시 그리지 않게 가를 수 있다.
//
// 사용 예:
//   bool NeedsCapture(uint64) const noexcept { return capture_.Differs(ContentState()); }
//   Result<void> RecordContent(PaintList& output) const noexcept {
//       return capture_.Record(ContentState(), output);
//   }
class ROCKS_UIFRAMEWORK_API SurfaceContentCapture {
public:
    explicit SurfaceContentCapture(Allocator& allocator) noexcept;

    // 자식이 바뀌었다. 자식 기록과 마지막 캡처를 모두 버린다.
    void Reset() noexcept;
    // 표면 내용이 사라졌다(텍스처 해제). 마지막 캡처만 잊는다 — 다음 Differs는 참이다.
    void Forget() noexcept;
    // 마지막 캡처가 있는지다.
    bool HasCapture() const noexcept;

    // 자식을 지금 상태로 기록했을 때 마지막 캡처와 다른지다. 위치는 1/256 화소, 축은 1/65536까지
    // 같은 것으로 본다(역변환 실수 오차). 캡처가 없거나 기록이 실패해도 참이다: 이어지는 Record가
    // 같은 오류를 낸다.
    bool Differs(const SurfaceContentState& state) noexcept;
    // 자식 기록을 output에 붙이고 이것을 마지막 캡처로 기억한다. output의 벡터 brush resolver와
    // 프레임 시각으로 기록하고, 표면 전체를 장벽 clip으로 자른다. 실패하면 마지막 캡처는 그대로다.
    // 오류: 역이 없는 변환은 InvalidArgument, 그 밖에는 기록 오류다.
    Result<void> Record(const SurfaceContentState& state, PaintList& output) noexcept;

    // 마지막 기록에 매 프레임 그리는 요소(volatile)가 있는지다.
    bool HasEveryFrameContent() const noexcept;

private:
    // 기록이 같아도 표면을 다시 그려야 하는 값이다.
    struct Key {
        Box2<float> bounds{};
        float scale = 0.0f;
        float blurSigma = 0.0f;
        LinearColor foreground{1, 1, 1, 1};
        bool disabled = false;

        bool operator==(const Key&) const noexcept = default;
    };

    // 자식 기록을 갱신하고 바뀌었으면 pending_에 옮긴다. output이 있으면 그 resolver와 시각을 쓴다.
    Result<void> Prepare(const SurfaceContentState& state, const PaintList* output) noexcept;
    bool PendingMatchesCaptured() const noexcept;

    CacheRoot cache_;
    // 준비한 기록과 마지막으로 캡처한 기록이다.
    PaintList pending_;
    PaintList captured_;
    Key pendingKey_{};
    Key capturedKey_{};
    uint64 pendingRevision_ = 0;
    // 자식 기록에 넘긴 테마(비교에만 쓴다)와 resolver다. 바뀔 때만 넘긴다(넘기면 기록을 모두 다시
    // 만든다).
    const ThemeColors* theme_ = nullptr;
    uint64 themeRevision_ = 0;
    VectorImageResolver* vectorImages_ = nullptr;
    bool pendingValid_ = false;
    bool capturedValid_ = false;
};

} // namespace rocks::ui
