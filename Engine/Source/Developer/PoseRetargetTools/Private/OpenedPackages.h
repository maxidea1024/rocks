#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {
class EditorPackageSet;
}

namespace rocks::clip_retarget {

// 읽거나 쓰려고 잠깐 연 패키지를 범위가 끝날 때 닫는다. 앞에서 열려 있던 것은 그대로다. 범위가
// 끝나기 전에 이번에 연 패키지를 모두 저장하거나 되돌려 둔다.
//
//   OpenedPackages opened(set, allocator);
//   if (auto begun = opened.Begin(); !begun) { return begun; }
//   auto package = set.Open(id);
class OpenedPackages {
public:
    OpenedPackages(EditorPackageSet& set, Allocator& allocator) noexcept;
    ~OpenedPackages();
    OpenedPackages(const OpenedPackages&) = delete;
    OpenedPackages& operator=(const OpenedPackages&) = delete;

    // 지금 열린 패키지를 적어 둔다. 오류: OutOfMemory.
    Result<void> Begin() noexcept;

private:
    EditorPackageSet* set_;
    Array<AssetId> before_;
    bool begun_ = false;
};

} // namespace rocks::clip_retarget
