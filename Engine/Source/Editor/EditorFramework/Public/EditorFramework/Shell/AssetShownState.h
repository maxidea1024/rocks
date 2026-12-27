#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// viewport가 보이는 에셋이 지금 문서와 같은가다(Docs/Design/RocksStrata 50.3절). 화면을 보고 문서를
// 고치는 기능(화면에 보이는 UV 채널 지우기 등)이 번호가 어긋난 채 고치지 않으려고 묻는다.
enum class AssetShownState : uint8 {
    // 마지막으로 보낸 상태가 지금 문서다. 그 상태를 쿠킹하지 못했으면 화면은 옛 모습이므로,
    // 개수처럼 그린 메시에서 바로 볼 수 있는 것은 따로 확인한다.
    Current,
    // 화면이 문서보다 옛 상태다. 새 모습을 준비하고 있거나, 편집본을 쓰지 못해 다음 변경을
    // 기다리거나, 적용하지 않은 변경이 있다.
    Outdated,
    // 저장하지 않은 변경을 보일 수 없는 에셋이고 화면은 저장된 파일이다(사람 없는 실행, 새 패키지,
    // 읽기 전용, 처음부터 편집본을 쓰지 못함).
    SavedOnly,
};

} // namespace rocks::editor
