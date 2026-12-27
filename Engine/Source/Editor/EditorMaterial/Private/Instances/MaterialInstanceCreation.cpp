#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceCreation.h"

#include "MaterialInstanceAssets.h"
#include "MaterialInstanceRows.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialFunctionBase.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr StringView InstanceNameSuffix = "_Inst";

const TypeSchema& InstanceSchema(bool isFunction) noexcept {
    return isFunction ? GeneratedType<MaterialFunctionInstance>::Schema()
                      : GeneratedType<MaterialInstance>::Schema();
}

Result<Guid> FindInstanceField(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return Result<Guid>::Success(field.id);
        }
    }

    return Result<Guid>::Failure(ErrorCode::NotFound);
}

// source의 파라미터 override 배열을 target에 옮긴다. 둘의 타입은 같다.
Result<void> CopyParameterOverrides(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle source, ObjectHandle target,
                                    bool isFunction) noexcept {
    const TypeSchema& schema = InstanceSchema(isFunction);
    SystemAllocator scratch;
    Array<Guid> fields(scratch);
    Array<UniquePtr<DetachedValue>> values(scratch);
    Array<Guid> referenceFields(scratch);
    Array<UniquePtr<UndoReferenceValue>> references(scratch);
    for (const material::MaterialParameterType type : MaterialParameterOverrideTypes()) {
        if (isFunction && type == material::MaterialParameterType::DynamicBool) {
            // 함수 인스턴스에는 이 배열이 없다.
            continue;
        }

        const Result<Guid> field = FindInstanceField(schema, MaterialParameterOverrideField(type));
        if (!field) {
            return Result<void>::Failure(field.Error());
        }

        auto value = UniquePtr<DetachedValue>::TryMake(scratch, registry.ObjectAllocator());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        Result<void> captured =
            CaptureUndoValue(registry, access, source, field.Value(), *value.Value());
        if (captured) {
            captured = fields.TryPushBack(field.Value());
            if (captured) {
                captured = values.TryPushBack(Move(value.Value()));
            }
        } else if (captured.Error() == ErrorCode::Unsupported) {
            // 텍스처를 담은 배열이다.
            auto reference =
                UniquePtr<UndoReferenceValue>::TryMake(scratch, registry.ObjectAllocator());
            if (!reference) {
                return Result<void>::Failure(reference.Error());
            }

            captured =
                CaptureUndoReferences(registry, access, source, field.Value(), *reference.Value());
            if (captured) {
                captured = referenceFields.TryPushBack(field.Value());
            }

            if (captured) {
                captured = references.TryPushBack(Move(reference.Value()));
            }
        }

        if (!captured) {
            return captured;
        }
    }

    Array<DetachedValue*> valueBoxes(scratch);
    for (const UniquePtr<DetachedValue>& value : values) {
        if (auto added = valueBoxes.TryPushBack(value.Get()); !added) {
            return added;
        }
    }

    Array<UndoReferenceValue*> referenceBoxes(scratch);
    for (const UniquePtr<UndoReferenceValue>& reference : references) {
        if (auto added = referenceBoxes.TryPushBack(reference.Get()); !added) {
            return added;
        }
    }

    return AssignDetachedValues(
        registry, access,
        {.object = target,
         .fields = fields.View(),
         .values = Span<DetachedValue* const>(valueBoxes.Data(), valueBoxes.Size()),
         .referenceFields = referenceFields.View(),
         .references =
             Span<UndoReferenceValue* const>(referenceBoxes.Data(), referenceBoxes.Size())});
}

// made(Instance)의 부모를 parent로 둔다.
template <class Instance>
Result<void> SetInstanceParent(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle made, ObjectHandle parent) noexcept {
    auto lease = registry.ResolveForWrite<Instance>(access, made);
    auto instance = lease ? lease.Value().Get() : Result<Instance*>::Failure(lease.Error());
    return instance ? registry.SetReference(access, made, instance.Value()->parent, parent)
                    : Result<void>::Failure(instance.Error());
}

// 새 인스턴스를 채울 것이다. 만드는 중에 다른 패키지를 열지 않게 모두 미리 연다.
struct InstanceContent {
    explicit InstanceContent(Allocator& allocator) noexcept : assets(allocator) {
    }

    ObjectHandle parent{};
    ObjectHandle parametersFrom{};
    Span<const MaterialParameterAssignment> parameters{};
    // parameters와 같은 순서의 연 에셋이다.
    Array<ObjectHandle> assets;
    bool isFunction = false;
};

Result<void> FillNewInstance(const AssetCreateInitArgs& args,
                             const InstanceContent& content) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    Result<void> filled = Result<void>::Success();
    if (!content.parent.IsNull()) {
        filled = content.isFunction
                     ? SetInstanceParent<MaterialFunctionInstance>(registry, access, args.object,
                                                                   content.parent)
                     : SetInstanceParent<MaterialInstance>(registry, access, args.object,
                                                           content.parent);
    }

    if (filled && !content.parametersFrom.IsNull()) {
        filled = CopyParameterOverrides(registry, access, content.parametersFrom, args.object,
                                        content.isFunction);
    }

    for (usize index = 0; filled && index < content.parameters.Size(); ++index) {
        const MaterialParameterAssignment& item = content.parameters[index];
        if (auto set = SetMaterialParameterOverride(registry, access, args.object, item.parameter,
                                                    item.value, content.assets[index]);
            !set) {
            filled = Result<void>::Failure(set.Error());
        }
    }

    return filled;
}

// 만들 인스턴스가 함수 인스턴스인가다.
Result<bool> MakesFunctionInstance(EditorPackageSet& packages, ObjectHandle parent,
                                   TypeId type) noexcept {
    if (parent.IsNull()) {
        return Result<bool>::Success(type == ObjectTypeIdOf<MaterialFunctionInstance>());
    }

    const auto parentType = packages.Registry().AcquireType(packages.Access(), parent);
    if (!parentType) {
        return Result<bool>::Failure(parentType.Error());
    }

    const bool isFunction = parentType.Value().IsA(ObjectTypeIdOf<MaterialFunctionBase>());
    return isFunction || parentType.Value().IsA(ObjectTypeIdOf<MaterialBase>())
               ? Result<bool>::Success(isFunction)
               : Result<bool>::Failure(ErrorCode::TypeMismatch);
}

} // namespace

Result<void> SuggestMaterialInstancePath(EditorAssetSession& session, AssetId parent,
                                         String& folder, String& name) noexcept {
    auto entry = session.Service().Index().FindById(parent);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    Allocator& allocator = folder.GetAllocator();
    auto path = ParseLogicalPath(allocator, entry.Value()->path.View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    // 고쳐 저장할 수 없는 곳(엔진 콘텐츠)의 부모면 프로젝트 콘텐츠에 만든다.
    const bool isEditable =
        IsEditableContentMount(session.Layout(), session.Layout().MountOf(path.Value()));
    String wanted(allocator);
    Result<void> built = folder.TryAssign(isEditable ? path.Value().Directory() : GameMount);
    for (const StringView part :
         {folder.View(), StringView("/"), path.Value().Name(), InstanceNameSuffix}) {
        if (built) {
            built = wanted.TryAppend(part);
        }
    }

    if (!built) {
        return built;
    }

    String free(allocator);
    AssetOperationReport report(allocator);
    if (auto found = session.FindFreePath(wanted.View(), {}, free, report); !found) {
        return found;
    }

    auto chosen = ParseLogicalPath(allocator, free.View());
    return chosen ? name.TryAssign(chosen.Value().Name()) : Result<void>::Failure(chosen.Error());
}

Result<AssetId> CreateMaterialInstance(EditorAssetSession& session,
                                       const NewMaterialInstanceArgs& args,
                                       AssetOperationReport& report) noexcept {
    // 만드는 중에는 다른 패키지를 열지 않는다. 연 패키지는 열어 둔다(5.4절).
    const Result<ObjectHandle> parent = OpenMaterialAsset(session.Packages(), args.parent);
    if (!parent) {
        return Result<AssetId>::Failure(parent.Error());
    }

    const Result<ObjectHandle> source = OpenMaterialAsset(session.Packages(), args.parametersFrom);
    if (!source) {
        return Result<AssetId>::Failure(source.Error());
    }

    const Result<bool> isFunction =
        MakesFunctionInstance(session.Packages(), parent.Value(), args.type);
    if (!isFunction) {
        return Result<AssetId>::Failure(isFunction.Error());
    }

    InstanceContent content(report.path.GetAllocator());
    content.parent = parent.Value();
    content.parametersFrom = source.Value();
    content.parameters = args.parameters;
    content.isFunction = isFunction.Value();
    for (const MaterialParameterAssignment& item : args.parameters) {
        const Result<ObjectHandle> asset =
            OpenMaterialParameterAsset(session.Packages(), item.parameter.type, item.value);
        if (!asset) {
            return Result<AssetId>::Failure(asset.Error());
        }

        if (auto added = content.assets.TryPushBack(asset.Value()); !added) {
            return Result<AssetId>::Failure(added.Error());
        }
    }

    const auto init = AssetCreateInitializer::CreateLambda(
        [&content](const AssetCreateInitArgs& created) noexcept {
            const Result<void> filled = FillNewInstance(created, content);
            if (!filled && created.failure != nullptr) {
                *created.failure = AssetDiagnostic{};
                created.failure->error = filled.Error();
                created.failure->asset = created.asset;
            }

            return filled ? Result<void>::Success() : Result<void>::Failure(filled.Error());
        });
    const TypeId type = isFunction.Value() ? ObjectTypeIdOf<MaterialFunctionInstance>()
                                           : ObjectTypeIdOf<MaterialInstance>();
    if (auto created = session.CreateAsset(args.path, type, init, report); !created) {
        return Result<AssetId>::Failure(created.Error());
    }

    return Result<AssetId>::Success(report.id);
}

Result<AssetId> CopyMaterialInstance(EditorAssetSession& session, AssetId source, StringView path,
                                     AssetOperationReport& report) noexcept {
    auto entry = session.Service().Index().FindById(source);
    if (!entry) {
        return Result<AssetId>::Failure(entry.Error());
    }

    String free(report.path.GetAllocator());
    if (auto found = session.FindFreePath(path, {}, free, report); !found) {
        return Result<AssetId>::Failure(found.Error());
    }

    // 색인 항목은 복사하는 동안 바뀔 수 있어 경로를 따로 쥔다.
    String from(report.path.GetAllocator());
    if (auto kept = from.TryAssign(entry.Value()->path.View()); !kept) {
        return Result<AssetId>::Failure(kept.Error());
    }

    const AssetCopyRequest items[] = {{.source = from.View(), .target = free.View()}};
    if (auto copied = session.AdvancedCopy(items, report); !copied) {
        return Result<AssetId>::Failure(copied.Error());
    }

    return report.copied.Size() == 1 ? Result<AssetId>::Success(report.copied[0].id)
                                     : Result<AssetId>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
