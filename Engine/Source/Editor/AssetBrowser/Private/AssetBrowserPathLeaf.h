#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 논리 경로 path("/Game/Props/Rock")의 마지막 구성 요소("Rock")다(끌어 놓기 이름·같은 이름으로
// 옮기기·폴더 복사 뿌리 이름). '/'가 없으면 path 그대로이고, '/'로 끝나면 빈 글이다. 결과는 path를
// 가리킨다(path보다 오래 쓰지 않는다).
//
// 사용 예:
//   const StringView name = AssetBrowserPathLeaf("/Game/Props/Rock"); // "Rock"
inline StringView AssetBrowserPathLeaf(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/') {
        --at;
    }

    return path.SliceBytes(at, path.ByteCount() - at);
}

} // namespace rocks::editor
