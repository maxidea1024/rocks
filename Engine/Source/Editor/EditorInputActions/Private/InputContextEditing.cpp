#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputContextEditing.h"

#include "ContextActionPlan.h"
#include "EditorInputActionsLog.h"
#include "InputActionAssets.h"
#include "InputCurveSlots.h"
#include "InputMappingClipboard.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <CurveAssets/CurveAssetConstants.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputBinding.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <InputActions/InputProfileBindings.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

namespace {

constexpr StringView DataField = "data";
constexpr StringView ActionsField = "actions";
constexpr StringView CurvesField = "curveAssets";

// 데이터와 커브 목록을 고치고 바뀌었는지 돌려준다. ObjectHandle은 그 컨텍스트다.
using ContextChange = Delegate<Result<bool>(ObjectHandle, input::InputContext&)>;

// 바인딩이 가리킬 수 있는 연 액션 하나다.
struct OpenedAction {
    Guid id;
    ObjectHandle object;
};

Array<input::InputBinding>* FindMappings(input::InputContextData& data, uint32 list) noexcept {
    if (list == BaseInputMappings) {
        return &data.bindings;
    }

    return list < data.profileOverrides.Size() ? &data.profileOverrides[list].bindings : nullptr;
}

bool HasMapping(Span<const input::InputBinding> mappings, const Guid& action) noexcept {
    for (const input::InputBinding& binding : mappings) {
        if (binding.action == action) {
            return true;
        }
    }

    return false;
}

bool HasOpened(Span<const OpenedAction> actions, const Guid& id) noexcept {
    for (const OpenedAction& action : actions) {
        if (action.id == id) {
            return true;
        }
    }

    return false;
}

// actions의 원소를 읽는다. 읽지 못하는 원소는 id가 0이라 아무 바인딩도 가리키지 않는다.
Result<void> ReadActions(ObjectRegistry& registry, const ObjectAccessContext& access,
                         const input::InputContext& context,
                         Array<ContextActionEntry>& entries) noexcept {
    for (usize index = 0; index < context.actions.Size(); ++index) {
        ContextActionEntry entry;
        entry.object = context.actions[index];
        auto borrowed = registry.Resolve<input::InputAction>(access, entry.object);
        if (borrowed) {
            if (auto action = borrowed.Value().Get()) {
                entry.id = action.Value()->EffectiveId();
                entry.embedded = action.Value()->Id().IsNull();
            }
        }

        if (auto added = entries.TryPushBack(entry); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 바인딩이 가리키지만 actions에 없는 액션을 미리 연다. 편집 안에서는 다른 패키지를 열지 않는다. 열
// 수 없는 id(목록에서 이미 빠진 하위 객체 액션 등)는 건너뛴다. 모으기 검증이 그 바인딩을 알린다.
Result<void> OpenBoundActions(const InputContextEditTarget& target,
                              Array<OpenedAction>& opened) noexcept {
    ObjectRegistry& registry = target.packages->Registry();
    const ObjectAccessContext access = target.packages->Access();
    SystemAllocator scratch;
    Array<Guid> missing(scratch);
    {
        auto borrowed = registry.Resolve<input::InputContext>(access, target.context);
        auto context = borrowed ? borrowed.Value().Get()
                                : Result<input::InputContext*>::Failure(borrowed.Error());
        if (!context) {
            return Result<void>::Failure(context.Error());
        }

        Array<ContextActionEntry> entries(scratch);
        ContextActionPlan plan(scratch);
        auto planned = ReadActions(registry, access, *context.Value(), entries);
        if (planned) {
            planned = plan.TryBuild(context.Value()->data, entries.View());
        }

        if (planned) {
            planned = missing.TryAppend(plan.Missing());
        }

        if (!planned) {
            return planned;
        }
    }

    for (const Guid& id : missing) {
        if (HasOpened(opened.View(), id)) {
            continue;
        }

        const Result<ObjectHandle> action = OpenInputAction(*target.packages, AssetId{id});
        if (!action) {
            continue;
        }

        if (auto added = opened.TryPushBack({id, action.Value()}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// context의 actions를 바인딩에 맞춘다.
Result<void> SyncContextActions(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle handle, input::InputContext& context,
                                Span<const OpenedAction> opened) noexcept {
    SystemAllocator scratch;
    Array<ContextActionEntry> entries(scratch);
    ContextActionPlan plan(scratch);
    auto synced = ReadActions(registry, access, context, entries);
    if (synced) {
        synced = plan.TryBuild(context.data, entries.View());
    }

    // 뒤에서부터 빼면 앞의 번호가 그대로다.
    usize kept = plan.Kept().Size();
    for (usize index = entries.Size(); synced && index > 0; --index) {
        if (kept > 0 && plan.Kept()[kept - 1] == index - 1) {
            --kept;
        } else {
            synced = registry.RemoveReferenceAt(access, handle, context.actions, index - 1);
        }
    }

    for (const Guid& id : plan.Missing()) {
        for (const OpenedAction& action : opened) {
            if (synced && action.id == id) {
                synced = registry.AddReference(access, handle, context.actions, action.object);
                break;
            }
        }
    }

    return synced;
}

Result<Guid> FieldOf(const InputContextEditTarget& target, StringView name) noexcept {
    PropertyPathBuffer path;
    auto parsed = ParsePropertyPath(target.packages->Registry(), target.packages->Access(),
                                    target.context, name, path);
    return parsed ? Result<Guid>::Success(path.View().steps[0].fieldId)
                  : Result<Guid>::Failure(parsed.Error());
}

Result<void> ApplyChange(const InputContextEditTarget& target, StringView title,
                         Array<OpenedAction>& opened, const ContextChange& change) noexcept {
    if (target.packages == nullptr || target.document == nullptr || target.commands == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = OpenBoundActions(target, opened); !ready) {
        return ready;
    }

    const Result<Guid> data = FieldOf(target, DataField);
    const Result<Guid> actions = FieldOf(target, ActionsField);
    const Result<Guid> curves = FieldOf(target, CurvesField);
    if (!data || !actions || !curves) {
        return Result<void>::Failure(!data      ? data.Error()
                                     : !actions ? actions.Error()
                                                : curves.Error());
    }

    ObjectRegistry& registry = target.packages->Registry();
    const ObjectAccessContext access = target.packages->Access();
    const auto apply = [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
        auto borrowed = registry.ResolveForWrite<input::InputContext>(access, object);
        auto context = borrowed ? borrowed.Value().Get()
                                : Result<input::InputContext*>::Failure(borrowed.Error());
        if (!context) {
            return Result<bool>::Failure(context.Error());
        }

        Result<bool> changed = change.Execute(object, *context.Value());
        if (!changed || !changed.Value()) {
            return changed;
        }

        auto synced = SyncContextActions(registry, access, object, *context.Value(), opened.View());
        return synced ? Result<bool>::Success(true) : Result<bool>::Failure(synced.Error());
    };
    const Guid fields[] = {data.Value(), actions.Value(), curves.Value()};
    CommandHeader header;
    header.document = target.document->Id();
    const CommandResult result = target.commands->EditFields(
        header, Span<const ObjectHandle>(&target.context, 1), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&apply](ObjectHandle object, uint32 index) noexcept { return apply(object, index); }),
        title);
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorInputActions,
                 "'{Title}' could not change the input context: {Status} ({Issue}, {Error})", title,
                 CommandStatusName(result.status), CommandIssueName(result.issue),
                 ErrorCodeName(result.error));
    // 까닭 코드가 없는 거절(읽기 전용 등)도 실패다.
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

// 목록 하나를 고치는 change를 데이터를 고치는 변경으로 바꾼다. change는 실행될 때까지 산다.
template <class Change>
ContextChange OnMappings(uint32 list, const Change& change) noexcept {
    return ContextChange::CreateLambda(
        [list, &change](ObjectHandle, input::InputContext& context) noexcept -> Result<bool> {
            Array<input::InputBinding>* mappings = FindMappings(context.data, list);
            return mappings != nullptr ? change(*mappings)
                                       : Result<bool>::Failure(ErrorCode::InvalidArgument);
        });
}

template <class Change>
Result<void> EditMappings(const InputContextEditTarget& target, uint32 list, StringView title,
                          const Change& change) noexcept {
    SystemAllocator scratch;
    Array<OpenedAction> opened(scratch);
    return ApplyChange(target, title, opened, OnMappings(list, change));
}

template <class Change>
Result<void> EditProfiles(const InputContextEditTarget& target, StringView title,
                          const Change& change) noexcept {
    SystemAllocator scratch;
    Array<OpenedAction> opened(scratch);
    return ApplyChange(
        target, title, opened,
        ContextChange::CreateLambda([&change](ObjectHandle, input::InputContext& context) noexcept {
            return change(context.data.profileOverrides);
        }));
}

// 붙여 넣을 매핑의 액션을 미리 연다. 열 수 없는 것은 묶음 머리가 알리므로 건너뛴다.
Result<void> OpenPastedActions(EditorPackageSet& packages, Span<const input::InputBinding> bindings,
                               Array<OpenedAction>& opened) noexcept {
    for (const input::InputBinding& binding : bindings) {
        const AssetId id{binding.action};
        if (id.IsNull() || HasOpened(opened.View(), binding.action)) {
            continue;
        }

        const Result<ObjectHandle> action = OpenInputAction(packages, id);
        if (action) {
            if (auto added = opened.TryPushBack({binding.action, action.Value()}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 매핑이 쓰는 커브만 연다. 쓰지 않거나 열 수 없는 것은 null이다.
Result<void> OpenPastedCurves(EditorPackageSet& packages, const CopiedInputMappings& copied,
                              Array<ObjectHandle>& curves) noexcept {
    if (auto sized = curves.TryResize(copied.curves.Size()); !sized) {
        return sized;
    }

    SystemAllocator scratch;
    Array<uint32> used(scratch);
    if (auto collected = TryCollectCurveSlots(copied.bindings.View(), used); !collected) {
        return collected;
    }

    for (const uint32 slot : used) {
        if (slot >= curves.Size() || !curves[slot].IsNull() || copied.curves[slot].IsNull()) {
            continue;
        }

        const Result<ObjectHandle> curve =
            OpenAssetObject(packages, copied.curves[slot], ObjectTypeIdOf<FloatCurveAsset>());
        if (curve) {
            curves[slot] = curve.Value();
        } else {
            Log::Warning(LogEditorInputActions,
                         "The pasted input mapping loses its curve asset {Asset} ({Error})",
                         copied.curves[slot].value, ErrorCodeName(curve.Error()));
        }
    }

    return Result<void>::Success();
}

// curves의 커브를 컨텍스트의 목록에 넣고 그 번호를 slots에 적는다. null은 NoCurveAssetSlot이다.
Result<void> AddPastedCurves(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle object, input::InputContext& context,
                             Span<const ObjectHandle> curves, Array<uint32>& slots) noexcept {
    for (const ObjectHandle curve : curves) {
        uint32 slot = NoCurveAssetSlot;
        for (uint32 index = 0; !curve.IsNull() && index < context.curveAssets.Size(); ++index) {
            if (context.curveAssets[index] == curve) {
                slot = index;
                break;
            }
        }

        if (!curve.IsNull() && slot == NoCurveAssetSlot) {
            slot = static_cast<uint32>(context.curveAssets.Size());
            if (auto added = registry.AddReference(access, object, context.curveAssets, curve);
                !added) {
                return added;
            }
        }

        if (auto added = slots.TryPushBack(slot); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AddInputMapping(const InputContextEditTarget& target, uint32 list,
                             const Guid& action) noexcept {
    if (target.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SystemAllocator scratch;
    Array<OpenedAction> opened(scratch);
    ErrorCode openError = ErrorCode::None;
    if (!AssetId{action}.IsNull()) {
        const Result<ObjectHandle> object = OpenInputAction(*target.packages, AssetId{action});
        if (!object) {
            openError = object.Error();
        } else if (auto added = opened.TryPushBack({action, object.Value()}); !added) {
            return added;
        }
    }

    const auto change = [&](Array<input::InputBinding>& mappings) noexcept -> Result<bool> {
        // 열 수 없는 액션(지운 에셋, 하위 객체 액션)이라도 이미 있는 묶음에는 더한다.
        if (openError != ErrorCode::None && !HasMapping(mappings.View(), action)) {
            return Result<bool>::Failure(openError);
        }

        input::InputBinding binding(mappings.GetAllocator());
        binding.action = action;
        auto added = mappings.TryPushBack(Move(binding));
        return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
    };
    return ApplyChange(target, "Add Input Mapping", opened, OnMappings(list, change));
}

Result<void> ClearInputMappings(const InputContextEditTarget& target, uint32 list) noexcept {
    return EditMappings(target, list, "Clear Input Mappings",
                        [](Array<input::InputBinding>& mappings) noexcept -> Result<bool> {
                            const bool changed = !mappings.IsEmpty();
                            mappings.Clear();
                            return Result<bool>::Success(changed);
                        });
}

Result<void> CopyInputMappings(const InputContextEditTarget& target, uint32 list,
                               StringBuilderBase& out) noexcept {
    if (target.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = target.packages->Registry();
    const ObjectAccessContext access = target.packages->Access();
    auto borrowed = registry.Resolve<input::InputContext>(access, target.context);
    auto context =
        borrowed ? borrowed.Value().Get() : Result<input::InputContext*>::Failure(borrowed.Error());
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    const Array<input::InputBinding>* mappings = FindMappings(context.Value()->data, list);
    if (mappings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SystemAllocator scratch;
    Array<AssetId> curves(scratch);
    for (const ObjectHandle curve : context.Value()->curveAssets.View()) {
        const Result<AssetId> asset = OwnerAssetOf(*target.packages, curve);
        if (auto added = curves.TryPushBack(asset ? asset.Value() : AssetId{}); !added) {
            return added;
        }
    }

    return WriteInputMappings(registry, access, mappings->View(), curves.View(), out);
}

Result<void> PasteInputMappings(const InputContextEditTarget& target, uint32 list,
                                StringView text) noexcept {
    if (target.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = target.packages->Registry();
    const ObjectAccessContext access = target.packages->Access();
    SystemAllocator scratch;
    CopiedInputMappings copied(scratch, registry.ObjectAllocator());
    Array<OpenedAction> opened(scratch);
    Array<ObjectHandle> curves(scratch);
    auto ready = ReadInputMappings(registry, access, text, copied);
    if (ready) {
        ready = OpenPastedActions(*target.packages, copied.bindings.View(), opened);
    }

    if (ready) {
        ready = OpenPastedCurves(*target.packages, copied, curves);
    }

    if (!ready) {
        return ready;
    }

    const auto change = [&](ObjectHandle object,
                            input::InputContext& context) noexcept -> Result<bool> {
        Array<input::InputBinding>* mappings = FindMappings(context.data, list);
        if (mappings == nullptr) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        Array<uint32> slots(scratch);
        auto added = AddPastedCurves(registry, access, object, context, curves.View(), slots);
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }

        ReplaceCurveSlots(copied.bindings.View(), slots.View());
        *mappings = Move(copied.bindings);
        return Result<bool>::Success(true);
    };
    return ApplyChange(target, "Paste Input Mappings", opened,
                       ContextChange::CreateLambda(
                           [&change](ObjectHandle object, input::InputContext& context) noexcept {
                               return change(object, context);
                           }));
}

Result<void> RemoveInputMapping(const InputContextEditTarget& target, uint32 list,
                                uint32 index) noexcept {
    return EditMappings(target, list, "Remove Input Mapping",
                        [index](Array<input::InputBinding>& mappings) noexcept -> Result<bool> {
                            if (index >= mappings.Size()) {
                                return Result<bool>::Failure(ErrorCode::InvalidArgument);
                            }

                            auto removed = mappings.TryRemoveAt(index);
                            return removed ? Result<bool>::Success(true)
                                           : Result<bool>::Failure(removed.Error());
                        });
}

Result<void> SetInputMappingKey(const InputContextEditTarget& target, uint32 list, uint32 index,
                                StringView key) noexcept {
    return EditMappings(
        target, list, "Change Input Key",
        [index, key](Array<input::InputBinding>& mappings) noexcept -> Result<bool> {
            if (index >= mappings.Size()) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            String& stored = mappings[index].key;
            if (stored.View() == key) {
                return Result<bool>::Success(false);
            }

            auto assigned = stored.TryAssign(key);
            return assigned ? Result<bool>::Success(true) : Result<bool>::Failure(assigned.Error());
        });
}

Result<void> RemoveInputMappingGroup(const InputContextEditTarget& target, uint32 list,
                                     const Guid& action) noexcept {
    return EditMappings(target, list, "Remove Input Action Mappings",
                        [&action](Array<input::InputBinding>& mappings) noexcept -> Result<bool> {
                            bool changed = false;
                            for (usize index = mappings.Size(); index > 0; --index) {
                                if (mappings[index - 1].action != action) {
                                    continue;
                                }

                                if (auto removed = mappings.TryRemoveAt(index - 1); !removed) {
                                    return Result<bool>::Failure(removed.Error());
                                }

                                changed = true;
                            }

                            return Result<bool>::Success(changed);
                        });
}

Result<bool> SetInputMappingAction(const InputContextEditTarget& target, uint32 list,
                                   const Guid& from, AssetId chosen) noexcept {
    if (target.packages == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    SystemAllocator scratch;
    Array<OpenedAction> opened(scratch);
    if (!chosen.IsNull()) {
        const Result<ObjectHandle> action = OpenInputAction(*target.packages, chosen);
        if (!action) {
            return Result<bool>::Failure(action.Error());
        }

        if (auto added = opened.TryPushBack({chosen.value, action.Value()}); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    const Guid to = chosen.value;
    bool combined = false;
    const auto change = [&](Array<input::InputBinding>& mappings) noexcept -> Result<bool> {
        if (from == to) {
            return Result<bool>::Success(false);
        }

        bool changed = false;
        combined = HasMapping(mappings.View(), to);
        for (input::InputBinding& binding : mappings) {
            if (binding.action == from) {
                binding.action = to;
                changed = true;
            }
        }

        combined = combined && changed;
        return Result<bool>::Success(changed);
    };
    auto applied = ApplyChange(target, "Change Input Action", opened, OnMappings(list, change));
    return applied ? Result<bool>::Success(combined) : Result<bool>::Failure(applied.Error());
}

Result<void> MoveInputMapping(const InputContextEditTarget& target, uint32 list, uint32 from,
                              uint32 onto, InputDropSide side) noexcept {
    return EditMappings(target, list, "Move Input Mapping",
                        [=](Array<input::InputBinding>& mappings) noexcept {
                            return TryMoveInputBinding(mappings, from, onto, side);
                        });
}

Result<void> MoveInputMappingGroup(const InputContextEditTarget& target, uint32 list,
                                   const Guid& moved, const Guid& onto,
                                   InputDropSide side) noexcept {
    return EditMappings(target, list, "Move Input Action Mappings",
                        [&](Array<input::InputBinding>& mappings) noexcept {
                            return TryMoveInputBindingGroup(mappings, moved, onto, side);
                        });
}

Result<void> AddInputMappingProfile(const InputContextEditTarget& target) noexcept {
    return EditProfiles(
        target, "Add Mapping Profile Override",
        [](Array<input::InputProfileBindings>& profiles) noexcept -> Result<bool> {
            auto added = profiles.TryPushBack(input::InputProfileBindings(profiles.GetAllocator()));
            return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
        });
}

Result<void> RemoveInputMappingProfile(const InputContextEditTarget& target,
                                       uint32 profile) noexcept {
    return EditProfiles(
        target, "Remove Mapping Profile Override",
        [profile](Array<input::InputProfileBindings>& profiles) noexcept -> Result<bool> {
            if (profile >= profiles.Size()) {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            auto removed = profiles.TryRemoveAt(profile);
            return removed ? Result<bool>::Success(true) : Result<bool>::Failure(removed.Error());
        });
}

Result<void> ClearInputMappingProfiles(const InputContextEditTarget& target) noexcept {
    return EditProfiles(target, "Clear Mapping Profile Overrides",
                        [](Array<input::InputProfileBindings>& profiles) noexcept -> Result<bool> {
                            const bool changed = !profiles.IsEmpty();
                            profiles.Clear();
                            return Result<bool>::Success(changed);
                        });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
