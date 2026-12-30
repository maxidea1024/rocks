#pragma once

#include <Core/Containers/Span.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 에셋 편집기 등록이 빠지기 직전 알림을 받는 쪽이다(Docs/Design/MaterialEditor 5.7절 ME1b2 세부 2 —
// 셸 에셋 편집기 host가 그 편집기 창의 내용을 놓고 창을 닫고 편집기 메뉴를 놓는다). 소유
// 스레드에서 부른다.
class AssetEditorListener {
public:
    // types를 여는 편집기의 등록(공장·lease)이 이 알림 뒤에 빠진다. 여러 타입을 한 번에 등록했으면
    // 알림도 하나다(편집기의 창이 타입과 관계없이 배치 하나를 나눈다). types는 이 호출 동안만 산다.
    virtual void OnAssetEditorReleasing(Span<const TypeId> types) noexcept = 0;

protected:
    ~AssetEditorListener() = default;
};

} // namespace rocks::editor
