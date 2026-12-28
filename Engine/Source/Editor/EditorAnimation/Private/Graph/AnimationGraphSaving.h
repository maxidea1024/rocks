#pragma once

#include <AnimationGraphTools/AnimationGraphAppliedSignature.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHook.h>

namespace rocks {

class AnimationDocumentNodeRegistry;

} // namespace rocks

namespace rocks::editor {

// AnimationGraph의 저장 전 hook이 하는 일이다(Docs/Design/AnimationGraph 24.3절): 참조 배열을
// 문서에 맞추고, 컴파일한 프로그램을 에셋에 넣는다. 배열을 맞추며 연 패키지는 열어 둔다.
// signatures는 다른 창이 고치는 중인 그래프의 적용한 서명이다.
//
// 문서에 오류가 있으면 프로그램은 비고, 경고 로그를 남긴 뒤 성공이다. 고치는 도중의 그래프도 저장할
// 수 있어야 하기 때문이다.
//
// 오류: 참조 배열을 맞추는 오류(손상된 패키지 등), 문서의 진단이 없는 컴파일 오류(할당, registry).
//
// 사용 예:
//   .hook = AssetPreSaveHook::CreateLambda([this](const AssetPreSaveArgs& args) noexcept {
//       return SaveAnimationGraph(args, nodes_.Documents(),
//                                 signatures_.View(nodes_.Documents()));
//   })
Result<void> SaveAnimationGraph(const AssetPreSaveArgs& args,
                                const AnimationDocumentNodeRegistry& nodes,
                                Span<const AnimationGraphAppliedSignature> signatures) noexcept;

} // namespace rocks::editor
