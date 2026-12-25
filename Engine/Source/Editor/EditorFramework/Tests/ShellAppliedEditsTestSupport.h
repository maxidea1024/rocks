#pragma once

#include "ShellUnsavedEditsTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorFramework/Shell/ShellAppliedEdits.h>

// 적용해야 레벨에 보이는 편집 시험의 공용 장면이다: 저장한 에셋의 편집과 ShellAppliedEdits.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::shell_unsaved_edits_test {

using editor::AssetEditing;
using editor::EditDocuments;
using editor::ShellAppliedEdits;
using editor::TransactionScope;

struct AppliedScene {
    AppliedScene() noexcept : documents(rig.env.allocator) {
    }

    bool Prepare() noexcept {
        if (!rig.Prepare()) {
            return false;
        }

        auto made = UniquePtr<AssetEditing>::TryMake(rig.env.allocator, rig.env.allocator,
                                                     rig.Packages(), documents);
        if (!made || !made.Value()->Start()) {
            return false;
        }

        editing = Move(made.Value());
        auto shown = UniquePtr<ShellUnsavedEdits>::TryMake(
            rig.env.allocator, rig.env.allocator, rig.Packages(), platform::PhysicalFileSystem(),
            rig.SavedDirectory(), rig.host);
        if (!shown) {
            return false;
        }

        edits = Move(shown.Value());
        edits->Start();
        auto service = UniquePtr<ShellAppliedEdits>::TryMake(rig.env.allocator, rig.env.allocator,
                                                             *editing, *edits);
        if (!service) {
            return false;
        }

        applied = Move(service.Value());
        return true;
    }

    EditableAsset* Hero() noexcept {
        return Pointer<EditableAsset>(rig.Packages().Registry(),
                                      RepresentativeOf(rig.Packages(), HeroEditId));
    }

    bool SetLevel(int32 level) noexcept {
        TransactionScope scope(editing->History(), "Set Level");
        if (!editing->History().RecordObject(RepresentativeOf(rig.Packages(), HeroEditId))) {
            return false;
        }

        Hero()->level = level;
        return true;
    }

    void Tick() noexcept {
        applied->Tick();
        edits->Tick();
    }

    bool Dirty() noexcept {
        return rig.Packages().Find(FixedId(HeroEditId))->dirty;
    }

    EditsScene rig;
    EditDocuments documents;
    UniquePtr<AssetEditing> editing;
    UniquePtr<ShellUnsavedEdits> edits;
    UniquePtr<ShellAppliedEdits> applied;
};

} // namespace rocks::shell_unsaved_edits_test

#endif
