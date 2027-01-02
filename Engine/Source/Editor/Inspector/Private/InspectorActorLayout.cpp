#include "InspectorActorLayout.h"

#include "InspectorFieldLookup.h"
#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/ActorTypes.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/WorldSettings.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

namespace rocks::editor {

namespace {

// Actor Transform 범주다(UE FActorDetails "TransformCommon" 범주의 표시 이름 "Transform"). 리플렉션
// 필드가 없는 레이아웃 범주라 표시 이름 Loc을 준다(Docs/Design/Localization 6.2절 LZ5a3d — UE
// LOCTEXT("TransformCommonCategory", "Transform")).
constexpr StringView ActorTransformCategory = "Transform";
constexpr TextLiteral ActorTransformCategoryText = Loc("Inspector.Category.Transform", "Transform");
// Actor 속성 안에서 숨기는 SceneComponent 필드다(UE FSceneComponentDetails::MakeTransformDetails —
// Transform은 Actor 배치가 루트의 것만 보인다).
constexpr StringView SceneComponentAbsoluteFields[] = {"absoluteLocation", "absoluteRotation",
                                                       "absoluteScale"};
// Actor의 루트 구성 요소 필드와 SceneComponent 상대 Transform 필드 도구 이름이다.
constexpr StringView ActorRootComponentField = "rootComponent";
constexpr StringView ActorRelativeTransformField = "relativeTransform";

// 범주 하나의 자리다.
struct CategoryPlace {
    StringView category{};
    InspectorCategoryPriority priority = InspectorCategoryPriority::Default;
};

// Actor 범주는 다른 범주 뒤에 온다(UE FActorDetails::AddActorCategory).
constexpr CategoryPlace ActorCategoryPlaces[] = {{"Actor", InspectorCategoryPriority::Uncommon}};
// UE FLightComponentDetails와 같다(하늘광은 그 파생이 아니라 Actor에 등록한다 — UE도 "SkyLight").
// 빛은 Visible을 자주 바꾸므로 Rendering이 Light 바로 아래다.
constexpr CategoryPlace LightCategoryPlaces[] = {
    {"Light", InspectorCategoryPriority::TypeSpecific},
    {"Rendering", InspectorCategoryPriority::TypeSpecific}};
// UE FStaticMeshComponentDetails와 같다.
constexpr CategoryPlace StaticMeshCategoryPlaces[] = {
    {"Static Mesh", InspectorCategoryPriority::Important}};
// UE FSkinnedMeshComponentDetails와 같다.
constexpr CategoryPlace SkinnedMeshCategoryPlaces[] = {
    {"Mesh", InspectorCategoryPriority::Important},
    {"Physics", InspectorCategoryPriority::TypeSpecific}};
// UE FSkeletalMeshComponentDetails와 같다.
constexpr CategoryPlace SkeletalMeshCategoryPlaces[] = {
    {"Skeletal Mesh", InspectorCategoryPriority::TypeSpecific},
    {"Physics", InspectorCategoryPriority::TypeSpecific},
    {"Animation", InspectorCategoryPriority::Important}};

// 범주들의 우선순위만 정한다. 표시 이름은 필드가 가진 것을 그대로 쓴다.
Result<void> PlaceCategories(InspectorLayoutBuilder& layout,
                             Span<const CategoryPlace> places) noexcept {
    for (const CategoryPlace& place : places) {
        if (auto placed = layout.EditCategory(place.category, place.priority); !placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> LayoutLightComponent(InspectorLayoutBuilder& layout) noexcept {
    return PlaceCategories(layout, LightCategoryPlaces);
}

Result<void> LayoutStaticMeshComponent(InspectorLayoutBuilder& layout) noexcept {
    return PlaceCategories(layout, StaticMeshCategoryPlaces);
}

Result<void> LayoutSkinnedMeshComponent(InspectorLayoutBuilder& layout) noexcept {
    return PlaceCategories(layout, SkinnedMeshCategoryPlaces);
}

Result<void> LayoutSkeletalMeshComponent(InspectorLayoutBuilder& layout) noexcept {
    return PlaceCategories(layout, SkeletalMeshCategoryPlaces);
}

// 행 이름은 UE FComponentTransformDetails와 같다(Location·Rotation·Scale 순서).
constexpr InspectorSectionRow ActorTransformRows[] = {
    {.member = "translation", .name = Loc("Inspector.Transform.Location", "Location")},
    {.member = "rotation", .name = Loc("Inspector.Transform.Rotation", "Rotation")},
    {.member = "scale", .name = Loc("Inspector.Transform.Scale", "Scale"), .keepsRatio = true},
};

// objects(SceneComponent들)의 Location·Rotation·Scale·Mobility 행을 Transform 범주에 넣는다.
Result<void> AddTransformRows(InspectorLayoutBuilder& layout,
                              Span<const ObjectHandle> objects) noexcept {
    if (auto edited =
            layout.EditCategory(ActorTransformCategory, InspectorCategoryPriority::Transform,
                                ActorTransformCategoryText);
        !edited) {
        return edited;
    }

    if (auto added =
            layout.AddObjectSection(InspectorObjectSection{.category = ActorTransformCategory,
                                                           .objects = objects,
                                                           .field = ActorRelativeTransformField,
                                                           .rows = ActorTransformRows});
        !added) {
        return added;
    }

    // UE FMobilityCustomization의 행에는 되돌리기와 복사가 없다.
    InspectorCustomRow mobility;
    mobility.tag = SceneComponent::MobilityFieldName;
    mobility.field = SceneComponent::MobilityFieldName;
    mobility.objects = objects;
    mobility.hidesValueActions = true;
    return layout.AddCustomRow(ActorTransformCategory, Move(mobility));
}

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

    return AddTransformRows(layout, roots.View());
}

// 선언 컴포넌트의 필드를 Actor 속성에 넣는다(Docs/Design/RocksStrata 47.5절 CT2 — UE가 읽기 전용
// EditInline 컴포넌트 필드 안으로 들어가는 것). 대상 하나라도 필드가 비었으면 그 컴포넌트는
// 보이지 않는다. 실행 중에 더한 컴포넌트는 필드가 아니므로 나오지 않는다.
Result<void> LayoutActorComponents(InspectorLayoutBuilder& layout) noexcept {
    const TypeSchema& schema = layout.BaseType().Schema();
    if (schema.subobjects.IsEmpty() || layout.Targets().IsEmpty()) {
        return Result<void>::Success();
    }

    // 항목마다 대상 수만큼이다: parts[항목][대상].
    Array<Array<ObjectHandle>> parts(layout.GetAllocator());
    for (usize index = 0; index < schema.subobjects.Size(); ++index) {
        if (auto pushed = parts.TryPushBack(Array<ObjectHandle>(layout.GetAllocator())); !pushed) {
            return pushed;
        }
    }

    Array<DeclaredSubobjectValue> values(layout.GetAllocator());
    if (auto sized = values.TryResize(MaxClassSubobjects); !sized) {
        return sized;
    }

    for (const ObjectHandle actor : layout.Targets()) {
        auto read = layout.Registry().ReadDeclaredSubobjects(layout.Access(), actor, values.View());
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        for (usize index = 0; index < schema.subobjects.Size(); ++index) {
            for (usize value = 0; value < read.Value(); ++value) {
                if (values[value].id != schema.subobjects[index].id ||
                    values[value].object.IsNull()) {
                    continue;
                }

                if (auto pushed = parts[index].TryPushBack(values[value].object); !pushed) {
                    return pushed;
                }

                break;
            }
        }
    }

    for (usize index = 0; index < schema.subobjects.Size(); ++index) {
        if (parts[index].Size() != layout.Targets().Size()) {
            continue;
        }

        const usize field = layout.BaseType().FieldIndex(schema.subobjects[index].id);
        if (field == TypeLease::NoField) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const Span<const char> tool = EffectiveToolName(schema.fields[field]);
        if (auto added = layout.AddObjectFields(InspectorObjectFields{
                .field = StringView(tool.Data(), tool.Size()), .objects = parts[index].View()});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> LayoutActor(InspectorLayoutBuilder& layout) noexcept {
    if (auto transform = LayoutActorTransform(layout); !transform) {
        return transform;
    }

    if (auto placed = PlaceCategories(layout, ActorCategoryPlaces); !placed) {
        return placed;
    }

    // 폴더는 Outliner가 보이고 고친다(46.3절 — UE도 Details에 없다).
    if (auto hidden = layout.HideField(Actor::FolderIdFieldName); !hidden) {
        return hidden;
    }

    // 컴포넌트 몫이 실패해도 Transform 행은 남긴다(등록 함수 하나의 실패는 그 기록 전체를 버린다).
    const InspectorLayoutBuilder::Marker mark = layout.Mark();
    if (auto components = LayoutActorComponents(layout); !components) {
        layout.Rollback(mark);
        Log::Warning(LogInspector,
                     "The Inspector could not list the components of {Type} ({Error}); only the "
                     "actor rows are shown",
                     layout.BaseType().Name(), ErrorCodeName(components.Error()));
    }

    return Result<void>::Success();
}

// SceneComponent 배치다(UE FSceneComponentDetails): 직접 골랐으면 Actor와 같은 Transform 행이고,
// Actor 속성 안이면 Transform을 보이지 않는다(루트의 것을 Actor 배치가 보인다).
Result<void> LayoutSceneComponent(InspectorLayoutBuilder& layout) noexcept {
    if (auto hidden = layout.HideField(ActorRelativeTransformField); !hidden) {
        return hidden;
    }

    // Mobility는 Transform 범주의 행으로 보인다.
    if (auto hidden = layout.HideField(SceneComponent::MobilityFieldName); !hidden) {
        return hidden;
    }

    if (layout.Instance().IsEmpty()) {
        return AddTransformRows(layout, layout.Targets());
    }

    for (const StringView field : SceneComponentAbsoluteFields) {
        if (auto hidden = layout.HideField(field); !hidden) {
            return hidden;
        }
    }

    return Result<void>::Success();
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

// 컴포넌트 이름은 트리가 보이고 바꾼다(47.6.1절 8) — 속성에는 두지 않는다. 클래스가 선언한
// 컴포넌트의 이름은 어디에도 쓰지 않으므로 고칠 칸이 있으면 헷갈린다.
Result<void> LayoutComponent(InspectorLayoutBuilder& layout) noexcept {
    return layout.HideField(Component::LabelFieldName);
}

constexpr StringView ChildActorClassField = "childActorClass";

// 고치는 컴포넌트들을 가진 Actor의 타입이다. 이 클래스를 자식으로 고르면 자식이 또 자신을 만든다.
Result<void> OwnerTypesOf(const InspectorLayoutBuilder& layout, Array<TypeId>& out) noexcept {
    for (const ObjectHandle target : layout.Targets()) {
        auto owner = layout.Registry().GetOuter(layout.Access(), target);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (owner.Value().IsNull()) {
            continue;
        }

        auto lease = layout.Registry().AcquireType(layout.Access(), owner.Value());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto added = out.TryPushBack(lease.Value().Schema().id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 자식 클래스의 후보다(Docs/Design/EngineRuntime 47.8절 — UE OnlyPlaceable과 IsDataValid). 놓을 수
// 없는 클래스와 이 컴포넌트를 가진 클래스 자신을 뺀다.
Result<void> LayoutChildActorComponent(InspectorLayoutBuilder& layout) noexcept {
    if (FindFieldByToolName(layout.BaseType().Schema(), ChildActorClassField) ==
        TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto owners = SharedPtr<Array<TypeId>>::TryMake(layout.GetAllocator(), layout.GetAllocator());
    if (!owners) {
        return Result<void>::Failure(owners.Error());
    }

    if (auto found = OwnerTypesOf(layout, *owners.Value()); !found) {
        return found;
    }

    return layout.FilterFieldClasses(
        ChildActorClassField, Delegate<bool(const TypeLease&)>::CreateLambda(
                                  [types = Move(owners.Value())](const TypeLease& type) noexcept {
                                      for (const TypeId owner : *types) {
                                          if (owner == type.Schema().id) {
                                              return false;
                                          }
                                      }

                                      return IsPlaceableActorType(type);
                                  }));
}

} // namespace

Result<void> RegisterDefaultClassLayouts(InspectorClassLayouts& layouts) noexcept {
    struct DefaultLayout {
        TypeId type{};
        InspectorClassLayoutFunction function = nullptr;
    };

    const DefaultLayout defaults[] = {
        {GeneratedType<Actor>::Id(), &LayoutActor},
        {GeneratedType<Component>::Id(), &LayoutComponent},
        {GeneratedType<SceneComponent>::Id(), &LayoutSceneComponent},
        {GeneratedType<ChildActorComponent>::Id(), &LayoutChildActorComponent},
        {GeneratedType<LightComponent>::Id(), &LayoutLightComponent},
        {GeneratedType<SkyLight>::Id(), &LayoutLightComponent},
        {GeneratedType<StaticMeshComponent>::Id(), &LayoutStaticMeshComponent},
        {GeneratedType<SkinnedMeshComponent>::Id(), &LayoutSkinnedMeshComponent},
        {GeneratedType<SkeletalMeshComponent>::Id(), &LayoutSkeletalMeshComponent},
        {GeneratedType<WorldSettings>::Id(), &LayoutWorldSettings},
    };
    for (const DefaultLayout& entry : defaults) {
        if (auto added = layouts.Register(entry.type, InspectorDefaultLayoutsOwner, entry.function);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
