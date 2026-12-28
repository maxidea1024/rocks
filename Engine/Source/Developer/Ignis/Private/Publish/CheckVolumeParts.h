#pragma once

#include "../Lightmap/BakeVolumeMismatch.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
struct BakeExtractResult;
struct BakedVolumeParts;

} // namespace rocks

namespace rocks::bake_publish {

// 게시할 몫이 주 Level에 저장된 볼륨과 맞는지 본다(Docs/Design/Ignis 14.18.8절). out은
// volume.parts와 같은 순서·길이다. 주 Level도 함께 게시하면 모두 None이다. 연 패키지를 닫지 않는다.
// 실패: OutOfMemory.
Result<void> CheckVolumeParts(EditorPackageSet& packages, const BakeExtractResult& extracted,
                              const BakedVolumeParts& volume,
                              Array<BakeVolumeMismatch>& out) noexcept;

// 이번에 게시하지 않은 편입된 Level 가운데, 주 Level의 새 볼륨과 범위가 다른 몫을 가진 것을 out에
// 더한다. 런타임은 그 몫을 쓰지 않는다. 연 패키지를 닫지 않는다. 실패: OutOfMemory.
Result<void> ListStaleVolumeParts(EditorPackageSet& packages, const BakeExtractResult& extracted,
                                  const BakedVolumeParts& volume, Array<AssetId>& out) noexcept;

} // namespace rocks::bake_publish
