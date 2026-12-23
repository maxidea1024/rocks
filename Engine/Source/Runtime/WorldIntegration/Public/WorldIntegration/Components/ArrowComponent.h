#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/RenderVisualizerSlot.h>

namespace rocks {

// 방향 화살표 표시다(UE UArrowComponent — Docs/Design/Renderer 39.5e절 RS13d2a). 컴포넌트 +X 방향
// 화살표(원뿔 머리 + 원기둥 몸통, unlit 색)를 렌더 장면이 매 프레임 단순 요소 삼각형으로 싣는다.
// 기본은 게임에서 숨고(hiddenInGame) 충돌이 없다. 편집·미리보기 World에서는 편집 수집(PC9a)이고
// 게임 World에서 보이게 하면 장면 pass다.
//
// 사용 예:
//   auto arrow = world.AddComponent<ArrowComponent>(actor);
//   world.With<ArrowComponent>(arrow.Value(), [](ArrowComponent& value) noexcept {
//       value.SetArrowColor(Color(0, 255, 0));
//       (void)value.SetArrowLength(120.0f);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Arrow", Category = "Utility")
class ROCKS_WORLDINTEGRATION_API ArrowComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본값(UE ArrowComponent.cpp:20, 232–240)이다. 길이 80은 크기 1의 기본 길이(ARROW_SCALE)다.
    static constexpr Color DefaultArrowColor = Color(255, 0, 0, 255);
    static constexpr float DefaultArrowSize = 1.0f;
    static constexpr float DefaultArrowLength = 80.0f;
    // 화면 크기 배율 기준(UE DEFAULT_SCREEN_SIZE)이다.
    static constexpr float DefaultScreenSize = 0.0025f;
    // 클래스 기본 충돌 profile이다(UE NoCollision).
    static constexpr const char* ArrowCollisionProfileName = "NoCollision";

    explicit ArrowComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(ArrowCollisionProfileName);
    }

    Color ArrowColor() const noexcept {
        return arrowColor_;
    }

    void SetArrowColor(Color color) noexcept {
        Change(arrowColor_, color);
    }

    float ArrowSize() const noexcept {
        return arrowSize_;
    }

    // 크기 배율이다(기본 길이 80 × 크기가 머리·몸통 굵기를 정한다). 오류: 0 이하·비유한
    // InvalidArgument.
    Result<void> SetArrowSize(float size) noexcept;

    float ArrowLength() const noexcept {
        return arrowLength_;
    }

    // 전체 길이 = 크기 × 길이(cm)다. 오류: 0 이하·비유한 InvalidArgument.
    Result<void> SetArrowLength(float length) noexcept;

    bool IsScreenSizeScaled() const noexcept {
        return screenSizeScaled_;
    }

    // 참이면 멀어질수록 줄인다(UE bIsScreenSizeScaled — 원근 view만).
    void SetScreenSizeScaled(bool scaled) noexcept {
        Change(screenSizeScaled_, scaled);
    }

    float ScreenSize() const noexcept {
        return screenSize_;
    }

    // 오류: 0 이하·비유한 InvalidArgument.
    Result<void> SetScreenSize(float size) noexcept;

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "arrowColor", Edit, Category = "ArrowComponent",
                   Help = "Color of the arrow.")
    Color arrowColor_ = DefaultArrowColor;
    ROCKS_PROPERTY(ReadOnly, Name = "arrowSize", Edit, Category = "ArrowComponent", Min = 0,
                   Help = "Relative size of the arrow (head and shaft thickness).")
    float arrowSize_ = DefaultArrowSize;
    ROCKS_PROPERTY(ReadOnly, Name = "arrowLength", Edit, Category = "ArrowComponent", Min = 0,
                   Units = "Centimeters", Help = "Length of the arrow at size 1.")
    float arrowLength_ = DefaultArrowLength;
    ROCKS_PROPERTY(ReadOnly, Name = "isScreenSizeScaled", Edit, Category = "Rendering",
                   Help = "Shrink the arrow with distance from the camera.")
    bool screenSizeScaled_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "screenSize", Edit, Category = "Rendering", Min = 0,
                   EnableIf = "isScreenSizeScaled",
                   Help = "Screen size factor below which the arrow is scaled down.")
    float screenSize_ = DefaultScreenSize;

    // 렌더 장면 시각화 항목이다(Render 상태).
    ROCKS_NATIVE() RenderVisualizerSlot visualizer_;
};

} // namespace rocks
