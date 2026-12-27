#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputContextCreation.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputBinding.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr StringView ContextNameSuffix = "Context";

// 매핑을 넣을 액션 하나다.
struct ContextAction {
    AssetId id{};
    ObjectHandle object{};
};

bool HasAction(Span<const ContextAction> actions, AssetId id) noexcept {
    for (const ContextAction& action : actions) {
        if (action.id == id) {
            return true;
        }
    }

    return false;
}

// id의 대표 에셋을 연다. 입력 액션이 아니면 TypeMismatch다.
Result<ObjectHandle> OpenInputAction(EditorPackageSet& packages, AssetId id) noexcept {
    using Opened = Result<ObjectHandle>;
    auto package = packages.Open(id);
    if (!package) {
        return Opened::Failure(package.Error());
    }

    ObjectRegistry& registry = packages.Registry();
    auto object = registry.FindChild(packages.Access(), package.Value(), StringView());
    if (!object) {
        return Opened::Failure(object.Error());
    }

    const auto type = registry.AcquireType(packages.Access(), object.Value());
    if (!type) {
        return Opened::Failure(type.Error());
    }

    return type.Value().IsA(ObjectTypeIdOf<input::InputAction>())
               ? Opened::Success(object.Value())
               : Opened::Failure(ErrorCode::TypeMismatch);
}

Result<void> FillContext(const AssetCreateInitArgs& args,
                         Span<const ContextAction> actions) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    auto lease = registry.ResolveForWrite<input::InputContext>(access, args.object);
    auto context =
        lease ? lease.Value().Get() : Result<input::InputContext*>::Failure(lease.Error());
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    input::InputContext& target = *context.Value();
    for (const ContextAction& action : actions) {
        input::InputBinding binding(target.data.bindings.GetAllocator());
        binding.action = action.id.value;
        if (auto added = target.data.bindings.TryPushBack(Move(binding)); !added) {
            return added;
        }

        if (auto added = registry.AddReference(access, args.object, target.actions, action.object);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> SuggestInputContextPath(EditorAssetSession& session, AssetId action, String& folder,
                                     String& name) noexcept {
    auto entry = session.Service().Index().FindById(action);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    Allocator& allocator = folder.GetAllocator();
    auto path = ParseLogicalPath(allocator, entry.Value()->path.View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    const bool isEditable =
        IsEditableContentMount(session.Layout(), session.Layout().MountOf(path.Value()));
    String wanted(allocator);
    Result<void> built = folder.TryAssign(isEditable ? path.Value().Directory() : GameMount);
    for (const StringView part :
         {folder.View(), StringView("/"), path.Value().Name(), ContextNameSuffix}) {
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

Result<AssetId> CreateInputContext(EditorAssetSession& session, StringView path,
                                   Span<const AssetId> actions,
                                   AssetOperationReport& report) noexcept {
    using Made = Result<AssetId>;
    if (actions.IsEmpty() || !session.IsOpen()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // 만드는 중에는 다른 패키지를 열지 않으므로 액션을 먼저 연다. 연 패키지는 열어 둔다.
    Array<ContextAction> opened(report.path.GetAllocator());
    for (const AssetId id : actions) {
        if (HasAction(opened.View(), id)) {
            continue;
        }

        const Result<ObjectHandle> object = OpenInputAction(session.Packages(), id);
        if (!object) {
            return Made::Failure(object.Error());
        }

        if (auto added = opened.TryPushBack({id, object.Value()}); !added) {
            return Made::Failure(added.Error());
        }
    }

    const auto init =
        AssetCreateInitializer::CreateLambda([&opened](const AssetCreateInitArgs& args) noexcept {
            const Result<void> filled = FillContext(args, opened.View());
            if (!filled && args.failure != nullptr) {
                *args.failure = AssetDiagnostic{};
                args.failure->error = filled.Error();
                args.failure->asset = args.asset;
            }

            return filled ? Result<void>::Success() : Result<void>::Failure(filled.Error());
        });
    if (auto created =
            session.CreateAsset(path, ObjectTypeIdOf<input::InputContext>(), init, report);
        !created) {
        return Made::Failure(created.Error());
    }

    return Made::Success(report.id);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
