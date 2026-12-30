#pragma once

#include <Ai/Eqs/EnvQueryGenerator.h>
#include <Base/Guid.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectRequestFilter.h>

namespace rocks {

// context 둘레의 Smart Object 자리를 내는 EQS 생성기다(UE UEnvQueryGenerator_SmartObjects —
// Docs/Design/SmartObject 7.1절). item 형식은 EnvQueryItemTypeSmartObject다. 자리의 사용자는
// 질의의 owner이고, owner가 Controller면 그 Pawn이다.
//
// 사용 예:
//   generator.queryBoxExtent = Vec3d(1000.0, 1000.0, 200.0);
//   (void)generator.filter.behaviorClasses.TryPushBack(
//       ClassRef<SmartObjectBehaviorDefinition>(TypeIdOf<StateTreeInteractionBehavior>()));
ROCKS_CLASS(DisplayName = "Smart Objects")
class ROCKS_GAMEPLAYINTERACTIONS_API EnvQueryGeneratorSmartObjects final
    : public EnvQueryGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorSmartObjects(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 찾을 상자의 중심이다. 위치가 여럿이면 상자도 여럿이고, 겹친 자리는 하나로 낸다.
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Context the search box is centered on.")
    Guid originContext;
    // 찾는 자리가 갖출 것이다. 사용자 태그가 비면 사용자가 가진 태그를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "What the slots must offer.")
    SmartObjectRequestFilter filter;
    // 상자의 반 크기(cm)다. 축마다 0보다 큰 유한값이다.
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Half size of the search box in cm.")
    Vec3d queryBoxExtent;
    // filter의 우선순위로 지금 예약할 수 있는 자리만 낸다.
    ROCKS_PROPERTY(Edit, Category = "Generator",
                   Help = "Only slots that can be claimed now with the priority of the filter.")
    bool onlyClaimable = true;
};

} // namespace rocks
