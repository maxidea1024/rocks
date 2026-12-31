#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Backend/BakeVolumeUnitFile.h>
#include <IgnisCore/Scene/BakeScene.h>

#include "BakeUnitStore.h"

// 이번 굽기가 쓰거나 확인한 단위 파일을 다시 읽는다. 후처리와 미리보기가 함께 쓴다. hash는 그때의
// 해시(StoredBakeUnit::hash)다. 해시가 헤더까지 덮으므로 같으면 다른 단위나 다른 조건의 파일이
// 아니다.
//
// 실패: CorruptData(파일이 없거나 그 뒤에 바뀜), OutOfMemory.
namespace rocks::ignis {

// 단위 파일을 통째로 읽는다. 크기는 그 단위에서 나올 수 있는 만큼까지다. 해시는 보지 않는다.
ErrorCode ReadStoredUnitBytes(BakeUnitStore& store, const BakeScene& scene,
                              const BakeWorkUnit& unit, Array<uint8>& bytes,
                              Allocator& allocator) noexcept;

Result<BakeUnitFile> ReadStoredLightmapUnit(BakeUnitStore& store, const BakeScene& scene,
                                            const BakeWorkUnit& unit, const ContentHash& hash,
                                            Allocator& allocator) noexcept;

Result<BakeVolumeUnitFile> ReadStoredVolumeUnit(BakeUnitStore& store, const BakeScene& scene,
                                                const BakeWorkUnit& unit, const ContentHash& hash,
                                                Allocator& allocator) noexcept;

} // namespace rocks::ignis
