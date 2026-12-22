#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::detail {

// 지금 열려 있는 패키지 id를 id 순으로 out에 담는다(비우고 채운다). 잠깐 열어 읽은 뒤
// EditorPackageSet::CloseTemporary(out)로 되돌릴 때 쓴다. 오류: 할당 실패.
Result<void> ListOpenPackages(const EditorPackageSet& packages, Array<AssetId>& out) noexcept;

} // namespace rocks::detail
