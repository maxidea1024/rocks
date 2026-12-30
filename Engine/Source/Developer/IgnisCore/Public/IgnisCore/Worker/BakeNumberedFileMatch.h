#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 폴더 안 파일 이름이 가리키는 것이다(단위 파일이나 할당 파일).
struct BakeNumberedFileMatch {
    // 그 종류의 파일이나 임시 파일의 이름인지다.
    bool isMatch = false;
    // 쓰다 만 임시 파일(WriteFileAtomically)인지다.
    bool isTemporary = false;
    // 단위 번호나 할당 번호다.
    uint32 number = 0;
};

} // namespace rocks::ignis
