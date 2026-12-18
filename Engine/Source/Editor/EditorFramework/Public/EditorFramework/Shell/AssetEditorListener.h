#pragma once

#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 에셋 편집기 등록이 빠지기 직전 알림을 받는 쪽이다(Docs/Design/MaterialEditor 5.7절 ME1b2 세부 2 —
// 셸 에셋 편집기 host가 그 편집기 창의 내용을 놓고 창을 닫고 편집기 메뉴를 놓는다). 소유
// 스레드에서 부른다.
class AssetEditorListener {
public:
    // type 편집기의 등록(공장·lease)이 이 알림 뒤에 빠진다.
    virtual void OnAssetEditorReleasing(TypeId type) noexcept = 0;

protected:
    ~AssetEditorListener() = default;
};

} // namespace rocks::editor
