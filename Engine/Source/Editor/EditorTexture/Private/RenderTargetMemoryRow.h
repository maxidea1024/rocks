#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct RenderTargetTextureDesc;

} // namespace rocks

namespace rocks::ui {

class Element;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

// 이보다 긴 변이 있으면 메모리를 경고한다(UE UTextureRenderTarget2D::PostEditChangeProperty의
// WarnSize).
inline constexpr uint32 RenderTargetWarnSide = 2048;

// desc가 메모리 경고를 보일 크기인지다(가로나 세로가 RenderTargetWarnSide보다 길다).
bool WarnsRenderTargetMemory(const RenderTargetTextureDesc& desc) noexcept;

// 큰 render target의 메모리 경고 줄이다(Docs/Design/RenderTargetTexture.ko.md 4.3절 — UE는 크기를
// 바꿀 때 창을 띄워 묻고, Rocks는 세부에 줄로 보인다). 저장하기 전의 편집 값으로 셈하고, 값이
// 바뀌면 보임과 글이 따라간다.
//
// 사용 예(배치 함수 안 — 행 객체는 배치 주인이 쥔다):
//   if (auto added = memoryRow_.Add(layout, "Texture Info"); !added) { return added; }
//
// 수명: 세부 보기가 놓일 때까지 산다(보기가 이 객체를 부른다). UI 스레드 전용이다.
class RenderTargetMemoryRow final {
public:
    RenderTargetMemoryRow() noexcept = default;

    RenderTargetMemoryRow(const RenderTargetMemoryRow&) = delete;
    RenderTargetMemoryRow& operator=(const RenderTargetMemoryRow&) = delete;

    // category에 줄을 더한다. 대상은 배치의 첫 대상이고 render target이어야 한다. 오류: 대상 없음
    // InvalidArgument, AddCustomRow의 오류.
    Result<void> Add(InspectorLayoutBuilder& layout, StringView category) noexcept;

    // 지금 편집 값의 바이트 수다. 경고할 크기가 아니거나 대상을 읽지 못하면 0이다.
    uint64 WarnedBytes() const noexcept;

private:
    // 보일지 답하면서, 보이는 줄의 글을 지금 값에 맞춘다.
    bool Update() noexcept;
    Result<SharedPtr<ui::Element>> Make(Allocator& allocator) noexcept;

    ObjectRegistry* registry_ = nullptr;
    ObjectHandle target_{};
    InspectorRowUi rowUi_{};
    WeakPtr<ui::TextLabel> label_;
    // label_에 적힌 바이트 수다.
    uint64 shownBytes_ = 0;
};

} // namespace rocks::editor
