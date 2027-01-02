#pragma once

#include <Animation/Skeleton.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>

namespace rocks::plant {

// 스켈레톤의 본을 bones로 바꾼다(Docs/Design/Foliage 19.4절). 사람이 단 것 가운데 남은 본을
// 가리키는 것은 지키고, 사라진 본의 가상 본, 소켓, 커브의 연결, 블렌드 프로필의 항목은 빼고 경고를
// 남긴다.
//
// path: 경고에 적을 경로다.
//
// 오류: 이름을 등록하지 못함, ValidateSkeleton의 것, 할당 실패. 실패하면 skeleton은 일부만 바뀌었을
// 수 있다.
Result<void> WritePlantSkeleton(Span<const PlantExportBone> bones, StringView path, NamePool& names,
                                Skeleton& skeleton) noexcept;

} // namespace rocks::plant
