#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/PlantProfile.h>

namespace rocks::plant {

// Plant Profile 노드의 설정이다(Docs/Design/Foliage 20.2절 — UE UPVPlantProfileLoaderSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantProfileNodeSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantProfileNodeSettings(Allocator& allocator) noexcept : profile(allocator) {
    }

    // other의 값을 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantProfileNodeSettings& other) noexcept {
        return profile.TryAssign(other.profile);
    }

    // 리플렉션 검증 hook이다. 오류: 잘못된 참조 InvalidArgument.
    static Result<void> Validate(const PlantProfileNodeSettings& settings) noexcept {
        return settings.profile.Validate();
    }

    ROCKS_PROPERTY(Edit, Category = "Plant Profile", Help = "Shape of the trunk in cross section.")
    SoftObjectRef<PlantProfile> profile;
};

} // namespace rocks::plant
