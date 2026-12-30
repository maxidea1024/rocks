#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/Component.h>
#include <WorldTestFixtures/InspectorFixture.h>

namespace rocks::world_fixture {

// Inspector 편집 조건·숨김·범위·단위 fixture다(Docs/Design/RocksStrata 29장 ST6c1 세부 10):
// 인라인 토글 둘(바로·뒤집힌 식), 토글 아닌 bool이 끄는 struct·값(자식 꺼짐), ShowIf, 편집 위치
// 둘, 숫자 범위·끌기 범위·Step·지수·단위(크기 맞춤·고정), 단위 있는 벡터.
ROCKS_CLASS()
class InspectorConditionProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorConditionProbeComponent(Allocator& allocator) noexcept
        : Component(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Conditions", InlineToggle) bool useLimit = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", EnableIf = "useLimit") int32 limit = 10;
    ROCKS_PROPERTY(Edit, Category = "Conditions", InlineToggle) bool useScale = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", EnableIf = "!useScale") float scale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Conditions") bool locked = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", EnableIf = "locked == false")
    InspectorProbeRange bounds;
    ROCKS_PROPERTY(Edit, Category = "Conditions", EnableIf = "locked == false") float weight = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Conditions") bool expert = false;
    ROCKS_PROPERTY(Edit, Category = "Conditions", ShowIf = "expert") int32 detail = 0;
    ROCKS_PROPERTY(Edit, Category = "Scope", EditScope = "Archetype") int32 archetypeOnly = 0;
    ROCKS_PROPERTY(Edit, Category = "Scope", EditScope = "Instance") int32 instanceOnly = 0;
    ROCKS_PROPERTY(Edit, Category = "Units", Min = 0, Max = 1000, SliderMin = 0, SliderMax = 100,
                   Step = 5, SliderExponent = 2, Units = "Centimeters")
    float distance = 50.0f;
    ROCKS_PROPERTY(Edit, Category = "Units", Units = "Seconds", FixedUnits) float duration = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Units", Units = "Centimeters") Vec3 offset;
};

} // namespace rocks::world_fixture
