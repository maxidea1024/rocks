#include <UiWorld/GameViewModelCollection.h>
#include <UiWidget/ViewModel/ViewModelCollection.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Engine/Engine.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::GameViewModelCollection)

namespace rocks {

namespace {

constexpr LogCategory LogGameViewModelCollection{"UiWorld.ViewModel"};

} // namespace

Result<void> GameViewModelCollection::Initialize(GameInstance& instance) noexcept {
    Engine& engine = instance.GetEngine();
    ObjectRegistry& objects = engine.Objects();
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = objects.NewObject<ui::ViewModelCollection>(
        access, GeneratedType<ui::ViewModelCollection>::Id());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    engine_ = &engine;
    collection_ = Move(made.Value());
    auto* viewports = engine.GetSubsystem<GameViewportUiSubsystem>();
    if (viewports == nullptr) {
        return Result<void>::Success();
    }

    if (!viewports->ViewModelCollection().IsNull()) {
        Log::Warning(LogGameViewModelCollection,
                     "Another game instance already gave the viewport a view model collection; "
                     "this one is not given to viewport widgets");
        return Result<void>::Success();
    }

    viewports->SetViewModelCollection(collection_.Handle());
    return Result<void>::Success();
}

void GameViewModelCollection::Deinitialize(GameInstance&) noexcept {
    if (engine_ != nullptr) {
        auto* viewports = engine_->GetSubsystem<GameViewportUiSubsystem>();
        if (viewports != nullptr && viewports->ViewModelCollection() == collection_.Handle()) {
            viewports->SetViewModelCollection({});
        }
    }

    collection_.Reset();
    engine_ = nullptr;
}

ObjectHandle GameViewModelCollection::Collection() const noexcept {
    return collection_.Handle();
}

} // namespace rocks
