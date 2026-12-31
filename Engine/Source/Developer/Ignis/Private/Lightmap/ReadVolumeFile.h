#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>

namespace rocks {

struct BakeScene;

} // namespace rocks

namespace rocks::bake_publish {

// worker가 쓴 볼륨 파일(결과나 미리보기) 하나를 읽고 해시와 범위를 검사한다.
//
// 인자:
// - sceneRevision: 구운 장면의 것이다. 다른 장면의 파일이면 CorruptData다.
//
// 실패: CorruptData(파일이 없거나 읽을 수 없거나 규칙과 다름), OutOfMemory.
Result<ignis::BakedVolumeFile>
ReadVolumeFile(const BakeScene& scene, const ContentHash& sceneRevision, StringView path) noexcept;

} // namespace rocks::bake_publish
