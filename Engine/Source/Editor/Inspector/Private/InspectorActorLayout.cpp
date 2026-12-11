#include "InspectorActorLayout.h"

#include "InspectorFieldLookup.h"
#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <World/Actor.generated.h>

namespace rocks::editor {

namespace {

// Actor Transform 범주다(UE FActorDetails "TransformCommon" 범주의 표시 이름 "Transform").
constexpr StringView ActorTransformCategory = "Transform";
// Actor의 루트 구성 요소 필드와 SceneComponent 상대 Transform 필드 도구 이름이다.
constexpr StringView ActorRootComponentField = "rootComponent";
constexpr StringView ActorRelativeTransformField = "relativeTransform";

// 행 이름은 UE FComponentTransformDetails와 같다(Location·Rotation·Scale 순서).
constexpr InspectorSectionRow ActorTransformRows[] = {
    {.member = "translation", .name = {"Strata.Inspector", "Transform.Location", "Location"}},
    {.member = "rotation", .name = {"Strata.Inspector", "Transform.Rotation", "Rotation"}},
    {.member = "scale",
     .name = {"Strata.Inspector", "Transform.Scale", "Scale"},
     .keepsRatio = true},
};

Result<void> LayoutActorTransform(InspectorLayoutBuilder& layout) noexcept {
    const usize field = FindFieldByToolName(layout.BaseType().Schema(), ActorRootComponentField);
    if (field == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const PathStep step{.fieldId = layout.BaseType().Schema().fields[field].id};
    const PropertyPath path{Span<const PathStep>(&step, 1), {}};
    Array<ObjectHandle> roots(layout.GetAllocator());
    FieldValue value(layout.GetAllocator());
    for (const ObjectHandle actor : layout.Targets()) {
        if (auto read = PathRead(layout.Registry(), layout.Access(), actor, path, value); !read) {
            Log::Warning(LogInspector,
                         "The Inspector could not read the root component of an actor ({Error}); "
                         "the Transform rows are not shown",
                         ErrorCodeName(read.Error()));
            return Result<void>::Success();
        }

        // 루트 없는 Actor가 하나라도 있으면 Transform 묶음이 없다(UE와 같다).
        if (value.kind != ValueKind::ObjectReference || value.reference.IsNull()) {
            return Result<void>::Success();
        }

        if (auto pushed = roots.TryPushBack(value.reference); !pushed) {
            return pushed;
        }
    }

    if (auto edited =
            layout.EditCategory(ActorTransformCategory, InspectorCategoryPriority::Transform);
        !edited) {
        return edited;
    }

    return layout.AddObjectSection(InspectorObjectSection{.category = ActorTransformCategory,
                                                          .objects = roots.View(),
                                                          .field = ActorRelativeTransformField,
                                                          .rows = ActorTransformRows});
}

} // namespace

Result<void> RegisterDefaultClassLayouts(InspectorClassLayouts& layouts) noexcept {
    return layouts.Register(GeneratedType<Actor>::Id(), InspectorDefaultLayoutsOwner,
                            &LayoutActorTransform);
}

} // namespace rocks::editor
