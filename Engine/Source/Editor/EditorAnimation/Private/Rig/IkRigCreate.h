#pragma once

#include "../SourceAssetCreate.h"

namespace rocks::editor {

// 이름을 지을 때 처음 보이는 이름이다.
inline constexpr StringView NewIkRigName = "IK_NewIKRig";

// 빈 IkRig를 만들어 저장한다(Docs/Design/IkRig 6.12절 — UE UIKRigDefinitionFactory). 실패는 셸
// 알림으로도 띄운다. 오류: CreateAnimationAsset과 같다.
Result<AssetId> CreateIkRig(const SkeletonAssetCreateServices& services,
                            const AssetCreateArgs& args) noexcept;

// mesh를 미리 보기 메시로 적은 IkRig를 만들어 저장한다. 나머지는 CreateIkRig와 같다.
Result<AssetId> CreateIkRigFromMesh(const SkeletonAssetCreateServices& services,
                                    const AssetCreateArgs& args, AssetId mesh) noexcept;

// 고른 SkeletalMesh마다 하나씩 만든다. 이름은 메시 이름의 앞부분 "SK_"를 "IK_"로 바꾼 것이다.
// 흐름은 CreateAssetsFromSources와 같다.
void CreateIkRigsFromMeshes(const SkeletonAssetCreateServices& services, Span<const AssetId> meshes,
                            ShellAssetBrowsing* browsing) noexcept;

} // namespace rocks::editor
