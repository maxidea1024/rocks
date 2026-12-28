#pragma once

#include "VirtualTextureInfoRows.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::editor {

class InspectorClassLayouts;
class InspectorLayoutBuilder;

// 가상 텍스처 에셋과, 그것을 고르는 칸의 Inspector 배치다(Docs/Design/VirtualTexture 9.1.2절).
// 에셋에는 크기, 형식, 메모리를 알리는 행을 더한다. 물체와 지형의 `virtualTextures`는
// RuntimeVirtualTexture만 받게 좁힌다. World는 에셋의 타입을 몰라 그 필드가 아무 에셋이나 받는다.
//
// 사용 예(모듈의 Startup과 Shutdown):
//   (void)details_.Register(inspector->ClassLayouts(), Move(findDevice));
//   ...
//   details_.Unregister();
//
// 수명: 등록부는 Unregister까지 산다. 이미 만든 행은 이 객체가 사라져도 된다. UI 스레드 전용이다.
class VirtualTextureDetails final {
public:
    VirtualTextureDetails() noexcept = default;

    ~VirtualTextureDetails() {
        Unregister();
    }

    VirtualTextureDetails(const VirtualTextureDetails&) = delete;
    VirtualTextureDetails& operator=(const VirtualTextureDetails&) = delete;

    // 배치들을 layouts에 등록한다. 오류: InspectorClassLayouts::Register의 것, 할당 실패. 실패하면
    // 아무것도 등록하지 않은 상태다.
    Result<void> Register(InspectorClassLayouts& layouts,
                          VirtualTextureInfoRows::FindDevice&& findDevice) noexcept;
    // 등록하지 않았으면 아무 일도 없다.
    void Unregister() noexcept;

private:
    Result<void> LayoutTexture(InspectorLayoutBuilder& layout) noexcept;
    static Result<void> LayoutUser(InspectorLayoutBuilder& layout) noexcept;

    SharedPtr<VirtualTextureInfoRows::FindDevice> findDevice_;
    InspectorClassLayouts* layouts_ = nullptr;
};

} // namespace rocks::editor
