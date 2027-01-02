#pragma once

#include "../SkeletonAssetCreate.h"

#include <Core/Containers/Span.h>

namespace rocks::editor {

class ShellAssetBrowsing;

inline constexpr StringView NewAnimationCompositionName = "NewAnimationComposition";

// 빈 컴포지션의 만들기다. 기본 슬롯의 줄과 Default 섹션이 있다.
SkeletonAssetKind AnimationCompositionAssetKind() noexcept;

// 스켈레톤을 고르고 이름을 지은 뒤 빈 컴포지션을 만든다(Docs/Design/AnimationComposition 13.2절 —
// UE UAnimMontageFactory). 기본 슬롯의 줄과 Default 섹션이 있다. 흐름과 실패는
// BeginSkeletonAssetCreate다.
void BeginAnimationCompositionCreate(const SkeletonAssetCreateServices& services,
                                     const AssetCreationStart& start) noexcept;

// skeleton을 쓰는 빈 컴포지션을 만들어 저장한다. 오류: CreateSkeletonAsset과
// InitializeAnimationComposition의 오류.
Result<AssetId> CreateAnimationComposition(const SkeletonAssetCreateServices& services,
                                           const AssetCreateArgs& args, AssetId skeleton) noexcept;

// clip 전체가 세그먼트 하나로 든 컴포지션을 만들어 저장한다. 스켈레톤은 클립의 것이다. 실패는 셸
// 알림으로도 띄운다. 오류: 열린 에셋 세션이 없음 NotReady, 클립을 놓을 수 없음(스켈레톤이 없음,
// 길이가 0) InvalidArgument, CreateSkeletonAsset의 오류.
Result<AssetId> CreateAnimationCompositionFromClip(const SkeletonAssetCreateServices& services,
                                                   const AssetCreateArgs& args,
                                                   AssetId clip) noexcept;

// 고른 클립마다 하나씩 만든다. 이름은 클립의 이름에 "_Composition"을 붙인 것이다. 하나면 Asset
// Browser에서 이름을 짓게 하고, 여럿이면 바로 만든 뒤 보여 준다. browsing이 없으면 이름을 짓지
// 않고 만든다. 실패는 셸 알림으로 띄우고 나머지는 계속 만든다.
//
// 사용 예(클립의 문맥 메뉴):
//   CreateAnimationCompositionsFromClips(services, selected->assets, selected->browsing);
void CreateAnimationCompositionsFromClips(const SkeletonAssetCreateServices& services,
                                          Span<const AssetId> clips,
                                          ShellAssetBrowsing* browsing) noexcept;

// parent의 구성을 쓰는 파생 컴포지션을 만들어 저장한다(Docs/Design/AnimationComposition 14.5절).
// 스켈레톤은 부모의 것이다. 실패는 셸 알림으로도 띄운다. 오류: 열린 에셋 세션이 없음 NotReady,
// 부모에 스켈레톤이 없거나 부모도 파생 컴포지션임 InvalidArgument, CreateSkeletonAsset의 오류.
Result<AssetId> CreateChildAnimationComposition(const SkeletonAssetCreateServices& services,
                                                const AssetCreateArgs& args,
                                                AssetId parent) noexcept;

// 고른 컴포지션마다 자식을 하나씩 만든다. 이름은 부모의 이름에 "_Child"를 붙인 것이다. 나머지는
// CreateAnimationCompositionsFromClips와 같다.
void CreateChildAnimationCompositions(const SkeletonAssetCreateServices& services,
                                      Span<const AssetId> parents,
                                      ShellAssetBrowsing* browsing) noexcept;

// 컴포지션 asset이 파생 컴포지션인지 색인으로 본다. 패키지를 열지 않는다. 색인에 없으면 거짓이다.
bool IsIndexedChildComposition(const SkeletonAssetCreateServices& services, AssetId asset) noexcept;

} // namespace rocks::editor
