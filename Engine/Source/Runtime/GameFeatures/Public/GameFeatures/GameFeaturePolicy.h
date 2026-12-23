#pragma once

#include <Object/AssetId.h>
#include <Core/Containers/Array.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GameFeatures/GameFeatureState.h>

namespace rocks {

class StringBuilderBase;

// 게임이 정하는 기능 규칙이다(UE UGameFeaturesProjectPolicies — Docs/Design/ModularGameplay 6.6절).
// 게임 모듈이 HostServices에 하나 올린다. 올리지 않으면 모두 허락하고 기술자의 시작 상태를 쓴다.
//
// 사용 예(게임 모듈의 Startup — policy는 모듈 객체의 멤버다):
//   class ShopFeaturePolicy final : public GameFeaturePolicy {
//   public:
//       bool IsAllowed(StringView feature, StringBuilderBase& reason) noexcept override {
//           if (feature != "Racing" || HasSeasonPass()) { return true; }
//           (void)reason.TryAppend("the season pass is not owned");
//           return false;
//       }
//   };
//   Result<void> Startup(ModuleStartContext& context) noexcept override {
//       return context.Services().Register<GameFeaturePolicy>(policy_);
//   }
//
// 이 함수들 안에서는 기능의 상태를 바꿀 수 없다(SetTargetState가 Busy다).
//
// 스레드: 게임 스레드에서 부른다. 엔진보다 오래 살아야 한다.
class ROCKS_GAMEFEATURES_API GameFeaturePolicy {
public:
    GameFeaturePolicy() noexcept = default;
    virtual ~GameFeaturePolicy();
    GameFeaturePolicy(const GameFeaturePolicy&) = delete;
    GameFeaturePolicy& operator=(const GameFeaturePolicy&) = delete;

    // feature를 Installed보다 위로 올려도 되는지다. 의존 때문에 올라가는 기능도 묻는다. 거절하면
    // reason에 이유를 영어로 쓴다. 기본은 늘 된다.
    virtual bool IsAllowed(StringView feature, StringBuilderBase& reason) noexcept;

    // 게임이 시작할 때 갈 상태다. declared는 기술자의 값을 CVar game.features로 바꾼 것이다. 기본은
    // declared다.
    virtual GameFeatureState InitialState(StringView feature, GameFeatureState declared) noexcept;

    // 기능 데이터에 적힌 것 말고 Loaded로 갈 때 함께 메모리에 올릴 에셋을 out 뒤에 더한다. 오류는
    // 기능의 로드를 실패시킨다. 기본은 없다.
    virtual Result<void> ExtraPreloadAssets(StringView feature, Array<AssetId>& out) noexcept;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::GameFeaturePolicy, ROCKS_GAMEFEATURES_API)
