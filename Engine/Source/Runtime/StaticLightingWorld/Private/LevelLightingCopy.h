#pragma once

#include <Core/Result.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>

// 등록부가 LevelLightingData 테이블을 자기 사본으로 옮기는 깊은 복사다(Docs/Design/Ignis 14.6.8절
// 3). 배열 칸은 to의 할당기로 새로 만든다. 자료 타입에 칸을 더하면(IG3 등) 여기도 함께 고친다 —
// 시험(StaticLightingWorld_RegistryCopiesEveryField)이 칸마다 원본과 비교한다. 오류: 할당 실패.
namespace rocks {

Result<void> CopyLightmapInstanceEntry(LightmapInstanceEntry& to,
                                       const LightmapInstanceEntry& from) noexcept;

Result<void> CopyVolumeLightmapEntry(VolumeLightmapEntry& to,
                                     const VolumeLightmapEntry& from) noexcept;

} // namespace rocks
