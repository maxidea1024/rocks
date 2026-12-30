#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>

// 굽기 결과 테이블의 검색이다(Docs/Design/Ignis 14.6.8절). LevelLightingData의
// FindInstance·FindLight· FindVolume과 등록부(StaticLightingWorld — 테이블의 사본)가 같은 함수를
// 쓴다. 테이블은 LevelLightingData 테이블 규칙대로 정렬되어 있어야 한다(Validate 뒤 — instances
// (key, lod), lights key, volumes levelInstance 오름차순). 이분 탐색이고 실패하지 않는다. 없으면
// null이다.
//
// 사용 예:
//   const LightmapInstanceEntry* entry =
//       FindLightmapInstance(Span<const LightmapInstanceEntry>(copy.Data(), copy.Size()), key, 0);
namespace rocks {

// (key, lod) 인스턴스 결과다.
ROCKS_STATICLIGHTING_API const LightmapInstanceEntry*
FindLightmapInstance(Span<const LightmapInstanceEntry> instances, const LightBakeKey& key,
                     uint32 lod) noexcept;

// key 광원 결과다.
ROCKS_STATICLIGHTING_API const LightBakeLightEntry*
FindBakedLight(Span<const LightBakeLightEntry> lights, const LightBakeKey& key) noexcept;

// levelInstance 몫의 볼륨 라이트맵이다(빈 Guid는 자료를 가진 Level 자신).
ROCKS_STATICLIGHTING_API const VolumeLightmapEntry*
FindVolumeLightmap(Span<const VolumeLightmapEntry> volumes, const Guid& levelInstance) noexcept;

} // namespace rocks
