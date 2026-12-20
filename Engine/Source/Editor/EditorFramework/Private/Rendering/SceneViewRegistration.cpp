#include <EditorFramework/Rendering/SceneViewRegistration.h>

#include <EditorFramework/Rendering/SceneViewRegistry.h>

// 장면 view 등록 손잡이다(Docs/Design/RocksStrata 37장 37.12절 2).
namespace rocks::editor {

SceneViewRegistration::SceneViewRegistration(SceneViewRegistration&& other) noexcept
    : registry_(other.registry_), slot_(other.slot_) {
    other.registry_ = nullptr;
    other.slot_ = {};
}

SceneViewRegistration& SceneViewRegistration::operator=(SceneViewRegistration&& other) noexcept {
    if (this != &other) {
        Reset();
        registry_ = other.registry_;
        slot_ = other.slot_;
        other.registry_ = nullptr;
        other.slot_ = {};
    }

    return *this;
}

SceneViewRegistration::~SceneViewRegistration() noexcept {
    Reset();
}

void SceneViewRegistration::Reset() noexcept {
    if (registry_ == nullptr) {
        return;
    }

    SceneViewRegistry* registry = registry_;
    registry_ = nullptr;
    registry->Remove(slot_);
    slot_ = {};
}

} // namespace rocks::editor
