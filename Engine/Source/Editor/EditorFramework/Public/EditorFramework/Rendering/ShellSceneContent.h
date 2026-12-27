#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 셸 장면이 보이는 에셋과 저장된 파일의 관계다(Docs/Design/RocksStrata 55.3.1절). 저장한 내용으로
// 그린 결과가 필요한 쪽(지형 grass map)이 그리기 전에 묻는다.
enum class ShellSceneContent : uint8 {
    // 저장된 내용이거나, 저장하지 않은 편집본을 보이는 중이다.
    Current,
    // 저장한 새 내용을 읽고 있다. ShellSceneRendering::Advance를 되풀이하면 끝난다.
    Updating,
    // 새 내용이 아직 전해지지 않았고 Advance로는 끝나지 않는다: 다음 프레임이 할 일이거나, 알리는
    // 데 실패했다.
    Outdated,
};

} // namespace rocks::editor
