#pragma once

#include <Core/Containers/SlotArray.h>

namespace rocks::editor {

class SceneViewRegistry;

// 장면 view 등록 손잡이다(Docs/Design/RocksStrata 37장 37.12절 2 — STD192 RAII 토큰).
// SceneViewRegistry::Add가 만든다. 놓으면(Reset·소멸) 그 공급자가 등록부에서 빠진다. 옮길 수 있고
// 복사할 수 없다.
//
// 수명: 등록부(셸 장면 서비스 — 패널보다 오래 산다, STD201)보다 먼저 끝나야 한다. 셸 UI 스레드
// 전용이다.
class ROCKS_EDITORFRAMEWORK_API SceneViewRegistration {
public:
    SceneViewRegistration() noexcept = default;
    SceneViewRegistration(SceneViewRegistration&& other) noexcept;
    SceneViewRegistration& operator=(SceneViewRegistration&& other) noexcept;
    SceneViewRegistration(const SceneViewRegistration&) = delete;
    SceneViewRegistration& operator=(const SceneViewRegistration&) = delete;
    ~SceneViewRegistration() noexcept;

    // 등록을 쥐고 있는지다.
    bool IsActive() const noexcept {
        return registry_ != nullptr;
    }

    // 등록 슬롯이다(view id — 쥐고 있지 않으면 빈 handle).
    SlotHandle Slot() const noexcept {
        return slot_;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class SceneViewRegistry;

    SceneViewRegistration(SceneViewRegistry& registry, SlotHandle slot) noexcept
        : registry_(&registry), slot_(slot) {
    }

    SceneViewRegistry* registry_ = nullptr;
    SlotHandle slot_{};
};

} // namespace rocks::editor
