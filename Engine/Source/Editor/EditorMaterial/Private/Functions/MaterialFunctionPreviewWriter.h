#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorFramework/Shell/AssetPreviewWriter.h>

namespace rocks::editor {

class AppliedAssetReader;

// 붙잡은 함수의 미리보기로, 그 함수를 보이는 임시 머티리얼을 쓰는 함수를 만든다(Docs/Design/
// MaterialEditor 15.6절 "임시 머티리얼"). applied는 다른 창이 적용하지 않은 에셋을 적용한 판으로
// 읽는 데 쓴다(없으면 열린 판). 만든 함수보다 오래 산다.
//
// 사용 예:
//   auto held = appliedEdits->Hold(function, preview, true,
//                                  MakeMaterialFunctionPreviewWriter(appliedEdits));
AssetPreviewWriter MakeMaterialFunctionPreviewWriter(AppliedAssetReader* applied) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
