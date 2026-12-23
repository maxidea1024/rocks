#pragma once

#include "SmartObjectAssetTestSupport.h"
#include "SmartObjectParameterTestSupport.h"

#include <Base/InitializerList.h>

// 매개변수가 있는 정의 에셋의 시험 환경이다(Docs/Design/SmartObject 7.3·7.4절).
namespace rocks::smart_object_test {

inline constexpr uint64 Marker = 1;
inline constexpr int64 DefaultMarker = 5;
inline constexpr int64 GivenMarker = 6;

// Marker를 value로 바꾸는 값이다. types는 받을 컴포넌트의 World가 쓰는 형식 목록이다. 에셋 쪽
// 형식으로 만든 묶음은 World의 것이 될 수 없다.
inline SmartObjectDefinitionParameters MarkerChange(TypeRegistry& types, Allocator& allocator,
                                                    int64 value) noexcept {
    SmartObjectDefinitionParameters changes(allocator);
    PropertyBagPropertyDesc desc(allocator);
    desc.id = ParameterId(Marker);
    desc.valueType = PropertyBagPropertyType::Int32;
    if (!desc.name.TryAssign("Marker") ||
        !changes.values.AddProperties(types, allocator,
                                      Span<const PropertyBagPropertyDesc>(&desc, 1)) ||
        !changes.values.SetInt64("Marker", value) ||
        !changes.overrides.TryPushBack(ParameterId(Marker))) {
        platform::Fatal("Test parameters could not be made");
    }

    return changes;
}

// 기본값이 DefaultMarker인 매개변수 Marker를 기본 행동의 marker에 넣는 정의 에셋이다.
struct ParameterSeatScene : AssetSeatScene {
    bool PrepareDefinition() noexcept override {
        PropertyBag& parameters = definitions.Definition()->parameters;
        return AddParameter(definitions, parameters, Marker, "Marker",
                            PropertyBagPropertyType::Int32) &&
               parameters.SetInt64("Marker", DefaultMarker).IsOk() &&
               Bind(definitions, Marker, behavior, {{TypeIdOf<TestSlotBehavior>(), "marker"}});
    }

    // component의 Marker를 value로 바꾼다.
    ErrorCode Give(ObjectHandle component, int64 value) noexcept {
        const SmartObjectDefinitionParameters changes =
            MarkerChange(world.Current().Objects().Types(), world.allocator, value);
        ErrorCode error = ErrorCode::None;
        (void)On(component, [&](SmartObjectComponent& target) noexcept {
            const auto set = target.SetDefinitionParameters(changes);
            error = set ? ErrorCode::None : set.Error();
            return true;
        });
        return error;
    }

    int32 MarkerAt(ObjectHandle component) noexcept {
        const auto definition = DefinitionOf(component);
        return definition ? MarkerOf(definition->FindBehavior(0, TypeIdOf<TestSlotBehavior>())) : 0;
    }
};

} // namespace rocks::smart_object_test
