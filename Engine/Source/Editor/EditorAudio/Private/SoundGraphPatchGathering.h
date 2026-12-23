#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

namespace rocks {

class EditorPackageSet;
struct AssetDiagnostic;

} // namespace rocks

namespace rocks::editor {

// roots Patch와 그 안에서 부르는 Patch의 문서 사본을 patches에 모은다(Docs/Design/AudioSystem
// 3.60a.5절·3.60a.8절). 열린 패키지는 저장하지 않은 편집까지 읽고, 닫힌 것은 열어 읽은 뒤 다시
// 닫는다. 닫지 못하면 Error 로그다. 오류는 SoundGraphPatchSources::Gather와 같고 failure를 채운다.
//
// 사용 예:
//   soundgraph::SoundGraphPatchSources patches(allocator);
//   AssetDiagnostic failure;
//   auto gathered = GatherSoundGraphPatches(packages, roots, allocator, patches, failure);
Result<void> GatherSoundGraphPatches(EditorPackageSet& packages, Span<const Guid> roots,
                                     Allocator& allocator,
                                     soundgraph::SoundGraphPatchSources& patches,
                                     AssetDiagnostic& failure) noexcept;

} // namespace rocks::editor
