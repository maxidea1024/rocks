#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

// 한 프레임에 같은 글이 여러 번 나올 때의 규칙이다.
enum class LabelSharing : uint8 {
    // 나올 때마다 다른 레이블이다. 그린 뒤에도 레이블을 들고 있는 쪽이 쓴다(DebugTextLayer).
    PerUse,
    // 한 레이블을 함께 쓴다. 얻은 자리에서 바로 기록하고 잊는 쪽이 쓴다(ScreenCanvas). 글을 미리
    // 모으지 않고 하나씩 얻어도, 앞 프레임에 쓴 레이블을 다른 글로 바꾸지 않는다.
    PerFrame
};

// 프레임마다 글을 바로 그리는 쪽이 셰이핑한 레이블을 다시 쓰는 저장소다(Docs/Design/ScreenCanvas
// 5.1절). 글과 양식이 앞 프레임과 같으면 셰이핑하지 않는다. 색과 자리는 양식이 아니다: 얻은
// 레이블에 프레임마다 정한다.
//
// 사용 예(프레임마다):
//   REQUIRE(pool.Begin());
//   for (글마다) { slots[i] = pool.Take(text, style); }        // 앞 프레임의 것을 먼저 찾는다
//   for (찾지 못한 글마다) { slots[i] = pool.Shape(text, style); }  // 남는 것을 다시 쓴다
//   ... pool.LabelAt(slots[i])를 놓고 그린다 ...
//   pool.Trim();
//
// 모두 찾은 뒤에 셰이핑한다. 차례를 섞으면 뒤에 나올 글의 레이블을 앞의 새 글이 가져간다.
// 번호는 다음 Trim이나 Clear까지 유효하다. 스레드: UI를 만드는 스레드 전용이다.
class ROCKS_UIWORLD_API ShapedLabelPool {
public:
    static constexpr usize None = NumericLimits<usize>::Max();
    // 쓰지 않는 레이블을 이만큼 남긴다.
    static constexpr usize SpareLabels = 64;
    // 셰이핑하는 글꼴 크기의 상한이다.
    static constexpr float MaxFontSize = 1000.0f;

    // 레이블 하나를 정하는 양식이다.
    struct Style {
        FontStyle font{};
        // 이 폭(픽셀)에서 줄을 바꾼다. 0이면 바꾸지 않는다.
        float wrapWidth = 0.0f;
        // 그림자의 거리(픽셀)와 색이다. 거리가 0이면 그림자가 없다.
        Vec2 shadowOffset{};
        LinearColor shadowColor{0.0f, 0.0f, 0.0f, 1.0f};
        bool operator==(const Style&) const noexcept = default;
    };

    explicit ShapedLabelPool(Allocator& allocator,
                             LabelSharing sharing = LabelSharing::PerUse) noexcept;
    ~ShapedLabelPool() noexcept;
    ShapedLabelPool(const ShapedLabelPool&) = delete;
    ShapedLabelPool& operator=(const ShapedLabelPool&) = delete;

    // 글꼴 서비스다. 바꾸면 레이블을 모두 버린다.
    void SetTextShaper(SharedPtr<TextShaper> shaper) noexcept;
    const SharedPtr<TextShaper>& Shaper() const noexcept;

    // 프레임을 시작한다. 모든 레이블을 쓰지 않는 것으로 돌린다. 글꼴 언어가 바뀌었으면 어느
    // 레이블도 찾아지지 않는다. 오류: 할당 실패.
    Result<void> Begin() noexcept;
    // 이번 Begin에서 글꼴 언어가 바뀐 것을 알았는지다.
    bool WasStale() const noexcept;

    // 글과 양식이 같은 레이블을 얻는다. PerUse면 아직 쓰지 않은 것만이다. 없으면 None이다.
    usize Take(StringView text, const Style& style) noexcept;
    // 쓰지 않는 레이블이나 새 레이블에 셰이핑한다. 오류: 너무 길거나 큰 글 InvalidArgument, 셰이핑
    // 오류, 할당 실패. 글꼴이 없으면 NotReady다.
    Result<usize> Shape(StringView text, const Style& style) noexcept;
    // 얻은 것을 쓰지 않는 것으로 돌린다. 셰이핑한 결과는 남아 다음 프레임에 찾아진다.
    void Release(usize slot) noexcept;

    TextLabel& LabelAt(usize slot) const noexcept;
    // 이번 프레임에 새로 셰이핑했는지다(같은 레이블이어도 다시 그려야 한다).
    bool WasShaped(usize slot) const noexcept;
    // 쓰는 레이블 가운데 글꼴 에셋을 기다리느라 비어 있는 것이 있는지다.
    bool HasPendingText() const noexcept;
    // 들고 있는 레이블 수다(쓰지 않는 것도 센다).
    usize LabelCount() const noexcept;

    // 쓰지 않는 레이블을 SpareLabels까지만 남긴다.
    void Trim() noexcept;
    // 모든 레이블을 쓰지 않는 것으로 돌린다.
    void ReleaseAll() noexcept;
    // 레이블을 모두 버린다.
    void Clear() noexcept;

private:
    struct Slot {
        SharedPtr<TextLabel> label;
        Style style{};
        // 셰이핑이 끝나 다시 쓸 수 있는지다.
        bool valid = false;
        bool shaped = false;
        bool used = false;
        // 앞 프레임에 썼고 이번 프레임에는 아직 쓰지 않았다.
        bool recent = false;
        // 해시가 같은 다음 칸이다(없으면 None).
        usize next = None;
    };

    static uint64 KeyOf(StringView text, const Style& style) noexcept;
    Result<void> ShapeSlot(Slot& slot, StringView text, const Style& style) noexcept;

    Allocator& allocator_;
    LabelSharing sharing_ = LabelSharing::PerUse;
    SharedPtr<TextShaper> shaper_;
    Array<Slot> slots_;
    HashMap<uint64, usize> lookup_;
    uint64 generation_ = 0;
    // 이 칸 앞에는 쓰지 않는 레이블이 없다.
    usize spare_ = 0;
    bool stale_ = false;
};

} // namespace rocks::ui
