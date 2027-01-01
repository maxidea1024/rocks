#pragma once

#include "IgnisAllocator.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::detail {

// 지금 열려 있는 패키지 id를 id 순으로 out에 담는다(비우고 채운다). 잠깐 열어 읽은 뒤
// EditorPackageSet::CloseTemporary(out)로 되돌릴 때 쓴다. 오류: 할당 실패.
Result<void> ListOpenPackages(const EditorPackageSet& packages, Array<AssetId>& out) noexcept;

// asset의 패키지를 돌려준다. 닫혀 있었으면 열고, 그 앞에 열려 있던 것을 before에 담는다. 이미 열려
// 있었으면 before는 비고 wasOpen이 참이다. 오류: 열기의 오류, 할당 실패.
Result<ObjectHandle> OpenPackageBriefly(EditorPackageSet& packages, AssetId asset,
                                        Array<AssetId>& before, bool& wasOpen) noexcept;

// OpenPackageBriefly가 연 것과 딸려 열린 것을 닫는다. 닫지 못하면 Warning을 남긴다. 이미 읽은 값은
// 맞고, 남은 패키지는 열린 채로 있을 뿐이다.
void CloseBriefPackages(EditorPackageSet& packages, Span<const AssetId> before) noexcept;

// asset의 패키지를 read(ObjectHandle)에 넘긴다. 닫혀 있던 것은 열었다가 도로 닫는다. read의 결과를
// 돌려준다. 게임 스레드에서 부른다.
//
// 예: auto read = ReadPackage(packages, mesh, [&](ObjectHandle package) noexcept { ... });
template <class Read>
Result<void> ReadPackage(EditorPackageSet& packages, AssetId asset, Read&& read) noexcept {
    Array<AssetId> before(IgnisAllocator());
    bool wasOpen = false;
    auto opened = OpenPackageBriefly(packages, asset, before, wasOpen);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    Result<void> result = read(opened.Value());
    if (!wasOpen) {
        CloseBriefPackages(packages, before.View());
    }

    return result;
}

} // namespace rocks::detail
