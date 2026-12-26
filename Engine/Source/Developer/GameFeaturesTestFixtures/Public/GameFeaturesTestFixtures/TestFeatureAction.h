#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureAction.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks::game_feature_fixture {

// 데이터 검사와 bundle과 상태 기계를 시험하는 action이다. problem이 비지 않으면 검사가 그 문장으로
// 실패한다. 실행 객체의 hook은 TestFeatureProbe가 받는다.
ROCKS_CLASS()
class ROCKS_GAMEFEATURESTESTFIXTURES_API TestFeatureAction final : public GameFeatureAction {
    ROCKS_GENERATED_BODY()

public:
    explicit TestFeatureAction(Allocator& allocator) noexcept
        : label(allocator), problem(allocator), clientAsset(allocator) {
    }

    Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept override;
    Result<void> Validate(ObjectRegistry& registry, StringBuilderBase& out) const noexcept override;

    // TestFeatureProbe가 받는 이름이다.
    ROCKS_PROPERTY(Edit) String label;
    // 참이면 CreateRun이 성공이라면서 아무것도 만들지 않는다.
    ROCKS_PROPERTY(Edit) bool createNothing = false;
    ROCKS_PROPERTY(Edit) String problem;
    // 참이면 검사가 이유 없이 실패한다.
    ROCKS_PROPERTY(Edit) bool failSilently = false;
    ROCKS_PROPERTY(Edit, AssetBundles = "Client") SoftObjectRef<Asset> clientAsset;
};

} // namespace rocks::game_feature_fixture
