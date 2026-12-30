#include "StateTreeTestSupport.h"

#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <CurveAssets/CurveAssetsModule.h>
#include <Curves/CurvesModule.h>
#include <StateTreeTestFixtures/StateTreeTestFixtures.module.generated.h>

// TreeScene의 생성자다. 모듈 타입 등록 함수(모듈 생성 헤더에 선언)를 부르므로 번역 단위에 둔다 —
// 손으로 쓴 헤더는 모듈 생성 헤더를 include하지 않는다(Docs/Design/ReflectionGeneratedSources.ko.md
// 8절).
namespace rocks::state_tree_test {

TreeScene::TreeScene(PackageKind kind) noexcept
    : registry(*env.source), access(registry.OwnerAccess()), packages(env.allocator),
      packageKind(kind) {
    registered =
        env.Ready() && generated::CoreTypeBindings::RegisterModuleTypes(env.modules).IsOk() &&
        RegisterCurvesTypes(env.modules).IsOk() && RegisterCurveAssetsTypes(env.modules).IsOk() &&
        RegisterStateTreeTypes(env.modules).IsOk() &&
        generated::StateTreeTestFixtures::RegisterModuleTypes(env.modules).IsOk();
}

} // namespace rocks::state_tree_test
