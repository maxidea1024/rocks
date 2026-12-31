#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

inline constexpr TextLiteral AnimationGraphRecursiveCallText =
    Loc("AnimationGraphEditor.Details.RecursiveCall", "An animation graph cannot call itself");

// asset(클립, 블렌드, 컴포지션, 애니메이션 그래프, 스켈레탈 메시)이 skeleton의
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

// 그래프가 에셋을 쓸 수 있는지다.
enum class AnimationGraphAssetFit : uint8 {
    Fits,
    // 색인에도 열린 패키지에도 없다.
    Missing,
    OtherSkeleton,
    // 부르면 자기를 부르게 된다.
    Recursive,
    // 부르는 관계를 읽을 수 없다.
    Unreadable
};

// 에셋을 쓸 그래프다. skeleton이 빈 id면 스켈레톤을 보지 않는다.
struct AnimationGraphAssetUser {
    AssetId graph{};
    AssetId skeleton{};
};

// user가 asset을 쓸 수 있는지다(24.8.3, 27.2.3절). isGraph면 부르는 관계도 본다. Details의 에셋
// 칸과 끌어 놓기가 함께 쓴다.
AnimationGraphAssetFit FitAnimationGraphAsset(EditorPackageSet& packages, AssetId asset,
                                              bool isGraph, const AnimationGraphAssetUser& user,
                                              Allocator& allocator) noexcept;

// 열린 graph가 고른 스켈레톤이다. 고르지 않았거나 읽을 수 없으면 null이다.
AssetId ReadAnimationGraphSkeleton(EditorPackageSet& packages, ObjectHandle graph) noexcept;

} // namespace rocks::editor
