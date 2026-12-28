#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::asset_index_detail {

// 색인 항목 하나를 깊게 복사한다(to는 allocator로 만든 빈 항목 — AssetIndexCopy.cpp).
Result<void> CopyIndexEntry(Allocator& allocator, const AssetIndexEntry& from,
                            AssetIndexEntry& to) noexcept;

} // namespace rocks::asset_index_detail
