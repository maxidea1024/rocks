#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

// 층 에셋을 저장해도 되는지 본다(Docs/Design/Hlod 2.1절). 편집기의 저장 전 hook이 부른다.
// packages에 열린 layer의 지금 값을 보고, 부모는 열어 보고 닫는다. 까닭은 로그에 남긴다.
//
// 이 층의 값이나 이 층에서 시작하는 부모 사슬이 어긋나면 InvalidArgument다. 부모를 열 수 없거나
// 부모의 값이 어긋난 것은 이 층을 고쳐서 풀 수 없으므로 Warning만 남기고 저장하게 한다. 그런 층은
// 굽기가 거절한다. 그 밖의 오류: 할당 실패.
//
// 사용 예:
//   .hook = AssetPreSaveHook::CreateLambda([](const AssetPreSaveArgs& args) noexcept {
//       return CheckHlodLayerBeforeSave(args.packages, args.asset);
//   })
ROCKS_HLODBUILD_API Result<void> CheckHlodLayerBeforeSave(EditorPackageSet& packages,
                                                          const AssetId& layer) noexcept;

} // namespace rocks
