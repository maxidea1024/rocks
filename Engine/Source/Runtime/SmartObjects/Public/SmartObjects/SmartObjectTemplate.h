#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyBag.h>
#include <Object/TypeLease.h>
#include <SmartObjects/SmartObjectDefinitionIssue.h>
#include <SmartObjects/SmartObjectRuntimeBehavior.h>
#include <SmartObjects/SmartObjectSlotShape.h>
#include <SmartObjects/SmartObjectTagFilteringPolicy.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagQuery.h>
#include <WorldConditions/WorldConditionTemplate.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

struct SmartObjectDefinitionParameters;
struct SmartObjectSlotEntrance;
struct SmartObjectSlotUserCollision;

namespace tags {
class TagDictionary;
} // namespace tags

// 자리 수 상한이다. 자리 번호가 uint16이다(SmartObjectSlotHandle).
inline constexpr usize SmartObjectMaxSlots = 0xFFFF;

// 자리 하나를 감싸는 상자의 절반 크기(cm)다(UE DefaultSlotSize).
inline constexpr Vec3d SmartObjectSlotExtent{40.0, 40.0, 90.0};

// 정의의 불변 실행 사본이다(Docs/Design/SmartObject 3.5절). 같은 정의를 쓰는 객체들이 하나를
// 나눈다. 태그는 만들 때 준 사전의 번호로 바꿔 두므로 그 사전보다 오래 살지 못한다.
//
// 스레드: 불변이라 어느 스레드에서도 읽는다.
class ROCKS_SMARTOBJECTS_API SmartObjectTemplate {
public:
    // 행동 하나다. type은 정의 클래스(SmartObjectBehaviorDefinition 파생)다.
    struct Behavior {
        TypeLease type;
        UniquePtr<SmartObjectRuntimeBehavior> behavior;
    };

    // 같은 정의의 자리 slot으로 이어진다(SmartObjectSlotLink). tag가 비었거나 사전에 없으면 0이다.
    struct Link {
        tags::TagId tag;
        uint16 slot = 0;
    };

#if ROCKS_WITH_EDITOR_DATA
    // 레벨 에디터가 자리를 그리는 색과 모양과 크기(cm)다(8.2절).
    struct Mark {
        Color color;
        SmartObjectSlotShape shape = SmartObjectSlotShape::Circle;
        float size = 0.0f;
    };
#endif

    struct Slot {
        Slot(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
            : activityTags(dictionary, allocator), ownActivityTags(dictionary, allocator),
              runtimeTags(dictionary, allocator), userTagFilter(allocator), behaviors(allocator),
              definitionData(allocator), entrances(allocator), userCollisions(allocator),
              links(allocator) {
        }

        Guid id;
        // 객체 기준 위치와 방향이다.
        Transform local;
        // 정책으로 합친 활동 태그다.
        tags::TagIdSet activityTags;
        // 자리에만 적힌 활동 태그다(6.5절 FindSlotTask가 본다).
        tags::TagIdSet ownActivityTags;
        // 실행 태그의 시작값이다.
        tags::TagIdSet runtimeTags;
        // 자리의 질의다. 정책은 MatchesUser가 적용한다.
        tags::TagQuery userTagFilter;
        // 자리의 선택 조건이다. 조건이 없으면 비어 있다(늘 통과).
        SharedPtr<const WorldConditionTemplate> selectionConditions;
        Array<Behavior> behaviors;
        Array<InstancedStruct<>> definitionData;
        // definitionData 안의 값을 형식별로 적힌 순서대로 모은 것이다(5.1절). 사본과 같이 산다.
        Array<const SmartObjectSlotEntrance*> entrances;
        Array<const SmartObjectSlotUserCollision*> userCollisions;
        Array<Link> links;
        bool enabled = true;
#if ROCKS_WITH_EDITOR_DATA
        Mark mark;
#endif
    };

    SmartObjectTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : name_(allocator), slots_(allocator), defaultBehaviors_(allocator),
          definitionData_(allocator), activityTags_(dictionary, allocator),
          userTagFilter_(allocator) {
    }

    SmartObjectTemplate(const SmartObjectTemplate&) = delete;
    SmartObjectTemplate& operator=(const SmartObjectTemplate&) = delete;

    // 정의 에셋의 이름이다(로그). 이름이 없는 대표 에셋이면 에셋 id다.
    StringView Name() const noexcept {
        return name_.View();
    }

    Span<const Slot> Slots() const noexcept {
        return slots_.View();
    }

    // id인 자리의 번호다. 없으면 IndexNone이다.
    usize FindSlot(const Guid& id) const noexcept;

    // 객체가 object에 있을 때 자리 slot의 월드 위치와 방향이다. 비균일 scale이 만드는 shear는
    // 버린다(UE FTransform의 곱). slot은 범위 안이어야 한다(아니면 Fatal).
    Transform SlotTransform(usize slot, const Transform& object) const noexcept;

    // 자리 slot에서 type이거나 그 파생인 첫 행동이다. 자리에 없으면 정의의 기본 행동에서 찾는다(UE
    // GetBehaviorDefinition). 없으면 nullptr이다. slot은 범위 안이어야 한다(아니면 Fatal).
    const SmartObjectRuntimeBehavior* FindBehavior(usize slot, TypeId type) const noexcept;

    // 태그가 userTags인 사용자가 자리 slot을 쓸 수 있는지다(3.4절). slot은 범위 안이어야 한다.
    bool MatchesUser(usize slot, const tags::TagIdSet& userTags) const noexcept;

    // 객체의 활동 태그다(자리와 합치지 않은 값).
    const tags::TagIdSet& ActivityTags() const noexcept {
        return activityTags_;
    }

    // 객체 전체의 선택 조건이다. 조건이 없으면 비어 있다(늘 통과).
    const SharedPtr<const WorldConditionTemplate>& Preconditions() const noexcept {
        return preconditions_;
    }

    // 모든 조건 식이 같이 쓰는 문맥 layout이다. 조건이 하나도 없으면 비어 있다.
    const SharedPtr<const WorldConditionContextLayout>& ConditionLayout() const noexcept {
        return conditionLayout_;
    }

    // 객체 단위의 자유 값이다.
    Span<const InstancedStruct<>> DefinitionData() const noexcept {
        return definitionData_.View();
    }

    // 이 사본을 만들 때 쓴 매개변수 값이다. 매개변수가 없는 정의면 비었다(7.3절).
    const PropertyBag& Parameters() const noexcept {
        return parameters_;
    }

    // 객체 원점과 모든 자리를 담는 상자다(객체 기준).
    const Box<double>& LocalBounds() const noexcept {
        return localBounds_;
    }

private:
    friend class SmartObjectTemplateBuilder;

    String name_;
    Array<Slot> slots_;
    Array<Behavior> defaultBehaviors_;
    Array<InstancedStruct<>> definitionData_;
    tags::TagIdSet activityTags_;
    tags::TagQuery userTagFilter_;
    SharedPtr<const WorldConditionContextLayout> conditionLayout_;
    SharedPtr<const WorldConditionTemplate> preconditions_;
    PropertyBag parameters_;
    Box<double> localBounds_;
    SmartObjectTagFilteringPolicy userTagsFilteringPolicy_ =
        SmartObjectTagFilteringPolicy::Override;
};

// 정의의 잘못을 모두 out에 넣는다(3.6절). 비면 맞는 정의다. 매개변수 binding이 있으면 기본값을 넣은
// 결과를 본다. 조건과 행동을 만들 수 있는지는 BuildSmartObjectTemplate이 본다. 오류: 에셋을 읽지
// 못함, 할당 실패.
//
// 사용 예(편집기):
//   Array<SmartObjectDefinitionIssue> issues(allocator);
//   if (auto checked = ValidateSmartObjectDefinition(assets, access, handle, issues); !checked) {
//       return checked;
//   }
ROCKS_SMARTOBJECTS_API Result<void>
ValidateSmartObjectDefinition(ObjectRegistry& assets, const ObjectAccessContext& access,
                              ObjectHandle definition,
                              Array<SmartObjectDefinitionIssue>& out) noexcept;

// 정의의 매개변수 기본값에 changes의 바꿀 값만 얹는다(7.3절). 정의에 없거나 형식이 다른 것은
// Warning 뒤 기본값이다. 오류: 에셋을 읽지 못함, 할당 실패.
//
// 사용 예:
//   auto parameters = MergeSmartObjectParameters(assets, access, definition, changes, allocator);
//   if (!parameters) { return parameters.Error(); }
//   auto made = BuildSmartObjectTemplate(assets, access, definition, dictionary, allocator,
//                                        &parameters.Value());
ROCKS_SMARTOBJECTS_API Result<PropertyBag>
MergeSmartObjectParameters(ObjectRegistry& assets, const ObjectAccessContext& access,
                           ObjectHandle definition, const SmartObjectDefinitionParameters& changes,
                           Allocator& allocator) noexcept;

// 정의 에셋의 실행 사본을 만든다. 잘못은 모두 Error로 알린 뒤 InvalidArgument(자리가 너무 많으면
// CapacityExceeded)다. 조건이나 행동을 만들지 못하면 그 오류다. 사전에 없는 태그는 Warning 뒤 뺀다.
// dictionary는 사본보다 오래 살아야 한다. parameters는 정의의 매개변수 값이고, 없으면 기본값이다.
// 정의에 매개변수 binding이 있으면 만드는 동안 assets에 정의의 임시 사본이 있다. 정의는 바꾸지
// 않는다.
//
// 사용 예:
//   auto made = BuildSmartObjectTemplate(assets, access, definition, dictionary, allocator);
//   if (!made) { return made.Error(); }
ROCKS_SMARTOBJECTS_API Result<SharedPtr<const SmartObjectTemplate>>
BuildSmartObjectTemplate(ObjectRegistry& assets, const ObjectAccessContext& access,
                         ObjectHandle definition, const tags::TagDictionary& dictionary,
                         Allocator& allocator, const PropertyBag* parameters = nullptr) noexcept;

} // namespace rocks
