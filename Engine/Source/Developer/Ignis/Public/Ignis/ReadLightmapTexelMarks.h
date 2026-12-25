#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkSet.h>
#include <Object/AssetId.h>
#include <StaticLighting/Lightmap/LightingAtlasTextures.h>

namespace rocks {

// 어느 자료의 texel 상태를 읽을지다.
struct LightmapTexelMarkSource {
    // ProjectLayout::IntermediateDirectory다.
    StringView intermediateDirectory;
    // 자료를 가진 Level이다.
    AssetId level;
    // 지금 화면이 쓰는 자료의 값이다: LevelLightingData::checksum과
    // LevelLightingRegistry가 준 atlas.
    ContentHash checksum;
    Span<const LightingAtlasTextures> atlases;
};

// 게시가 남긴 texel 상태 파일을 읽는다(Docs/Design/Ignis 14.19.6절). 편집기의 보기 모드
// LightmapTexels가 쓴다. 파일은 구운 컴퓨터에만 있으므로 없는 것이 흔하다. 어느 스레드에서나
// 부른다.
//
// 실패: NotFound(파일이 없거나, 다른 굽기의 것), Unsupported(형식 판이 다름), CorruptData,
// OutOfMemory, 그 밖은 파일을 읽는 오류다. 그 Level의 물체는 "모름"으로 보여 준다.
//
// 예:
//   auto marks = ReadLightmapTexelMarks({layout.IntermediateDirectory(), level, checksum,
//   atlases}); if (marks) { /* marks.Value().atlases를 화면에 올린다 */ }
ROCKS_IGNIS_API Result<ignis::LightmapTexelMarkSet>
ReadLightmapTexelMarks(const LightmapTexelMarkSource& source) noexcept;

} // namespace rocks
