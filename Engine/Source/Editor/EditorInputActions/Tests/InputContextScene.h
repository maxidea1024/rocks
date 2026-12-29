#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/InputContextCreation.h"
#include "../Private/InputContextEditing.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputActionsModule.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Object/PropertyPath.h>

// 연 입력 컨텍스트를 고치는 시험의 장면이다(Docs/Design/InputActions 9.10절 IA6c4).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::input_context_test {

using namespace rocks::asset_test;
using namespace rocks::editor_session_test;
using editor::AssetOperationReport;
using editor::BaseInputMappings;

// 연 세션이다. 편집 기반은 열린 세션의 편집 집합을 받으므로 그보다 먼저 만든다.
struct OpenedSession {
    explicit OpenedSession(AssetEnv& target) noexcept
        : env(target), scene(target, "input-context-edit", "input-context-edit-engine") {
        opened = input::RegisterInputActionsTypes(env.modules).IsOk() &&
                 scene.Prepare(env, nullptr) && scene.Open(env);
    }

    AssetEnv& env;
    SessionScene scene;
    bool opened = false;
};

// Jump와 Fire의 빈 매핑 하나씩으로 시작하는 컨텍스트를 연 장면이다. Aim은 아직 쓰지 않는다.
struct EditingScene : OpenedSession {
    explicit EditingScene(AssetEnv& target) noexcept
        : OpenedSession(target), documents(target.allocator), edits(target.allocator, documents),
          editing(target.allocator, scene.session.Packages(), documents,
                  editor::TransactionLimits{}) {
        ready = Start();
    }

    template <class T>
    AssetId Create(StringView path) noexcept {
        AssetOperationReport report(env.allocator);
        return scene.session.CreateAsset(path, TypeIdOf<T>(), {}, report).IsOk() ? report.id
                                                                                 : AssetId{};
    }

    const input::InputContext* Context() noexcept {
        return Pointer<input::InputContext>(Packages().Registry(), target.context);
    }

    Span<const input::InputBinding> Bindings() noexcept {
        return Context()->data.bindings.View();
    }

    // 기본 매핑의 액션이 이 차례인지다.
    bool BindingsAre(std::initializer_list<Guid> expected) noexcept {
        const auto bindings = Bindings();
        usize index = 0;
        for (const Guid& id : expected) {
            if (index >= bindings.Size() || bindings[index].action != id) {
                return false;
            }

            ++index;
        }

        return index == bindings.Size();
    }

    // 붙잡은 액션이 이 차례인지다.
    bool ActionsAre(std::initializer_list<Guid> expected) noexcept {
        const auto& actions = Context()->actions;
        usize index = 0;
        for (const Guid& id : expected) {
            const auto* action =
                index < actions.Size()
                    ? Pointer<input::InputAction>(Packages().Registry(), actions[index])
                    : nullptr;
            if (action == nullptr || action->EffectiveId() != id) {
                return false;
            }

            ++index;
        }

        return index == actions.Size();
    }

    bool Undo() noexcept {
        editor::CommandHeader header;
        header.document = target.document->Id();
        return edits.Undo(header).IsSuccess();
    }

    bool Redo() noexcept {
        editor::CommandHeader header;
        header.document = target.document->Id();
        return edits.Redo(header).IsSuccess();
    }

    // document의 object에서 field 하나를 change로 고친다(다른 화면의 편집을 흉내 낸다).
    template <class T, class Change>
    bool EditObject(editor::EditDocument& document, ObjectHandle object, StringView field,
                    const Change& change) noexcept {
        ObjectRegistry& registry = Packages().Registry();
        const ObjectAccessContext access = Packages().Access();
        PropertyPathBuffer path;
        if (!ParsePropertyPath(registry, access, object, field, path)) {
            return false;
        }

        const Guid fields[] = {path.View().steps[0].fieldId};
        const auto apply = [&](ObjectHandle handle, uint32) noexcept -> Result<bool> {
            auto borrowed = registry.ResolveForWrite<T>(access, handle);
            auto value = borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
            if (!value) {
                return Result<bool>::Failure(value.Error());
            }

            const Result<void> changed = change(*value.Value());
            return changed ? Result<bool>::Success(true) : Result<bool>::Failure(changed.Error());
        };
        editor::CommandHeader header;
        header.document = document.Id();
        return edits
            .EditFields(header, Span<const ObjectHandle>(&object, 1), fields,
                        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                            [&apply](ObjectHandle handle, uint32 index) noexcept {
                                return apply(handle, index);
                            }),
                        "Edit")
            .IsSuccess();
    }

    EditorPackageSet& Packages() noexcept {
        return scene.session.Packages();
    }

    editor::EditDocuments documents;
    editor::EditCommands edits;
    editor::AssetEditing editing;
    editor::InputContextEditTarget target;
    Guid jump;
    Guid fire;
    Guid aim;
    bool ready = false;

private:
    bool Start() noexcept {
        if (!opened || !editing.Start()) {
            return false;
        }

        jump = Create<input::InputAction>("/Game/Jump").value;
        fire = Create<input::InputAction>("/Game/Fire").value;
        aim = Create<input::InputAction>("/Game/Aim").value;
        const AssetId chosen[] = {AssetId{jump}, AssetId{fire}};
        AssetOperationReport report(env.allocator);
        const auto made =
            editor::CreateInputContext(scene.session, "/Game/Context", chosen, report);
        if (!made) {
            return false;
        }

        auto package = Packages().Open(made.Value());
        auto document = editing.OpenDocument(made.Value());
        if (!package || !document) {
            return false;
        }

        auto object =
            Packages().Registry().FindChild(Packages().Access(), package.Value(), StringView());
        if (!object) {
            return false;
        }

        target = {&Packages(), document.Value(), &edits, object.Value()};
        return BindingsAre({jump, fire}) && ActionsAre({jump, fire});
    }
};

} // namespace rocks::input_context_test

#endif // ROCKS_WITH_EDITOR_DATA
