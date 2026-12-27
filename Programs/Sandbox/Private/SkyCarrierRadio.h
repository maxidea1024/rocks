#pragma once

#include "SkyCarrierHudText.h"
#include "SkyCarrierRadioLines.h"

#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <World/Actor.h>

namespace sandbox {

// 투어 시각(초)에 무전의 말소리가 들리는 정도다(0–1). 말이 시작하고 끝날 때 매끄럽게 변한다. 다른
// 소리가 이만큼 비켜 준다. 투어가 아니면(음수) 0이다.
double SkyCarrierRadioTalkAt(double tourSeconds) noexcept;

// 무전의 자막이다(Docs/Design/SkyCarrierDemo.ko.md "무전"). 화면 아래 가운데에 말하는 이의 호출
// 부호와 대사를 말이 들리는 동안 띄운다. 소리는 SkyCarrierTrack이 튼다. 대사와 시각의 정본은
// make_radio.py다.
//
// 호스트가 게임 viewport UI를 걸었을 때만 그 전체 화면 층에 붙는다. 없으면 아무것도 하지 않는다.
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierRadio final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(SkyCarrierRadio, rocks::Actor, 0x3f8ad16c57e2904bull, 0xd1720e9b46fc835aull)

public:
    explicit SkyCarrierRadio(rocks::Allocator& allocator) noexcept;

    // tour는 SkyCarrierTourCamera, letters는 글자 그림 텍스처(T_CourseHud)다. FinishSpawning 전에
    // 부른다.
    void Setup(rocks::ObjectHandle tour, rocks::AssetId letters) noexcept {
        tour_ = tour;
        letters_ = letters;
    }

    void OnTick(const rocks::TickContext& context) noexcept override;
    void OnDestroy(rocks::EndPlayReason reason) noexcept override;

private:
    // 화면 요소를 만들어 붙인다. 오류: 요소 생성 실패.
    rocks::Result<void> Build() noexcept;
    void Detach() noexcept;

    rocks::Allocator& allocator_;
    rocks::ObjectHandle tour_;
    rocks::AssetId letters_;
    rocks::SharedPtr<rocks::ui::AnchorCanvas> canvas_;
    SkyCarrierHudLine speaker_;
    SkyCarrierHudLine words_;
    bool failed_ = false;
};

} // namespace sandbox
