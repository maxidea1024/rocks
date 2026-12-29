#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureStatusIssue.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;
class ObjectRegistry;

namespace ui {

class Element;
class NoticeBox;

} // namespace ui

} // namespace rocks

namespace rocks::editor {

class VirtualTextureStatusDetails;

// 상태 행 하나다(Docs/Design/VirtualTexture 9.1.3절). 배치마다 만들고, 행의 delegate가 나눠 쥐므로
// 보기와 함께 사라진다. 문제는 속성 창이 보일지를 물을 때(레벨을 고친 뒤)와 Refresh 때 다시 찾는다.
//
// 수명: 보기의 객체 등록부는 행보다 오래 산다. UI 스레드 전용이다.
class VirtualTextureStatusRow final : public EnableSharedFromThis<VirtualTextureStatusRow> {
public:
    static constexpr StringView Tag = "VirtualTextureStatus";

    VirtualTextureStatusRow(const InspectorLayoutBuilder& layout,
                            WeakPtr<VirtualTextureStatusDetails>&& details) noexcept;

    VirtualTextureStatusRow(const VirtualTextureStatusRow&) = delete;
    VirtualTextureStatusRow& operator=(const VirtualTextureStatusRow&) = delete;

    // 행을 더한다. 오류: AddCustomRow의 것, 할당 실패.
    Result<void> Add(InspectorLayoutBuilder& layout) noexcept;

    // 다시 찾아 글을 맞춘다. 행이 생기거나 없어져야 하면 보기에 다시 짓기를 요청한다.
    void Refresh() noexcept;
    // 볼륨에 그리는 물체를 아직 찾는 중인지다.
    bool IsSearching() const noexcept {
        return isSearching_;
    }

private:
    // 문제를 다시 찾고, 바뀌었으면 보이는 글을 맞춘다. 문제가 있으면 참이다.
    bool Search() noexcept;
    Result<SharedPtr<ui::Element>> Make(Allocator& allocator) noexcept;

    const ObjectRegistry& registry_;
    WeakPtr<VirtualTextureStatusDetails> details_;
    InspectorRowUi rowUi_;
    Array<ObjectHandle> targets_;
    Array<VirtualTextureStatusIssue> issues_;
    WeakPtr<ui::NoticeBox> box_;
    InspectorRefreshRequest refresh_;
    bool isSearching_ = false;
    // 찾지 못한 것을 한 번만 로그에 남긴다.
    bool isFailureLogged_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
