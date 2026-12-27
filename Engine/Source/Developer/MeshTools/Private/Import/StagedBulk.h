#pragma once

#include <Object/AssetId.h>
#include <AssetRuntime/BulkData.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class EditorPackageSet;
class MemoryBulkSource;

// ref의 byte를 열린 패키지 id의 저장 전 bulk로 옮기고 ref를 새 것으로 바꾼다. 오류: 읽기·저장소의
// 오류, 할당 실패(ref는 그대로다).
Result<void> StageBulkRef(EditorPackageSet& packages, AssetId id, MemoryBulkSource& bulk,
                          BulkDataRef& ref, Allocator& allocator) noexcept;

} // namespace rocks
