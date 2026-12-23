#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectRefs.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <World/Actor.h>

namespace sandbox {

// 링 코스의 게임 화면이다(Docs/Design/SkyCarrierDemo.ko.md "링 코스"): 지난 링의 수, 시간, 점수,
// 속력과 "+500"·"COURSE CLEAR" 같은 큰 글자. 투어가 링 코스를 지날 때만 보인다. 엔진 글꼴 에셋이
// 아직 없으므로 글자는 그림 한 장(T_CourseHud — make_carrier_content.py)의 조각이다: Release에서도
// 보인다.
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
    // 그림에서 잘라 낸 한 조각을 보이는 자리다. 같은 조각·색이면 다시 그리지 않는다.
    struct Picture {
        rocks::SharedPtr<rocks::ui::Image> image;
        rocks::int32 piece = -1;
        float opacity = -1.0f;
    };

    static constexpr rocks::usize MaxDigits = 8;

    // 숫자 줄이다. 글자는 HudDigits(SkyCarrierHud.cpp)에 있는 것만 쓴다.
    struct Digits {
        Picture cells[MaxDigits];
        rocks::usize count = 0;
    };

    // 화면 요소를 만들어 붙인다. 오류: 요소 생성 실패.
    rocks::Result<void> Build() noexcept;
    rocks::Result<void> AddPicture(const rocks::ui::CanvasSlot& slot, Picture& picture) noexcept;
    rocks::Result<void> AddPlate(const rocks::ui::CanvasSlot& slot) noexcept;
    rocks::Result<void> AddDigits(const rocks::ui::CanvasSlot& first, rocks::usize count,
                                  Digits& digits) noexcept;
    void Set(Picture& picture, rocks::int32 piece, float opacity) noexcept;
    void Write(Digits& digits, rocks::StringView text, float opacity = 1.0f) noexcept;
    void Update(double seconds) noexcept;
    void Detach() noexcept;

    rocks::Allocator& allocator_;
    rocks::ObjectHandle tour_;
    rocks::AssetId letters_;
    rocks::SharedPtr<rocks::ui::AnchorCanvas> canvas_;
    Digits rings_;
    Digits time_;
    Digits score_;
    Digits speed_;
    Digits bonus_;
    Picture banner_;
    bool failed_ = false;
};

} // namespace sandbox
