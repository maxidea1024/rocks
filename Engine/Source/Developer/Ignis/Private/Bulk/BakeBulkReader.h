#pragma once

#include "BakeBulk.h"

namespace rocks::bake_bulk {

// 자리를 받아 둔 bulk를 읽는 곳이다. 추출의 창구(ExtractGameLane)가 구현한다. 읽는 동안 에셋을
// 옮기거나 지우는 일과 겹치지 않게 한다. 여러 스레드가 함께 불러도 된다.
class BakeBulkReader {
public:
    // ReadBakeBulk와 같다. 추출이 그만두는 중이면 Cancelled다.
    virtual Result<void> Read(const BakeBulk& bulk, Array<uint8>& out) noexcept = 0;

protected:
    ~BakeBulkReader() = default;
};

} // namespace rocks::bake_bulk
