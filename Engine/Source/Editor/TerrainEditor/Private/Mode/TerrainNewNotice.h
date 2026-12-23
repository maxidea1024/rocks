#pragma once

#include <Base/Types.h>

namespace rocks {

// 새 지형을 만들지 못한 까닭이다(Docs/Design/Terrain 7.9.6절). 패널의 단추 아래에 보인다. 글은
// TerrainNewNoticeText다.
enum class TerrainNewNotice : uint8 {
    None,
    // 가져올 파일이 그 사이 다른 크기로 바뀌었다. 배치는 다시 골랐다.
    FileSizeChanged,
    // 만들다 실패했다. 자세한 까닭은 로그에 있다.
    CreateFailed
};

} // namespace rocks
