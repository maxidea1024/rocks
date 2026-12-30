#pragma once

#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <GameFeatures/GameFeatureAction.generated.h>
#include <GameFeatures/GameFeatureData.generated.h>
#include <GameFeatures/GameFeatureData.h>
#include <GameFeaturesTestFixtures/TestEditorFeatureAction.generated.h>
#include <GameFeaturesTestFixtures/TestEditorFeatureAction.h>
#include <GameFeaturesTestFixtures/TestFeatureAction.generated.h>
#include <GameFeaturesTestFixtures/TestFeatureAction.h>

// 기능 데이터 시험의 공용 장면이다(Docs/Design/ModularGameplay 6.9절).
namespace rocks::game_feature_test {

inline constexpr uint64 FeaturePackageId = 0x4746;

// 빈 GameFeatureData 하나를 대표로 갖는 편집 패키지다. 시험이 action을 넣는다.
struct FeatureScene {
    // 정의는 GameFeatureTestScene.cpp에 있다(fixture 모듈 생성 헤더를 거기서만 include한다).
    FeatureScene() noexcept;

    GameFeatureData* Data() noexcept {
        return asset_test::Pointer<GameFeatureData>(*env.source, data);
    }

    // actions 끝에 action을 넣는다(null이면 빈 칸이다).
    bool Append(ObjectHandle action) noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<GameFeatureData>(
            registry, data, [&](GameFeatureData& value) noexcept {
                return static_cast<bool>(registry.InsertReferenceAt(
                    registry.OwnerAccess(), data, value.actions, value.actions.Size(), action));
            });
    }

    // 이름 name의 TestFeatureAction을 만들어 actions 끝에 넣는다. 실패하면 nullptr다.
    game_feature_fixture::TestFeatureAction* AddAction(StringView name) noexcept {
        using Action = game_feature_fixture::TestFeatureAction;
        const ObjectHandle action =
            asset_test::Make<Action>(*env.source, TypeIdOf<Action>(), data, name);
        return !action.IsNull() && Append(action) ? asset_test::Pointer<Action>(*env.source, action)
                                                  : nullptr;
    }

    asset_test::AssetEnv env;
    RootRef<Package> package;
    ObjectHandle data{};
    bool ready = false;
};

} // namespace rocks::game_feature_test
