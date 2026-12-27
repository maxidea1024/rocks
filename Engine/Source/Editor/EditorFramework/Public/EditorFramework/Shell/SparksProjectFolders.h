#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 프로젝트의 Sparks 원문을 읽는 데 드는 폴더다(SparksProject::FindFolders). 저장 컴파일이 도구에
// 넘기는 폴더와 같다.
struct SparksProjectFolders {
    explicit SparksProjectFolders(Allocator& allocator) noexcept
        : packages(allocator), schemas(allocator) {
    }

    // 패키지 폴더다(`SparksPackage.json5`가 있는 폴더).
    Array<String> packages;
    // binding schema와 리터럴 사전 폴더다.
    Array<String> schemas;
};

} // namespace rocks::editor
