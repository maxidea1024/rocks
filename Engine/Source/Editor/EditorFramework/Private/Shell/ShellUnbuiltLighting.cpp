#include "ShellUnbuiltLighting.h"

#include "ShellLightBake.h"
#include "ShellLightingPreferences.h"

#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/ShellTryoutState.h>

namespace rocks::editor {

ShellUnbuiltLighting::ShellUnbuiltLighting(Allocator& allocator, EditorLevelSession& levels,
                                           const ShellTryoutState& tryout,
                                           const ShellLightBake& bake,
                                           const ShellLightingPreferences& preferences) noexcept
    : levels_(levels), tryout_(tryout), bake_(bake), preferences_(preferences),
      changed_(allocator) {
}

void ShellUnbuiltLighting::Update(IgnisValidityProvider* provider) noexcept {
    isCounting_ = false;
    if (generation_ != levels_.Generation()) {
        generation_ = levels_.Generation();
        counter_.Clear();
    }

    World* world = levels_.GetWorld();
    if (provider == nullptr || world == nullptr) {
        counter_.Clear();
        return;
    }

    const uint64 revision = levels_.Document()->Revision();
    if (revision_ != revision || finishedBakes_ != bake_.FinishedCount()) {
        revision_ = revision;
        finishedBakes_ = bake_.FinishedCount();
        counter_.Request();
    }

    counter_.Update(*world, *provider);
    isCounting_ = counter_.IsCounting();
}

void ShellUnbuiltLighting::Tick() noexcept {
    const usize count = CountToShow();
    if (count == shown_) {
        return;
    }

    shown_ = count;
    changed_.Broadcast();
}

usize ShellUnbuiltLighting::CountToShow() const noexcept {
    const bool isHidden = !preferences_.ShowsUnbuiltMessage() || tryout_.IsTryoutInProgress();
    return isHidden ? 0 : counter_.Count().Total();
}

} // namespace rocks::editor
