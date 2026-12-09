#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class MenuRegistry;

// 메뉴 등록부 변경 관찰자다(Docs/Design/RocksStrata 25장 STD80 — UE RefreshAllWidgets 대응).
// 등록·묶음·항목·소유자 놓기마다 바뀐 뒤 부른다(revision은 이미 올라 있다). 알림 안에서 등록부를
// 바꿔도 되지만 그 변경의 알림은 이어서 다시 온다.
class MenuRegistryListener {
public:
    virtual ~MenuRegistryListener() = default;

    virtual void OnMenusChanged(MenuRegistry& registry, uint64 revision) noexcept = 0;
};

} // namespace rocks::editor
