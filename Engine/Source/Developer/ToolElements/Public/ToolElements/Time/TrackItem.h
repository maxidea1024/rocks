#pragma once

#include <Core/Math/Color.h>
#include <Curves/CurveTypes.h>
#include <Localization/Text.h>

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
};

// 트랙에 그리는 항목 하나다(TrackLaneSource가 채운다).
struct TrackItem {
    TrackItemId id = TrackItemId::None;
    TrackItemKind kind = TrackItemKind::Key;
    double start = 0;
    double end = 0;
    LinearColor color = LinearColor::White();
    // 읽기 전용 항목은 고를 수만 있다.
    bool readOnly = false;
    // 키 그림을 정한다. 막대에는 뜻이 없다.
    CurveInterp interp = CurveInterp::Cubic;
    // 막대 안과 툴팁에 보이는 이름이다.
    Text name;
};

// 항목의 새 자리다(TrackLaneSource::MoveItems). 키는 start와 end가 같다.
struct TrackItemPlace {
    TrackItemId id = TrackItemId::None;
    double start = 0;
    double end = 0;
};

// 트랙 한 행의 모양이다.
struct TrackLane {
    // 행 높이(픽셀)다. 옆 목록의 행 높이와 같게 준다.
    float height = 24;
    bool readOnly = false;
};

} // namespace rocks::ui
