#pragma once

#include "../Private/MeshBatchCommands.h"
#include "../Private/MeshBatchPrompts.h"
#include "MeshBatchTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/PathPickerMode.h>
#include <EditorFramework/Shell/ShellContentSaving.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <TestSupport/Test.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 레벨 메시 묶기 메뉴의 동작을 셸 없이 부르는 장면이다(Docs/Design/RocksStrata 58.6절). 물음의 답을
// 미리 정해 둔다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::mesh_batch_test {

class ScriptedTryout final : public editor::ShellTryoutState {
public:
    bool IsTryoutInProgress() const noexcept override {
        return running;
    }

    bool running = false;
};

enum class SaveAnswer : uint8 {
    Save,
    DontSave,
    Cancel
};

class ScriptedSaving final : public editor::ShellContentSaving {
public:
    explicit ScriptedSaving(LevelScene& scene) noexcept : scene_(scene) {
    }

    bool HasDirtyUnder(Span<const StringView>) const noexcept override {
        return false;
    }

    bool SaveUnder(Span<const StringView>) noexcept override {
        return true;
    }

    bool SaveAssets(Span<const AssetId>) noexcept override {
        return true;
    }

    void ConfirmSaveDirty(Continuation&& next) noexcept override {
        ++asked;
        if (holds) {
            held = Move(next);
            return;
        }

        if (answer == SaveAnswer::Cancel) {
            return;
        }

        if (answer == SaveAnswer::Save) {
            CHECK(scene_.SaveSettled());
        }

        next.Execute();
    }

    SaveAnswer answer = SaveAnswer::Save;
    int32 asked = 0;
    // 답하지 않고 이어 할 일을 held에 둔다.
    bool holds = false;
    Continuation held;

private:
    LevelScene& scene_;
};

// 물은 처음 값을 적고, 정해 둔 경로로 답한다(빈 경로면 Cancel).
class ScriptedPrompts final : public editor::MeshBatchPrompts {
public:
    ScriptedPrompts(Allocator& allocator, ScriptedTryout& tryout) noexcept
        : folder(allocator), name(allocator), tryout_(tryout) {
    }

    Result<void> AskPath(const ui::Element&, const editor::ShellPathDialogArgs& args,
                         editor::PathDialogCallback&& done) noexcept override {
        ++asked;
        CHECK(args.mode == editor::PathPickerMode::AssetName);
        CHECK((folder.TryAssign(args.defaultFolder) && name.TryAssign(args.defaultName)));
        tryout_.running = startsTryout;
        if (holds) {
            held = Move(done);
            return Result<void>::Success();
        }

        if (!path.IsEmpty()) {
            done.Execute(path);
        }

        return Result<void>::Success();
    }

    StringView path{};
    // 물음이 열린 동안 Tryout이 시작된다.
    bool startsTryout = false;
    // 답하지 않고 답을 받을 함수를 held에 둔다.
    bool holds = false;
    editor::PathDialogCallback held;
    int32 asked = 0;
    String folder;
    String name;

private:
    ScriptedTryout& tryout_;
};

struct CommandScene {
    explicit CommandScene(AssetEnv& env) noexcept
        : jobs(env), saving(jobs.scene), prompts(env.allocator, tryout),
          kept(MakeCommands(env.allocator)), commands(*kept) {
        auto made = SharedPtr<ui::MenuAnchor>::TryMake(env.allocator, env.allocator);
        if (!jobs.ready || !made) {
            return;
        }

        owner = made.Value();
        services.assets = &jobs.Session();
        services.levels = jobs.scene.levels.Get();
        services.tryout = &tryout;
        services.saving = &saving;
        ready = true;
    }

    CommandScene(const CommandScene&) = delete;
    CommandScene& operator=(const CommandScene&) = delete;

    SharedPtr<editor::MeshBatchCommands> MakeCommands(Allocator& allocator) noexcept {
        auto made = SharedPtr<editor::MeshBatchCommands>::TryMake(
            allocator, allocator,
            editor::MeshBatchCommands::ServicesSource::CreateLambda(
                [this]() noexcept -> const editor::PanelServices* {
                    return hasShell ? &services : nullptr;
                }),
            notifications, prompts);
        return made ? Move(made.Value()) : SharedPtr<editor::MeshBatchCommands>();
    }

    // 경로 물음에 path로 답하며 Other 레벨을 묶는다.
    void Create(StringView path = BatchPath, uint64 level = OtherLevelId) noexcept {
        prompts.path = path;
        commands.CreateFrom(FixedId(level), WeakPtr<ui::Element>(owner));
    }

    // path의 에셋 id다(없으면 null).
    AssetId IdOf(StringView path) noexcept {
        const AssetIndexEntry* entry = jobs.scene.base.Entry(path);
        return entry == nullptr ? AssetId{} : entry->id;
    }

    // 저장된 path의 내용 지문이다(없으면 0). 색인의 contentHash는 물을 때만 계산하므로 쓰지 않는다.
    ContentHash ContentOf(StringView path) noexcept {
        const AssetIndexEntry* entry = jobs.scene.base.Entry(path);
        return entry == nullptr ? ContentHash{} : entry->fingerprint.digest;
    }

    // 열린 레벨에 원본이 Other인 묶음 Actor를 둔다.
    ObjectHandle PlaceBatchActor() noexcept {
        LevelScene& scene = jobs.scene;
        SpawnParams params;
        params.level = scene.levels->Level();
        const ObjectHandle actor =
            scene.levels->StructureCommands()
                .SpawnActor(scene.Header(), GeneratedType<LevelMeshBatchActor>::Id(), params)
                .created;
        const auto sourced = scene.levels->GetWorld()->With<LevelMeshBatchActor>(
            actor, [](LevelMeshBatchActor& value) noexcept {
                return value.sourceLevel.TryAssign(FixedId(OtherLevelId), StringView()).IsOk();
            });
        return sourced && sourced.Value() ? actor : ObjectHandle{};
    }

    // asset 패키지를 열고 저장하지 않은 편집이 있는 것으로 하거나 되돌린다.
    bool SetDirty(AssetId asset, bool dirty) noexcept {
        EditorPackageSet& packages = jobs.Packages();
        return packages.Open(asset).IsOk() && packages.SetDirty(asset, dirty).IsOk();
    }

    bool Select(Span<const ObjectHandle> actors) noexcept {
        return jobs.scene.levels->Commands()
            .Select(jobs.scene.Header(), {editor::SelectionMode::Replace, actors})
            .IsSuccess();
    }

    JobScene jobs;
    ScriptedTryout tryout;
    ScriptedSaving saving;
    ScriptedPrompts prompts;
    editor::EditorNotifications notifications;
    editor::PanelServices services;
    // 놓으면 commands를 쓰지 않는다.
    SharedPtr<editor::MeshBatchCommands> kept;
    editor::MeshBatchCommands& commands;
    SharedPtr<ui::MenuAnchor> owner;
    bool hasShell = true;
    bool ready = false;
};

} // namespace rocks::mesh_batch_test

#endif
