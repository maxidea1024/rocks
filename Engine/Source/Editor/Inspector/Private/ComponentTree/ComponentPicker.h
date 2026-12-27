#pragma once

#include "ComponentCatalogEntry.h"
#include "ComponentPickerLine.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::ui {

class ListView;
class SearchBox;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class ComponentPickerRowSource;

// 컴포넌트 더하기 목록이다(Docs/Design/RocksStrata 47.6.1절 7 — UE SComponentClassCombo): [검색
// 상자] / [묶음 제목과 컴포넌트 목록]. 이름 줄의 "Add" 단추가 메뉴 위젯 항목으로 연다.
//
// - 검색은 바로 거른다. 글이 있으면 맞는 첫 항목이 강조된다.
// - ↑·↓는 묶음 제목을 건너 강조를 옮기고(끝에서 멈춘다) Enter는 강조한 항목이다. 글자 입력은 검색
//   상자에 남는다.
// - 항목을 누르거나 Enter면 onPicked다(메뉴 닫기는 쓰는 쪽 몫).
//
// 사용 예(InspectorNameArea):
//   auto picker = SharedPtr<ComponentPicker>::TryMake(allocator, allocator, shaper, platform);
//   if (picker && picker.Value()->Initialize(types, Move(onPicked))) {
//       menu.AddWidget(Text(), picker.Value());
//   }
//
// 수명: types는 Initialize 동안만 쓴다. UI 스레드 전용이다.
class ComponentPicker final : public ui::Element {
    ROCKS_UI_ELEMENT(ComponentPicker, ui::Element)

public:
    // 고른 항목이다. 참조는 부르는 동안만 유효하다.
    using PickedHandler = Delegate<void(const ComponentCatalogEntry&)>;

    // UE SComponentClassCombo WidthOverride(250)·MaxDesiredHeight(400)이다.
    static constexpr float Width = 250.0f;
    static constexpr float MaxHeight = 400.0f;

    ComponentPicker(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                    ui::Platform platform) noexcept;
    ~ComponentPicker() noexcept override;

    // types의 목록을 모으고 부품을 만든다. excluded가 있으면 그 타입과 파생을 목록에서 뺀다. 오류:
    // 두 번 부르면 AlreadyExists, 빈 shaper·묶이지 않은 onPicked InvalidArgument, 목록
    // 모으기·부품·할당 오류.
    Result<void> Initialize(TypeRegistry& types, PickedHandler&& onPicked,
                            TypeId excluded = TypeId{}) noexcept;

    // 검색 글을 바꾼다(검색 상자 글과 같은 길).
    void SetFilter(StringView text) noexcept;
    // 강조를 step(-1·+1)만큼 옮긴다. 강조가 없으면 아래는 첫 항목, 위는 끝 항목이다. 옮길 곳이
    // 없으면 거짓이다.
    bool MoveHighlight(int32 step) noexcept;
    // 강조한 항목을 고른다(없으면 거짓).
    bool PickHighlighted() noexcept;

    // 모은 모든 항목과 보이는 줄이다.
    Span<const ComponentCatalogEntry> Entries() const noexcept {
        return entries_.View();
    }

    Span<const ComponentPickerLine> Lines() const noexcept {
        return lines_.View();
    }

    // 강조한 항목이다(없으면 null).
    const ComponentCatalogEntry* Highlighted() const noexcept;

    ui::SearchBox* Search() const noexcept;
    ui::ListView* List() const noexcept;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    // 목록 키(줄 차례 + 1 — 0은 빈 키)와 차례 사이 변환이다.
    static uint64 KeyOfLine(usize line) noexcept {
        return static_cast<uint64>(line) + 1;
    }

    static usize LineOfKey(uint64 key) noexcept {
        return key == 0 ? IndexNone : static_cast<usize>(key - 1);
    }

    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildParts() noexcept;
    ui::KeyReply PreviewKey(const ui::KeyEvent& key) noexcept;
    // 지금 검색 글로 보이는 줄을 다시 모은다(실패는 Warning과 빈 목록).
    void Refresh() noexcept;
    Result<void> CollectLines() noexcept;
    // line을 강조하고 보이게 한다. withHeading이면 바로 위 묶음 제목까지 보인다(위로 옮길 때).
    void Highlight(usize line, bool withHeading) noexcept;
    void Pick(usize line) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    PickedHandler onPicked_;
    String filter_;
    Array<ComponentCatalogEntry> entries_;
    Array<ComponentPickerLine> lines_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ComponentPickerRowSource> source_;
    SharedPtr<ui::ListView> list_;
};

} // namespace rocks::editor
