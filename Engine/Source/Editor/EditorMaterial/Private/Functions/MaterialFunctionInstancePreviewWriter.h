#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorFramework/Shell/AssetPreviewWriter.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class AppliedAssetReader;

// 붙잡은 함수 인스턴스의 미리보기 사본 둘을 쓰는 함수다(Docs/Design/MaterialEditor 15.7절 "미리보기
// 사본 둘"). 바탕은 사슬 끝 함수를 보이는 임시 머티리얼이고, 미리보기는 사슬의 값을 모두 합쳐 그
// 바탕을 부모로 둔 임시 머티리얼 인스턴스다. applied는 다른 창이 적용하지 않은 에셋을 적용한 판으로
// 읽는 데 쓴다(없으면 열린 판). 만든 함수보다 오래 산다.
//
// 둘 다 부모가 없거나 사슬 끝의 함수를 읽지 못하면 DependencyFailed다.
//
// 사용 예:
//   auto held = appliedEdits->Hold(instance, preview, true,
//                                  MakeMaterialFunctionInstancePreviewWriter(appliedEdits),
//                                  MakeMaterialFunctionInstancePreviewBase(instance,
//                                  appliedEdits));
AssetPreviewWriter MakeMaterialFunctionInstancePreviewWriter(AppliedAssetReader* applied) noexcept;
AssetPreviewBase MakeMaterialFunctionInstancePreviewBase(AssetId instance,
                                                         AppliedAssetReader* applied) noexcept;

// 바탕 사본의 id다. 인스턴스마다 늘 같다(창을 다시 열어도 쿠킹 결과가 쌓이지 않는다).
AssetId MaterialFunctionInstanceBaseId(AssetId instance) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
