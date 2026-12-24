#pragma once

#include "SkyCarrierHudLetters.h"

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectRefs.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Effects/GlassGroup.h>
#include <UiFramework/Effects/GlassSurface.h>
#include <UiFramework/Effects/ShadowBox.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <World/Actor.h>

namespace sandbox {

// 링 코스의 게임 화면이다(Docs/Design/SkyCarrierDemo.ko.md "링 코스"). 위 가운데의 유리 띠에 지난
// 링의 수, 시간, 점수와 진행선이 있고, 이어서 지난 수는 띠에서 물방울처럼 떨어져 나온 알약,
// 속력은 아래 가운데의 알약이다. 링을 지날 때의 판정은 글자만 띄운다. 코스를 마치면 띠가 가운데로
// 내려와 결과 카드가 된다. 투어가 링 코스를 지날 때만 보인다.
//
// 엔진 글꼴 에셋이 아직 없으므로 글자는 그림 한 장(T_CourseHud — make_hud_letters.py)의 조각이다:
// Release에서도 보인다.
//
// 호스트가 게임 viewport UI를 걸었을 때(GameViewportUiSubsystem::Viewport)만 그 전체 화면 층에
// 붙는다. 없으면 아무것도 하지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierHud final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(SkyCarrierHud, rocks::Actor, 0x91b4e0d7c25a386full, 0xae1f6b8392d07c45ull)

public:
    explicit SkyCarrierHud(rocks::Allocator& allocator) noexcept;

    // tour는 SkyCarrierTourCamera, letters는 글자 그림 텍스처다. FinishSpawning 전에 부른다.
    void Setup(rocks::ObjectHandle tour, rocks::AssetId letters) noexcept {
        tour_ = tour;
        letters_ = letters;
    }

    void OnTick(const rocks::TickContext& context) noexcept override;
    void OnDestroy(rocks::EndPlayReason reason) noexcept override;

private:
    static constexpr rocks::usize MaxLetters = 12;

    // 글자 하나다. 같은 조각·색·자리면 다시 놓지 않는다.
    struct Letter {
        rocks::SharedPtr<rocks::ui::Image> image;
        const SkyCarrierLetter* piece = nullptr;
        rocks::LinearColor color;
        rocks::ui::CanvasSlot slot;
    };

    // 글자 한 줄이다. canvas 안의 anchor(0–1)를 기준으로 놓는다. align은 줄의 어디가 그 자리에
    // 오는가다(0 왼쪽 끝, 0.5 가운데, 1 오른쪽 끝).
    struct Line {
        rocks::ui::AnchorCanvas* canvas = nullptr;
        Letter letters[MaxLetters];
        rocks::usize count = 0;
        rocks::Vec2 anchor;
        float align = 0.5f;
    };

    // 줄의 겉모습이다. spacing은 글자 사이에 더하는 간격(UI 단위)이다.
    struct Look {
        const SkyCarrierFace* face = nullptr;
        float scale = 1.0f;
        rocks::LinearColor color;
        float spacing = 0.0f;
    };

    // 유리판 하나다: 그림자, 유리, 그 위의 내용이다. 내용의 자리는 판을 기준으로 한다.
    struct Plate {
        rocks::SharedPtr<rocks::ui::ShadowBox> shadow;
        rocks::SharedPtr<rocks::ui::GlassSurface> glass;
        rocks::SharedPtr<rocks::ui::AnchorCanvas> content;
    };

    // 화면 요소를 만들어 붙인다. 오류: 요소 생성 실패.
    rocks::Result<void> Build() noexcept;
    rocks::Result<void> BuildPlates() noexcept;
    rocks::Result<void> BuildLines() noexcept;
    rocks::Result<void> AddLine(rocks::ui::AnchorCanvas& canvas, rocks::usize count,
                                const rocks::Vec2& anchor, float align, Line& line) noexcept;
    // 가는 선 하나를 canvas에 둔다.
    rocks::Result<void> AddRule(rocks::ui::AnchorCanvas& canvas, const rocks::ui::CanvasSlot& slot,
                                const rocks::LinearColor& color,
                                rocks::SharedPtr<rocks::ui::Image>& rule) noexcept;
    // 줄의 글자를 바꾼다. at은 anchor에서의 거리(UI 단위)다. dimFrom번째 글자부터는 흐리다.
    void Write(Line& line, rocks::StringView text, const rocks::Vec2& at, const Look& look,
               rocks::usize dimFrom = MaxLetters) noexcept;
    void Place(const Plate& plate, const rocks::ui::CanvasSlot& slot, float radius) noexcept;
    void Update(double seconds) noexcept;
    void UpdatePlates(double seconds, double finish) noexcept;
    // 지난 링의 수, 시간, 점수다.
    void UpdateResults(double seconds, double finish, rocks::uint32 passed) noexcept;
    // 마지막으로 지난 링의 판정과 출발 글자다.
    void UpdateWords(double seconds, rocks::uint32 passed) noexcept;
    void Detach() noexcept;

    rocks::Allocator& allocator_;
    rocks::ObjectHandle tour_;
    rocks::AssetId letters_;
    rocks::SharedPtr<rocks::ui::AnchorCanvas> canvas_;
    rocks::SharedPtr<rocks::ui::GlassGroup> group_;
    rocks::SharedPtr<rocks::ui::AnchorCanvas> glasses_;
    // 띠이자 결과 카드, 이어서 지난 수, 속력이다.
    Plate main_;
    Plate comboPlate_;
    Plate speedPlate_;
    // 결과 카드의 내용이다. 띠의 내용(main_.content)과 자리를 바꾼다.
    rocks::SharedPtr<rocks::ui::AnchorCanvas> card_;
    rocks::SharedPtr<rocks::ui::Image> progress_;
    // 띠와 카드의 세 값: 지난 링의 수, 시간, 점수다.
    Line stripValues_[3];
    Line cardValues_[3];
    Line combo_;
    Line speed_;
    Line judgement_;
    Line points_;
    bool failed_ = false;
};

} // namespace sandbox
