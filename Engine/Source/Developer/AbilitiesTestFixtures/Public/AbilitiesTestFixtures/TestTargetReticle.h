#pragma once

#include <Abilities/TargetReticle.h>
#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Primitives/BoxComponent.h>

namespace rocks::abilities_fixture {

// 모든 것을 막는 상자가 있는 가늠쇠다. 바뀐 횟수를 센다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestTargetReticle final : public TargetReticle {
    ROCKS_GENERATED_BODY()

public:
    explicit TestTargetReticle(Allocator& allocator) noexcept;
    ~TestTargetReticle() noexcept;

    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    Result<void> OnAwake() noexcept override;

    // OnAwake에서 본 자리다.
    ROCKS_NATIVE() Vec3d awakenedAt {};
    ROCKS_NATIVE() uint32 changes = 0;
    // 횟수를 센 뒤 부른다.
    ROCKS_NATIVE() Function<void()> hook;

protected:
    void OnAimChanged() noexcept override;

    ROCKS_PROPERTY(Subobject) ObjectRef<BoxComponent> box;
};

} // namespace rocks::abilities_fixture
