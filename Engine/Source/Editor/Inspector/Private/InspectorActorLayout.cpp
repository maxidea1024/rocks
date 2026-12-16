#include "InspectorActorLayout.h"

#include "InspectorFieldLookup.h"
#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <World/Actor.generated.h>
#include <World/WorldSettings.generated.h>

namespace rocks::editor {

namespace {

// Actor Transform 범주다(UE FActorDetails "TransformCommon" 범주의 표시 이름 "Transform"). 리플렉션
// 필드가 없는 레이아웃 범주라 표시 이름 Loc을 준다(Docs/Design/Localization 6.2절 LZ5a3d — UE
// LOCTEXT("TransformCommonCategory", "Transform")).
constexpr StringView ActorTransformCategory = "Transform";
constexpr TextLiteral ActorTransformCategoryText = Loc("Inspector.Category.Transform", "Transform");
// Actor의 루트 구성 요소 필드와 SceneComponent 상대 Transform 필드 도구 이름이다.
constexpr StringView ActorRootComponentField = "rootComponent";
constexpr StringView ActorRelativeTransformField = "relativeTransform";

// 행 이름은 UE FComponentTransformDetails와 같다(Location·Rotation·Scale 순서).
constexpr InspectorSectionRow ActorTransformRows[] = {
    {.member = "translation", .name = Loc("Inspector.Transform.Location", "Location")},
    {.member = "rotation", .name = Loc("Inspector.Transform.Rotation", "Rotation")},
    {.member = "scale", .name = Loc("Inspector.Transform.Scale", "Scale"), .keepsRatio = true},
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
            layout.EditCategory(ActorTransformCategory, InspectorCategoryPriority::Transform,
                                ActorTransformCategoryText);
        !edited) {
        return edited;
    }

    return layout.AddObjectSection(InspectorObjectSection{.category = ActorTransformCategory,
                                                          .objects = roots.View(),
                                                          .field = ActorRelativeTransformField,
                                                          .rows = ActorTransformRows});
}

// WorldSettings가 숨기는 Actor 필드다(UE FWorldSettingsDetails — Actor Hidden In Game).
constexpr StringView WorldSettingsHiddenField = "hidden";
// GameDirector로 좁히는 Director Override 필드다(World는 Gameplay를 몰라 ClassRef<Actor>다).
constexpr StringView WorldSettingsDirectorField = "directorOverride";

// WorldSettings 배치다(Docs/Design/RocksStrata 41.3절 1·41.6절 2 — UE
// FWorldSettingsDetails::CustomizeDetails의 HideProperty(AActor::GetHiddenPropertyName())).
// Rendering 범주는 WorldSettings 필드가 쓰므로 범주가 아니라 필드 하나를 숨긴다. Director
// Override 후보는 GameDirector와 파생이다(UE DefaultGameMode는 TSubclassOf<AGameModeBase>라
// 고르기가 바로 거른다). 그 필드가 기준 타입에 없으면 NotFound, ClassReference가 아니면
// TypeMismatch다(배치 Warning — 이름·형 바뀜을 조용히 넘기지 않는다).
Result<void> LayoutWorldSettings(InspectorLayoutBuilder& layout) noexcept {
    if (auto hidden = layout.HideField(WorldSettingsHiddenField); !hidden) {
        return hidden;
    }

    const TypeSchema& schema = layout.BaseType().Schema();
    const usize director = FindFieldByToolName(schema, WorldSettingsDirectorField);
    if (director == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (schema.fields[director].value.kind != ValueKind::ClassReference) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return layout.RestrictFieldClass(WorldSettingsDirectorField, GeneratedType<GameDirector>::Id());
}

} // namespace

Result<void> RegisterDefaultClassLayouts(InspectorClassLayouts& layouts) noexcept {
    if (auto actor = layouts.Register(GeneratedType<Actor>::Id(), InspectorDefaultLayoutsOwner,
                                      &LayoutActorTransform);
        !actor) {
        return actor;
    }

    return layouts.Register(GeneratedType<WorldSettings>::Id(), InspectorDefaultLayoutsOwner,
                            &LayoutWorldSettings);
}

} // namespace rocks::editor
