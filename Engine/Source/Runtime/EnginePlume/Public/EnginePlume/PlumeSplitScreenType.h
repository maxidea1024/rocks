#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 분할 화면 배치다(UE ESplitScreenType::Type — Docs/Design/Plume/09-DataPorts/
// 09.18-Pu8g1CameraPort.ko.md 9.18.2절). CameraPort의 GetSplitscreenInfo 출력이고 Plume enum
// 타입(같은 이름)으로도 등록된다(RegisterEnginePlumePorts). 값은 UE 값과 같다(0–10). UE 개수 표지
// SplitTypeCount는 항목이 아니다. Rocks 게임 viewport에 분할 화면 배치가 없어 지금은 늘 None이다
// (PUO32).
ROCKS_ENUM()
enum class PlumeSplitScreenType : uint8 {
    None = 0,
    TwoPlayerHorizontal = 1,
    TwoPlayerVertical = 2,
    ThreePlayerFavorTop = 3,
    ThreePlayerFavorBottom = 4,
    ThreePlayerVertical = 5,
    ThreePlayerHorizontal = 6,
    ThreePlayerGrid = 7,
    FourPlayerGrid = 8,
    FourPlayerVertical = 9,
    FourPlayerHorizontal = 10,
};

} // namespace rocks
