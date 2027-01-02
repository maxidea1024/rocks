#pragma once

#include "SkeletonAssetCreate.h"

#include <Core/Containers/Span.h>
#include <EditorBackend/AssetEditing/SiblingAssetPath.h>

namespace rocks::editor {

class EditorAssetSession;
class ShellAssetBrowsing;

// 고른 에셋 하나에서 새 에셋을 만드는 방법이다.
struct SourceAssetKind {
    TypeId type{};
    // 새 에셋의 이름을 짓는 규칙이다. 글은 모듈의 상수여야 한다.
    SiblingAssetName name{};
    // 만들지 못했다는 알림의 첫 줄이다.
    TextLiteral failed;
    // 하나를 만들어 저장한다. 실패는 이 함수가 알린다.
    Result<AssetId> (*create)(const SkeletonAssetCreateServices& services,
                              const AssetCreateArgs& args, AssetId source) noexcept = nullptr;
};

// sources마다 하나씩 만든다. 하나면 Asset Browser에서 이름을 짓게 하고, 여럿이면 바로 만든 뒤 보여
// 준다. browsing이 없으면 이름을 짓지 않고 만든다. 실패는 셸 알림으로 띄우고 나머지는 계속 만든다.
//
// 사용 예(메시의 문맥 메뉴):
//   CreateAssetsFromSources(services, kind, selected->assets, selected->browsing);
void CreateAssetsFromSources(const SkeletonAssetCreateServices& services,
                             const SourceAssetKind& kind, Span<const AssetId> sources,
                             ShellAssetBrowsing* browsing) noexcept;

// 열린 에셋 세션이다. 없으면 null이다.
EditorAssetSession* FindOpenAssetSession(const SkeletonAssetCreateServices& services) noexcept;

// type의 새 에셋을 만들어 저장한다. fill이 새 객체를 채운다. 실패는 로그와 셸 알림으로도 알린다.
// 오류: 열린 에셋 세션이 없음 NotReady, fill과 EditorAssetSession::CreateAsset의 오류.
Result<AssetId> CreateAnimationAsset(const SkeletonAssetCreateServices& services,
                                     const AssetCreateArgs& args, TypeId type, TextLiteral failed,
                                     AssetCreateInitializer&& fill) noexcept;

} // namespace rocks::editor
