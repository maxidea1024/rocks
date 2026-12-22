#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 폴더 안 파일 이름이 가리키는 것이다.
struct BakeUnitFileMatch {
    // 단위 파일이나 그 임시 파일의 이름인지다.
    bool isUnitFile = false;
    // 쓰다 만 임시 파일(WriteFileAtomically)인지다.
    bool isTemporary = false;
    uint32 unit = 0;
};

} // namespace rocks::ignis
