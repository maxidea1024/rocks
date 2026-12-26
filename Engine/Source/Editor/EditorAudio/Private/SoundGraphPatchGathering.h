#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <Object/AssetId.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;
struct AssetDiagnostic;

} // namespace rocks

namespace rocks::editor {

// Patch가 자기를 부르게 되는 편집을 받지 않는 까닭이다(끌어 놓기와 Details가 같은 글을 쓴다).
inline constexpr TextLiteral RecursivePatchText =
    Loc("SoundGraphEditor.RecursivePatch", "A patch cannot call itself");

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

// roots 가운데 하나가 patch이거나 patch를(다른 Patch를 거쳐서라도) 부르는지다. 부르는 관계는 저장된
// 색인의 것이다. 패키지를 열지 않는다. index가 null이면 roots만 견준다. 오류: 할당 실패.
//
// 사용 예:
//   auto recursive = CallsSoundGraphPatch(packages.Index(), chosen, thisPatch, allocator);
Result<bool> CallsSoundGraphPatch(const AssetIndex* index, Span<const Guid> roots, AssetId patch,
                                  Allocator& allocator) noexcept;

} // namespace rocks::editor
