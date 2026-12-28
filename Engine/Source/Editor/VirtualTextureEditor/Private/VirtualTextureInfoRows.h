#pragma once

#include "VirtualTextureInfoRow.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RuntimeVirtualTextureValues.h>

namespace rocks {

class ObjectRegistry;

} // namespace rocks

namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::ui {

class Element;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

// 가상 텍스처 에셋 하나의 읽기만 하는 행들이다(Docs/Design/VirtualTexture 9.1.2절). 저장하기 전의
// 편집 값으로 세고, 값이 바뀌면 글이 따라간다. 값이 잘못되었으면(CheckRuntimeVirtualTexture) 행을
// 숨긴다.
//
// 배치마다 하나를 만든다. 행의 delegate가 나눠 쥐므로 보기와 함께 사라진다.
//
// 사용 예(배치 함수 안):
//   auto rows = SharedPtr<VirtualTextureInfoRows>::TryMake(allocator, layout, findDevice);
//   if (auto added = rows.Value()->Add(layout); !added) { return added; }
//
// 수명: 보기의 객체 등록부는 행보다 오래 산다. UI 스레드 전용이다.
class VirtualTextureInfoRows final : public EnableSharedFromThis<VirtualTextureInfoRows> {
public:
    // 에디터가 그리는 데 쓰는 장치를 찾는다. 없으면 null이다(화면이 없는 명령 등).
    using FindDevice = Delegate<const graphics::Device*()>;

    // layout의 첫 대상을 쓴다. 대상이 있어야 한다. findDevice는 행들이 나눠 쥔다. null이면 장치가
    // 없는 것으로 본다.
    VirtualTextureInfoRows(const InspectorLayoutBuilder& layout,
                           const SharedPtr<FindDevice>& findDevice) noexcept;

    VirtualTextureInfoRows(const VirtualTextureInfoRows&) = delete;
    VirtualTextureInfoRows& operator=(const VirtualTextureInfoRows&) = delete;

    // 행들을 더한다. 오류: AddCustomRow의 것.
    Result<void> Add(InspectorLayoutBuilder& layout) noexcept;

    // 지금 편집 값으로 만든 row의 글이다. 오류: 대상을 읽지 못함, 값이 잘못됨 InvalidArgument,
    // 장치가 없음 NotFound(Layers와 Memory), 할당 실패.
    Result<Text> ValueOf(VirtualTextureInfoRow row) const noexcept;

private:
    Result<RuntimeVirtualTextureValues> ReadValues() const noexcept;
    Result<Text> TextOf(VirtualTextureInfoRow row,
                        const RuntimeVirtualTextureValues& values) const noexcept;
    const graphics::Device* Device() const noexcept;
    // 보일지 답하면서, 보이는 줄의 글을 지금 값에 맞춘다.
    bool Update(VirtualTextureInfoRow row) noexcept;
    Result<SharedPtr<ui::Element>> Make(VirtualTextureInfoRow row, Allocator& allocator) noexcept;

    struct Shown {
        WeakPtr<ui::TextLabel> label;
        // label에 적힌 글을 만든 값이다.
        RuntimeVirtualTextureValues values;
    };

    ObjectRegistry& registry_;
    ObjectHandle target_;
    InspectorRowUi rowUi_;
    SharedPtr<FindDevice> findDevice_;
    Shown shown_[VirtualTextureInfoRowCount];
};

} // namespace rocks::editor
