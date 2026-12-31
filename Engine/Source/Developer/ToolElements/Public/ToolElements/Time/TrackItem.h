#pragma once

#include <Curves/CurveTypes.h>
#include <Localization/Text.h>
#include <UiCore/ColorRef.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 트랙 항목의 번호다. 소스가 정하고, 한 소스 안에서 겹치지 않는다. 항목을 옮겨도 같다.
enum class TrackItemId : uint64 {
    None = 0,
};

enum class TrackItemKind : uint8 {
    // 시간 하나다(start와 end가 같다).
    Key,
    // start부터 end까지의 막대다.
    Bar,
    // 시간 하나에 붙는 이름 상자다(start와 end가 같다). 줄에 TrackLane::hasMarkers가 있으면 아래
    // 줄까지 세로선이 이어진다.
    Marker,
};

// 트랙에 그리는 항목 하나다(TrackLaneSource가 채운다).
struct TrackItem {
    TrackItemId id = TrackItemId::None;
    TrackItemKind kind = TrackItemKind::Key;
    double start = 0;
    double end = 0;
    // 막대와 표시와 키의 색이다. 고르거나 가리킨 것은 테두리나 전체가 테마의 색이 된다.
    ColorRef color = ColorRef::FromTheme(ThemeSlot::White);
    // 읽기 전용 항목은 고를 수만 있다.
    bool readOnly = false;
    // 키 그림을 정한다. 막대에는 뜻이 없다.
    CurveInterp interp = CurveInterp::Cubic;
    // 막대나 표시의 안, 키의 옆(TrackLane::keyNames), 툴팁에 보이는 이름이다.
    Text name;
    // 항목의 툴팁이다. 비어 있으면 이름과 시간을 보인다.
    Text toolTip;
    // 이름 앞의 작은 그림이다. 비어 있으면 없다. 키에서는 이름을 그리는 줄에만 있다.
    VectorImageKey icon{};
    // 아이콘의 색이다. SVG는 흰색으로 그린다.
    ColorRef iconColor = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    // 아이콘 위의 툴팁이다. 비어 있으면 항목의 툴팁이다.
    Text iconToolTip;
    // 줄을 TrackLane::tiers로 나눈 단이다. 위가 0이다. 넘으면 마지막 단이다.
    uint8 tier = 0;
};

// 항목의 새 자리다(TrackLaneSource::MoveItems). 키와 표시는 start와 end가 같다. lane은 새 줄이고,
// TrackLaneSource::CanMoveToLane을 재정의하지 않았으면 늘 지금 줄이다.
struct TrackItemPlace {
    TrackItemId id = TrackItemId::None;
    double start = 0;
    double end = 0;
    usize lane = 0;
};

// 트랙 한 행의 모양이다.
struct TrackLane {
    // 행 높이(픽셀)다. 옆 목록의 행 높이와 같게 준다.
    float height = 24;
    bool readOnly = false;
    // 줄을 이만큼 똑같이 나눠 항목을 놓는다(TrackItem::tier). 0은 1이다. 이어진 막대를 번갈아
    // 놓으면 경계가 보인다.
    uint8 tiers = 1;
    // 키의 오른쪽에 이름을 그린다. 같은 줄의 다음 항목 앞에서 자른다.
    bool keyNames = false;
    // 표시(TrackItemKind::Marker)가 있는 줄이다. 표시를 두는 줄은 켜야 한다. 표시마다 마지막 줄까지
    // 세로선을 긋고, 화면 왼쪽 밖의 표시도 상자가 걸치게 읽는다. 이 줄이 위로 넘어가 보이지 않을
    // 때도 읽는다.
    bool hasMarkers = false;
    // 겹치는 표시를 상자 하나로 모은다. 번호처럼 짧은 이름의 표시만 있는 줄에 쓴다. hasMarkers도
    // 켜야 한다. 모은 상자는 처음과 마지막 이름을 "3–5"처럼 잇고, 툴팁을 이어 붙이고, 색이 섞이면
    // 회색이다. 이 줄의 표시는 고르거나 끌 수 없고 세로선이 없다. 누르면 빈 곳과 같다.
    bool joinsMarkers = false;
    // 끌기로 같은 시간에 겹친 키를 지우지 않는다.
    bool keepOverlappedKeys = false;
    // 소스가 TrackLaneSource::PaintLane으로 그린다. 화면은 줄 바탕과 눈금만 그린다. 항목이 있으면
    // 고르기와 툴팁은 그대로다. 표시의 세로선도 긋지 않고, 이름 상자는 이름이 없는 폭으로 잡힌다.
    bool sourcePainted = false;
};

} // namespace rocks::ui
