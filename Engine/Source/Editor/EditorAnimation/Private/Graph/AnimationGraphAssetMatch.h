#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// asset(클립, 블렌드, 애니메이션 그래프, 스켈레탈 메시)이 skeleton의
// 것인지다(Docs/Design/AnimationGraph 24.8.3, 23.4절). 열린 에셋은 저장하지 않은 값도 보고, 닫힌
// 에셋은 열지 않고 색인의 의존성을 본다. skeleton이 빈 id면 늘 참이다. 읽을 수 없는 에셋은
// 거짓이다.
//
// 사용 예(에셋 칸):
//   edit.acceptsAsset = [...](AssetId asset) { return UsesAnimationSkeleton(packages, asset, own);
//   };
bool UsesAnimationSkeleton(EditorPackageSet& packages, AssetId asset, AssetId skeleton) noexcept;

// root를 부르면 graph가 자기를 부르게 되는지다: root가 graph이거나, root가 부르는 그래프를 끝까지
// 따라가면 graph가 나온다. 열린 그래프는 지금 부르는 것을, 닫힌 그래프는 색인을 본다. 오류: 열린
// 그래프를 읽을 수 없음, 할당 실패.
Result<bool> CallsAnimationGraph(EditorPackageSet& packages, AssetId root, AssetId graph,
                                 Allocator& allocator) noexcept;

} // namespace rocks::editor
