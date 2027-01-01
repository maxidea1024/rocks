#pragma once

#include <Base/Types.h>

namespace rocks {

// 미리 쥔 머티리얼(RenderMaterialHold)의 상태다(Docs/Design/MaterialHold 3.2절).
enum class RenderMaterialHoldState : uint8 {
    // 쥔 것이 없다. World가 끝난 핸들도 이것이다.
    Empty,
    // World에 장면 연결이 없다(전용 서버, 화면 없는 실행). 기다려도 바뀌지 않을 수 있다.
    NoRenderer,
    // 준비하는 중이다.
    Loading,
    // 지금 컴포넌트에 지정하면 그 프레임에 이 머티리얼로 그린다.
    Ready,
    // 읽기, 해석, 셰이더 가운데 하나가 실패했거나, 요청하지 못했거나, 그래픽 장치를 잃었다.
    Failed
};

} // namespace rocks
