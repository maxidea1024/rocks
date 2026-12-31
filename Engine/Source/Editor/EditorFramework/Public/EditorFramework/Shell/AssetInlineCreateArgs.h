#pragma once

#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetKindDesc.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 에셋 브라우저에서 이름을 지어 만들 새 에셋이다(Docs/Design/RocksStrata 33.12절 10 — UE
// IContentBrowserSingleton::CreateNewAsset). 글자는 부르는 동안만 산다.
//
// 사용 예(고른 머티리얼의 인스턴스):
//   auto begun = browsing.BeginCreate({.folder = "/Game/Materials",
//                                      .name = "M_Rock_Inst",
//                                      .type = ObjectTypeIdOf<MaterialInstance>(),
//                                      .create = AssetCreator::CreateLambda(...)});
//   if (begun) {
//       naming_ = Move(begun.Value());  // 멤버다. 결과를 버리면 요청이 바로 취소된다.
//   }
struct AssetInlineCreateArgs {
    // 만들 폴더의 논리 경로다("/Game" 아래).
    StringView folder{};
    // 처음 이름이다. 차 있으면 뒤에 번호를 붙인다.
    StringView name{};
    // 만들 에셋의 대표 타입이다(항목의 아이콘과 형식 글).
    TypeId type{};
    // 이름을 확정하면 한 번 부른다. 토큰을 놓으면 부르지 않는다. 비면 그 종류의 만드는 함수다. 실패
    // 알림은 만드는 쪽이 한다.
    AssetCreator create{};
};

} // namespace rocks::editor
