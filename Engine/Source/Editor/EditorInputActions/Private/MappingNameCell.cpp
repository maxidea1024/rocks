#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorInputActionsLog.h"
#include "InputActionAssets.h"
#include "InputEditorCVars.h"
#include "InputFieldCells.h"
#include "InputMappingNames.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Object/ObjectRegistry.h>

// 매핑 이름의 글 칸이다(Docs/Design/InputActions 9.7절 — UE
// FEnhancedInputPlayerMappableNameValidator). 매핑 이름은 바꾼 키를 저장하는 키라서 겹치면 저장이
// 섞인다.
namespace rocks::editor {

namespace {

// 이 행의 매핑이 적힌 자리다. 경로에서 번호로 찾는 단계는 프로필과 바인딩뿐이다.
InputMappingPlace PlaceOf(ObjectHandle object, PropertyPath path) noexcept {
    uint32 indices[2]{};
    uint32 count = 0;
    for (const PathStep& step : path.steps) {
        if (step.selector == PathSelector::Index && count < 2) {
            indices[count++] = step.index;
        }
    }

    InputMappingPlace place{.object = object};
    if (count == 1) {
        place.binding = indices[0];
    } else if (count == 2) {
        place.list = InputMappingPlace::BaseList + 1 + indices[0];
        place.binding = indices[1];
    }

    return place;
}

// 컨텍스트의 매핑 이름과, 그 안에 담긴 액션(에셋이 아닌 것)의 이름을 모은다.
Result<void> AddContextNames(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle handle, const input::InputContext& context,
                             InputMappingNames& names) noexcept {
    if (auto added = names.TryAddContext(handle, context.data); !added) {
        return added;
    }

    for (const ObjectHandle held : context.actions.View()) {
        auto borrowed = registry.Resolve<input::InputAction>(access, held);
        auto action = borrowed ? borrowed.Value().Get()
                               : Result<input::InputAction*>::Failure(borrowed.Error());
        if (action && action.Value()->Id().IsNull()) {
            if (auto added = names.TryAddAction(held, action.Value()->settings); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 열린 패키지의 매핑 이름을 모두 모은다.
Result<void> CollectNames(EditorPackageSet& packages, InputMappingNames& names) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    for (usize index = 0; index < packages.Count(); ++index) {
        // 대표 객체가 없거나 다른 타입인 패키지는 이름이 없다.
        const auto object = registry.FindChild(access, packages.At(index).package, StringView());
        if (!object) {
            continue;
        }

        Result<void> added = Result<void>::Success();
        if (auto action = registry.Resolve<input::InputAction>(access, object.Value())) {
            if (auto value = action.Value().Get()) {
                added = names.TryAddAction(object.Value(), value.Value()->settings);
            }
        } else if (auto context = registry.Resolve<input::InputContext>(access, object.Value())) {
            if (auto value = context.Value().Get()) {
                added = AddContextNames(registry, access, object.Value(), *value.Value(), names);
            }
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<Text> CheckName(const FieldHandle& handle, StringView name) noexcept {
    using Checked = Result<Text>;
    SystemAllocator scratch;
    InputMappingNames names(scratch);
    Array<InputMappingPlace> places(scratch);
    EditorAssetSession* assets = handle.AssetContext().assets;
    const bool isOpen = assets != nullptr && assets->IsOpen();
    for (const ObjectHandle target : handle.Targets()) {
        if (auto added = places.TryPushBack(PlaceOf(target, handle.Path())); !added) {
            return Checked::Failure(added.Error());
        }
    }

    // 칠 때마다 다시 모은다. 그 사이 다른 창이 이름을 바꿀 수 있고, 열린 입력 에셋은 많지 않다.
    if (isOpen) {
        if (auto collected = CollectNames(assets->Packages(), names); !collected) {
            return Checked::Failure(collected.Error());
        }
    }

    const InputMappingNameVerdict verdict =
        names.Check(name, places.View(), ValidatesMappingNames());
    Text user;
    if (isOpen && !verdict.user.IsNull()) {
        const auto owner = OwnerAssetOf(assets->Packages(), verdict.user);
        user = owner ? AssetNameText(*assets, owner.Value()) : Text();
    }

    return Checked::Success(InputMappingNameProblemText(verdict.problem, user));
}

} // namespace

Result<InspectorValueCell> MakeMappingNameCell(const InspectorValueArgs& args) noexcept {
    return MakeCheckedTextCell(
        args, InspectorTextCheck::CreateLambda([handle = args.handle](StringView name) noexcept {
            auto checked = CheckName(handle, name);
            if (checked) {
                return Move(checked.Value());
            }

            // 검사하지 못했다고 이름을 막지는 않는다. 저장 때의 데이터 검증이 남아 있다.
            Log::Warning(LogEditorInputActions, "The mapping name could not be checked ({Error})",
                         ErrorCodeName(checked.Error()));
            return Text();
        }));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
