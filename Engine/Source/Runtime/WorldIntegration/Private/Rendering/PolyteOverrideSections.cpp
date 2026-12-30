#include <WorldIntegration/Rendering/PolyteOverrideSections.h>

#include <Base/InitializerList.h>

namespace rocks {

Result<void> PolyteOverrideSections::TryResize(usize sections) noexcept {
    if (auto resized = materials.TryResize(sections); !resized) {
        return resized;
    }

    for (Array<render::RenderMaterialId>* const list : {&ids, &sent, &inFlight}) {
        if (auto resized = list->TryResize(sections); !resized) {
            return resized;
        }
    }

    return Result<void>::Success();
}

Result<void> PolyteOverrideSections::Replace(usize section, const SceneMaterialRef& next) noexcept {
    if (!materials[section].IsNull()) {
        if (auto pushed = retired.TryPushBack(materials[section]); !pushed) {
            return pushed;
        }
    }

    materials[section] = next;
    ids[section] = render::RenderMaterialId{};
    return Result<void>::Success();
}

bool PolyteOverrideSections::HasUnsent() const noexcept {
    for (usize section = 0; section < ids.Size(); ++section) {
        if (ids[section] != sent[section]) {
            return true;
        }
    }

    return false;
}

void PolyteOverrideSections::Commit(bool accepted) noexcept {
    if (isInFlight && accepted) {
        for (usize section = 0; section < sent.Size(); ++section) {
            sent[section] = inFlight[section];
        }
    }

    isInFlight = false;
}

} // namespace rocks
