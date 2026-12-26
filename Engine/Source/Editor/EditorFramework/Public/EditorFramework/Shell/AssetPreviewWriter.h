#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 붙잡은 에셋 asset의 미리보기 에셋 preview를 absolutePath에 쓴다(ShellAppliedEdits::Hold). 비면
// asset의 사본이다(EditorPackageSet::WriteAliasCopy). 그대로는 그릴 수 없는 에셋(머티리얼 함수)의
// 편집기가 그릴 수 있는 에셋을 만들어 쓸 때 준다. 셸이 사본을 쓸 때마다 UI 스레드에서 부른다.
// 오류를 돌려주면 셸은 앞의 미리보기를 그대로 둔다.
//
// 사용 예:
//   auto writer = AssetPreviewWriter::CreateLambda(
//       [](EditorPackageSet& packages, AssetId asset, AssetId preview, StringView path) noexcept {
//           return packages.WriteDerivedCopy(asset, preview, TypeIdOf<Material>(), &Fill, nullptr,
//                                            path);
//       });
using AssetPreviewWriter = Delegate<Result<void>(EditorPackageSet& packages, AssetId asset,
                                                 AssetId preview, StringView absolutePath)>;

} // namespace rocks::editor
