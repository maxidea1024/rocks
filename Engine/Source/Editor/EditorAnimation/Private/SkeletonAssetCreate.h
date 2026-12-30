#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetCreationDesc.h>
#include <Localization/Loc.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditorNotifications;
class ShellExtensions;

// 스켈레톤을 쓰는 새 에셋을 만들 재료다. 참조는 셸이 끝날 때까지 산다. 열린 메뉴의 명령에 복사되어
// 등록보다 오래 남을 수 있다.
struct SkeletonAssetCreateServices {
    Allocator& allocator;
    const ShellExtensions& extensions;
    EditorNotifications& notifications;
    // 고르거나 이름을 짓는 동안 토큰을 둘 자리다. 등록이 쥐고, 놓으면 새 요청을 시작하지 않는다.
    WeakPtr<AssetBrowsingToken> pending{};
};

// 에셋 종류마다 다른 것이다.
struct SkeletonAssetKind {
    // 새 객체에 기본값과 skeleton을 적는다. skeleton은 연 스켈레톤 에셋이다.
    using Fill = Delegate<Result<void>(const AssetCreateInitArgs& args, ObjectHandle skeleton)>;

    TypeId type{};
    // 이름을 지을 때 처음 보이는 이름이다. 모듈의 상수여야 한다.
    StringView defaultName{};
    // 만들지 못했다는 알림의 첫 줄이다.
    TextLiteral failed;
    Fill fill{};
};

// 스켈레톤을 고르는 창을 띄우고, 고르면 Asset Browser에서 이름을 짓게 한다. 이름을 확정하면
// CreateSkeletonAsset이 만든다(Docs/Design/AnimationGraph 24.3절 — UE UBlendSpaceFactoryNew와
// UAnimBlueprintFactory). 고르지 않으면 아무것도 생기지 않는다. 실패는 셸 알림으로 띄운다.
//
// 사용 예:
//   .begin = AssetCreationStarter::CreateLambda([services](const AssetCreationStart& start)
//   noexcept {
//       BeginSkeletonAssetCreate(services, start, {.type = ObjectTypeIdOf<AnimationGraph>(),
//                                                  .defaultName = "NewAnimationGraph",
//                                                  .failed = CreateFailedText,
//                                                  .fill = ...});
//   })
void BeginSkeletonAssetCreate(const SkeletonAssetCreateServices& services,
                              const AssetCreationStart& start, SkeletonAssetKind&& kind) noexcept;

// skeleton을 쓰는 새 에셋을 만들어 저장한다. 편집기는 열지 않는다. 실패는 셸 알림으로도 띄운다.
// 오류: 열린 에셋 세션이 없음 NotReady, 스켈레톤을 열지 못함(없으면 NotFound), kind.fill과
// CreateAsset의 오류.
Result<AssetId> CreateSkeletonAsset(const SkeletonAssetCreateServices& services,
                                    const AssetCreateArgs& args, AssetId skeleton,
                                    const SkeletonAssetKind& kind) noexcept;

// 만들지 못했다고 알린다. reason이 비어 있으면 error의 이름을 보인다. 로그를 여는 링크가 붙는다.
void NotifySkeletonAssetCreateFailed(const SkeletonAssetCreateServices& services,
                                     TextLiteral failed, ErrorCode error, Text&& reason) noexcept;

} // namespace rocks::editor
