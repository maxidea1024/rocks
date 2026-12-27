#pragma once

#include "SkyCarrierHudLetters.h"

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/AnchorCanvas.h>

namespace sandbox {

// 글자와 아이콘이 있는 그림이다.
inline constexpr const char* SkyCarrierLettersPath = "/Game/SkyCarrier/Textures/T_CourseHud";

// 그림의 조각 하나를 그리는 brush다. height는 조각의 높이(픽셀)다.
rocks::ui::Brush SkyCarrierPieceBrush(const SkyCarrierLetter& piece, float height,
                                      const rocks::LinearColor& tint) noexcept;

// 줄의 겉모습이다. spacing은 글자 사이에 더하는 간격(UI 단위)이다.
struct SkyCarrierHudLook {
    const SkyCarrierFace* face = nullptr;
    float scale = 1.0f;
    rocks::LinearColor color;
    float spacing = 0.0f;
};

// 화면에 쓰는 글자 한 줄이다. 엔진 글꼴 에셋이 아직 없으므로 글자는 그림 한 장(T_CourseHud —
// make_hud_letters.py)의 조각이다: Release에서도 보인다.
//
// 사용 예:
//   SkyCarrierHudLine line;
//   (void)line.Build(allocator, canvas, letters, 12, Vec2(0.5f, 0.5f), 0.5f);
//   line.Write("COURSE CLEAR", Vec2(), SkyCarrierHudLook{&SkyCarrierLargeFace, 0.5f, color});
//
// 스레드: UI를 다루는 게임 스레드 전용이다.
class SkyCarrierHudLine {
public:
    static constexpr rocks::usize MaxLetters = 72;

    // count(MaxLetters 이하)글자까지 쓸 줄을 canvas에 만든다. 줄은 canvas 안의 anchor(0–1)를
    // 기준으로 놓인다. align은 줄의 어디가 그 자리에 오는가다(0 왼쪽 끝, 0.5 가운데, 1 오른쪽 끝).
    // canvas는 이 줄보다 오래 산다. 오류: 요소 생성 실패.
    rocks::Result<void> Build(rocks::Allocator& allocator, rocks::ui::AnchorCanvas& canvas,
                              rocks::AssetId letters, rocks::usize count, const rocks::Vec2& anchor,
                              float align) noexcept;
    // 줄이 놓일 기준과 정렬을 바꾼다(뜻은 Build와 같다). 다음 Write부터 적용된다.
    void SetAnchor(const rocks::Vec2& anchor, float align) noexcept {
        anchor_ = anchor;
        align_ = align;
    }

    // 줄의 글자를 바꾼다. at은 anchor에서의 거리(UI 단위)다. dimFrom번째 글자부터는 흐리다. 같은
    // 조각·색·자리면 다시 놓지 않는다.
    void Write(rocks::StringView text, const rocks::Vec2& at, const SkyCarrierHudLook& look,
               rocks::usize dimFrom = MaxLetters) noexcept;
    // 요소를 놓는다. 화면에서는 canvas를 뗄 때 사라진다.
    void Clear() noexcept;

private:
    struct Letter {
        rocks::SharedPtr<rocks::ui::Image> image;
        const SkyCarrierLetter* piece = nullptr;
        rocks::LinearColor color;
        rocks::ui::CanvasSlot slot;
    };

    rocks::ui::AnchorCanvas* canvas_ = nullptr;
    Letter letters_[MaxLetters];
    rocks::usize count_ = 0;
    rocks::Vec2 anchor_;
    float align_ = 0.5f;
};

} // namespace sandbox
