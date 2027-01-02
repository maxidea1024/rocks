#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

// 저장하느라 연 패키지를 끝날 때 닫는다. 전부터 열려 있던 것은 그대로 둔다. 저장하지 않은 편집은
// 버린다.
class HlodTemporaryPackages {
public:
    HlodTemporaryPackages(Allocator& allocator, EditorPackageSet& packages) noexcept;
    ~HlodTemporaryPackages();

    HlodTemporaryPackages(const HlodTemporaryPackages&) = delete;
    HlodTemporaryPackages& operator=(const HlodTemporaryPackages&) = delete;

    // 지금 열린 패키지를 적는다. 패키지를 열기 전에 부른다. 오류: 할당 실패.
    Result<void> Begin() noexcept;

private:
    EditorPackageSet& packages_;
    Array<AssetId> before_;
    bool isBegun_ = false;
};

} // namespace rocks
