#pragma once

#include "SmartObjectTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/PropertyBag.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBindingSegment.generated.h>
#include <PropertyBinding/PropertyBindingSegment.h>
#include <SmartObjects/SmartObjectDefinitionParameters.generated.h>
#include <SmartObjects/SmartObjectDefinitionParameters.h>
#include <SmartObjects/SmartObjectParameterBinding.generated.h>
#include <SmartObjects/SmartObjectParameterBinding.h>
#include <Tags/Tag.generated.h>
#include <Tags/Tag.h>

// 정의 매개변수 시험의 공용 함수다(Docs/Design/SmartObject 7.3절).
namespace rocks::smart_object_test {

// number번째 시험 매개변수의 id다.
constexpr Guid ParameterId(uint64 number) noexcept {
    constexpr uint64 High = 0x534d4f50; // "SMOP"
    return Guid{High, number};
}

// 경로 한 단계다: owner의 필드 name, 배열이면 그 index번째 원소. owner가 비면 매개변수 안의
// 단계이고 필드 id가 field다.
struct PathPart {
    TypeId owner{};
    StringView name;
    int32 index = PropertyBindingNoIndex;
    Guid field{};
};

// 형식 owner의 필드 name의 id다. 없으면 Fatal이다.
inline Guid FieldOf(DefinitionScene& scene, TypeId owner, StringView name) noexcept {
    auto type = scene.env.types.AcquireReferenceTarget(owner);
    if (!type) {
        type = scene.env.types.AcquireValueType(owner, TypeKind::Struct);
    }

    if (type) {
        for (const FieldSchema& field : type.Value().Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == name) {
                return field.id;
            }
        }
    }

    platform::Fatal("Test field is missing");
}

// bag에 id가 ParameterId(number)인 서술을 더한다. 값은 형식의 기본값이다.
inline bool AddParameter(DefinitionScene& scene, PropertyBag& bag, uint64 number, StringView name,
                         PropertyBagPropertyType type, TypeId valueType = {}) noexcept {
    PropertyBagPropertyDesc desc(scene.env.allocator);
    desc.id = ParameterId(number);
    desc.valueType = type;
    desc.valueTypeId = valueType;
    return desc.name.TryAssign(name).IsOk() &&
           bag.AddProperties(scene.env.types, scene.env.allocator,
                             Span<const PropertyBagPropertyDesc>(&desc, 1))
               .IsOk();
}

inline bool AppendPath(DefinitionScene& scene, std::initializer_list<PathPart> parts,
                       Array<PropertyBindingSegment>& out) noexcept {
    for (const PathPart& part : parts) {
        PropertyBindingSegment segment;
        segment.field = part.owner == TypeId{} ? part.field : FieldOf(scene, part.owner, part.name);
        segment.arrayIndex = part.index;
        if (!out.TryPushBack(segment)) {
            return false;
        }
    }

    return true;
}

// 매개변수 안의 경로 source를 target의 path에 넣는 binding을 더한다.
inline bool BindPath(DefinitionScene& scene, std::initializer_list<PathPart> source,
                     ObjectHandle target, std::initializer_list<PathPart> path) noexcept {
    return asset_test::WithBorrow<SmartObjectDefinition>(
        scene.registry, scene.definition, [&](SmartObjectDefinition& data) noexcept {
            auto index =
                scene.registry.AddElement(scene.access, scene.definition, data.parameterBindings);
            if (!index) {
                return false;
            }

            SmartObjectParameterBinding& binding = data.parameterBindings[index.Value()];
            return AppendPath(scene, source, binding.source) &&
                   AppendPath(scene, path, binding.path) &&
                   scene.registry
                       .SetElementReference(scene.access, scene.definition, data.parameterBindings,
                                            index.Value(), binding.target, target)
                       .IsOk();
        });
}

// number번째 매개변수를 통째로 target의 path에 넣는 binding을 더한다.
inline bool Bind(DefinitionScene& scene, uint64 number, ObjectHandle target,
                 std::initializer_list<PathPart> path) noexcept {
    return BindPath(scene, {PathPart{{}, {}, PropertyBindingNoIndex, ParameterId(number)}}, target,
                    path);
}

} // namespace rocks::smart_object_test
