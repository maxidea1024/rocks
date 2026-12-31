#pragma once

#include <Core/Text/String.h>

namespace rocks::bake_session {

// 장면 하나를 굽는 폴더의 경로다(BakeSessionFolder::Open). 열지 않았으면 비어 있다.
struct ROCKS_IGNIS_API BakeRevisionFolder {
    BakeRevisionFolder() noexcept;

    String directory;
    String scenePath;
    // worker의 결과다.
    String outDirectory;
};

} // namespace rocks::bake_session
