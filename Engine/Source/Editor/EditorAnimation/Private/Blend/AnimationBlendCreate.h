#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetCreationDesc.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorNotifications;
class ShellExtensions;

// 새 블렌드를 만들 셸 재료다. 셸이 끝날 때까지 산다.
struct AnimationBlendCreateServices {
    Allocator& allocator;
    const ShellExtensions& extensions;
    EditorNotifications& notifications;
};

// 새 블렌드의 이름을 지을 때 처음 보이는 이름이다. axisCount는 1이나 2다.
constexpr StringView NewAnimationBlendName(uint32 axisCount) noexcept {
    return axisCount == 1 ? StringView("NewAnimationBlend1D") : StringView("NewAnimationBlend");
}

// 스켈레톤을 고르는 창을 띄우고, 고르면 Asset Browser에서 이름을 짓게 한다. 이름을 확정하면
// CreateAnimationBlend가 만든다(Docs/Design/AnimationBlend 10.2절 — UE UBlendSpaceFactoryNew).
// 고르지 않으면 아무것도 생기지 않는다. 실패는 셸 알림으로 띄운다. axisCount는 1이나 2다.
//
// 사용 예:
//   .begin = AssetCreationStarter::CreateLambda([services](const AssetCreationStart& start)
//   noexcept {
//       BeginAnimationBlendCreate(services, start, 1);
//   })
void BeginAnimationBlendCreate(const AnimationBlendCreateServices& services,
                               const AssetCreationStart& start, uint32 axisCount) noexcept;

// skeleton을 쓰고 기본값 축이 axisCount개인 블렌드를 만들어 저장한다. 편집기는 열지 않는다. 실패는
// 셸 알림으로도 띄운다. 오류: 열린 에셋 세션이 없음 NotReady, 스켈레톤을 열지 못함(없으면
// NotFound), InitializeAnimationBlend와 CreateAsset의 오류.
Result<AssetId> CreateAnimationBlend(const AnimationBlendCreateServices& services,
                                     const AssetCreateArgs& args, AssetId skeleton,
                                     uint32 axisCount) noexcept;

} // namespace rocks::editor
