#include "ShellTryout.h"

#include "ShellLevels.h"
#include "ShellPreviewText.h"

#include <Config/CVarAccess.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Localization/TextContext.h>
#include <PlatformWindow/Window.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 셸 Tryout이 게임 World를 에디터 패널에 보이고 고치게 하는 부분이다(Docs/Design/RocksStrata/
// 54-TryoutWorldViews.ko.md 54.3절).
namespace rocks::editor {

Result<void> ShellTryout::Enter() noexcept {
    if (gateDepth_ != 0) {
        ++gateDepth_;
        return Result<void>::Success();
    }

    if (ticking_ || inSession_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 끝내기를 요청한 뒤에도 World가 살아 있는 동안은 받는다(열려 있던 끌기를 닫는다).
    if (!CanStop()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 게임 코드(PostEditChange)는 RunInSession과 같은 언어와 설정에서 돈다.
    auto text =
        UniquePtr<TextContextProviderScope>::TryMake(allocator_, TryoutTextProvider(preview_));
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    if (config::ConfigContext* context = TryoutSettings(); context != nullptr) {
        auto lane = UniquePtr<cvar::ContextLaneBinding>::TryMake(allocator_, *context);
        if (!lane) {
            return Result<void>::Failure(lane.Error());
        }

        gateLane_ = Move(lane.Value());
    }

    gateText_ = Move(text.Value());
    gateDepth_ = 1;
    inSession_ = true;
    return Result<void>::Success();
}

void ShellTryout::Leave() noexcept {
    if (--gateDepth_ != 0) {
        return;
    }

    gateLane_.Reset();
    gateText_.Reset();
    inSession_ = false;
}

void ShellTryout::FollowWorld() noexcept {
    World* world = nullptr;
    if (CanStop() && session_->Client() != nullptr) {
        (void)session_->Client()->WithInstance(
            [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
        // 게임이 직접 파괴한 World는 다 끝날 때까지 CurrentWorld에 남을 수 있다.
        if (world != nullptr && session_->GetEngine()->IsWorldEnding(*world)) {
            world = nullptr;
        }
    }

    worldSource_.Follow(world);
}

bool ShellTryout::CanPossessEject() const noexcept {
    return CanStop() && !IsScriptStopped() && screen_ &&
           (screen_->IsEjected() || screen_->CanEject());
}

void ShellTryout::RequestPossessEject() noexcept {
    if (CanPossessEject()) {
        possessEjectRequested_ = true;
        platform::WakeMessageWait();
    }
}

void ShellTryout::TogglePossession() noexcept {
    // 게임 프레임이 세션을 끝냈거나 화면이 자리를 잃었을 수 있다.
    if (!CanPossessEject()) {
        return;
    }

    if (screen_->IsEjected()) {
        StartSpectator();
        screen_->Possess();
    } else if (auto ejected = screen_->Eject(); !ejected) {
        Log::Warning(LogEditorFramework, "The Tryout player could not be ejected ({Error})",
                     ErrorCodeName(ejected.Error()));
        return;
    }

    Log::Info(LogEditorFramework, "Tryout session {Id}: the player was {Change}", session_->Id(),
              screen_->IsEjected() ? StringView("ejected") : StringView("possessed"));
    SelectForPossession();
}

void ShellTryout::StartEjected() noexcept {
    if (!CanStop() || !screen_) {
        return;
    }

    if (auto ejected = screen_->StartEjected(); !ejected) {
        Log::Warning(LogEditorFramework,
                     "Simulate needs a level viewport ({Error}); the player joins the game instead",
                     ErrorCodeName(ejected.Error()));
        StartSpectator();
        return;
    }

    SelectForPossession();
}

void ShellTryout::StartSpectator() noexcept {
    const TryoutViewPoint at = screen_->EjectedViewPoint().ValueOr(TryoutViewPoint{});
    Result<bool> joined = Result<bool>::Success(false);
    const auto run =
        RunInSession(Delegate<void(Engine&)>::CreateLambda([this, &at, &joined](Engine&) noexcept {
            if (GameInstanceClient* const client = session_->Client(); client != nullptr) {
                joined = client->WithInstance([&at](GameInstance& instance) noexcept {
                    return instance.JoinSpectator(instance.LocalPlayerAt(0), at.location,
                                                  at.rotation);
                });
            }
        }));
    if (!run || !joined) {
        Log::Warning(LogEditorFramework,
                     "The spectating Tryout player could not join the game ({Error})",
                     ErrorCodeName(run ? joined.Error() : run.Error()));
    } else if (joined.Value()) {
        Log::Info(LogEditorFramework, "Tryout session {Id}: the spectating player joined the game",
                  session_->Id());
    }
}

void ShellTryout::SelectForPossession() noexcept {
    WorldDocument* const document = worldSource_.Document();
    World* const game = worldSource_.GetWorld();
    if (document == nullptr || game == nullptr) {
        return;
    }

    Array<ObjectHandle> actors(allocator_);
    Result<void> selected = Result<void>::Success();
    if (screen_->IsEjected()) {
        selected = CollectCounterparts(*game, actors);
    }

    if (selected) {
        const auto applied = document->Selection().Apply({SelectionMode::Replace, actors.View()});
        selected = applied ? Result<void>::Success() : Result<void>::Failure(applied.Error());
    }

    if (!selected) {
        Log::Warning(LogEditorFramework,
                     "The Tryout selection could not follow the editor selection ({Error})",
                     ErrorCodeName(selected.Error()));
    }
}

Result<void> ShellTryout::CollectCounterparts(World& game, Array<ObjectHandle>& out) noexcept {
    EditorLevelSession& level = levels_.Session();
    World* const edit = level.GetWorld();
    const WorldDocument* const document = level.Document();
    if (edit == nullptr || document == nullptr) {
        return Result<void>::Success();
    }

    LevelSelectionView selection(allocator_);
    if (auto read = selection.Read(*edit, document->Selection().Elements()); !read) {
        return read;
    }

    for (const ObjectHandle actor : selection.Actors()) {
        // 게임이 숨긴 Actor는 고르지 않는다(UE ToggleBetweenPIEandSIE).
        const ObjectHandle counterpart = game.FindActorByEntityId(edit->GetEntityId(actor));
        auto borrowed = game.Resolve<Actor>(counterpart);
        if (!borrowed) {
            continue;
        }

        auto object = borrowed.Value().Get();
        if (!object || object.Value()->IsHidden()) {
            continue;
        }

        if (auto pushed = out.TryPushBack(counterpart); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
