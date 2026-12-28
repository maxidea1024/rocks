#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TestSupport/Test.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShapeRun.h>
#include <UiFramework/Text/TextShaper.h>

#include "../Private/Panel/TerrainEditorPanel.h"
#include "TerrainEditModeTestSupport.h"

// 지형 패널 시험의 장면과 누르는 도구다(Docs/Design/Terrain 7.9.8절).
namespace rocks::test::terrain_editor::panel_support {

using namespace edit_mode_support;

inline constexpr uint32 PanelTestUser = 0;

// 글자마다 고정 폭인 시험 셰이퍼다.
class PanelTestShaper final : public ui::TextShaper {
public:
    static constexpr float Advance = 7.0f;

    explicit PanelTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        return got ? ShapePlain(label, view.source, size) : Move(got);
    }

    Result<void> ShapeRuns(Allocator&, ui::TextLabel& label, StringView plain,
                           Span<const ui::TextShapeRun> runs,
                           const ui::ParagraphShapeOptions&) noexcept override {
        return ShapePlain(label, plain, runs.IsEmpty() ? ui::SmallFontSize : runs[0].font.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView plain, float size) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 0; index < plain.ByteCount(); ++index) {
            const bool isContinuation = (static_cast<uint8>(plain.Data()[index]) & 0xC0) == 0x80;
            if (isContinuation && !clusters.IsEmpty()) {
                clusters[clusters.Size() - 1].byteEnd = index + 1;
            } else if (auto added =
                           clusters.TryPushBack({.byteEnd = index + 1, .advance = Advance});
                       !added) {
                return added;
            }
        }

        return label.SetShapedText(plain, clusters.View(), {}, size + 4, false);
    }

    Allocator& allocator_;
};

inline bool PanelShowsAs(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

// root 아래(root까지) skip번째 뒤의 T다. 차례는 앞에서부터 깊이 우선이다.
template <typename T>
T* FindPart(ui::Element* root, usize& skip) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* found = ui::ElementCast<T>(root); found != nullptr) {
        if (skip == 0) {
            return found;
        }

        --skip;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* found = FindPart<T>(root->ChildAt(index), skip); found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

template <typename T>
T* Part(const SharedPtr<ui::Element>& root, usize index = 0) noexcept {
    return FindPart<T>(root.Get(), index);
}

// 확인 키로 누른다.
inline void PressElement(ui::Element& element) noexcept {
    input::InputEvent event;
    event.key = input::Key::Space;
    for (const auto type : {input::InputEventType::KeyDown, input::InputEventType::KeyUp}) {
        event.type = type;
        (void)element.OnKeyEvent(
            {.user = PanelTestUser, .input = event, .action = ui::NavigationAction::Accept});
    }
}

// 수 칸에 text를 쳐서 초점을 잃으며 확정한다.
inline bool TypeNumber(ui::NumericEntryBox& box, StringView text) noexcept {
    ui::SpinBox* spin = box.Spin();
    if (spin == nullptr || spin->Editor() == nullptr) {
        return false;
    }

    input::InputEvent event;
    event.type = input::InputEventType::KeyDown;
    event.key = input::Key::Enter;
    (void)spin->OnKeyEvent({.user = PanelTestUser, .input = event});
    spin->Editor()->OnFocusReceived(PanelTestUser);
    const bool typed = spin->Editor()->SetText(text).IsOk();
    spin->Editor()->OnFocusLost(PanelTestUser);
    return typed;
}

// 값 칸 하나를 끈다. Move마다 step만큼 움직인다. 음수면 값이 줄어든다.
inline void DragSpin(ui::SpinBox& spin, float step, int32 count) noexcept {
    (void)spin.OnPointerEvent({.type = ui::PointerEventType::Down, .position = {0.0f, 4.0f}});
    float at = step;
    for (int32 index = 0; index <= count; ++index) {
        (void)spin.OnPointerEvent({.type = ui::PointerEventType::Move, .position = {at, 4.0f}});
        at += step;
    }

    (void)spin.OnPointerEvent({.type = ui::PointerEventType::Up, .position = {at - step, 4.0f}});
}

// 지형 모드의 패널을 만든 편집기 장면이다. Base는 지형 모드의 장면(ModeScene이나 그것을 넓힌
// 것)이다.
template <typename Base>
struct PanelSceneOf : Base {
    using Base::Mode;
    using Base::Settle;

    explicit PanelSceneOf(AssetEnv& env) noexcept
        : Base(env), allocator(env.allocator), editors(env.allocator) {
    }

    bool MakePanel() noexcept {
        auto madeShaper = SharedPtr<PanelTestShaper>::TryMake(allocator, allocator);
        if (!madeShaper || (!hasEditors && !editor::RegisterDefaultValueEditors(editors).IsOk())) {
            return false;
        }

        hasEditors = true;
        shaper = madeShaper.Value();
        auto made = SharedPtr<TerrainEditorPanel>::TryMake(allocator, allocator, shaper);
        if (!made || !made.Value()->Initialize({.mode = Mode(),
                                                .modes = &this->modes,
                                                .formats = &this->tools.setup.service.FileFormats(),
                                                .editors = &editors,
                                                .assets = assets})) {
            return false;
        }

        panel = made.Value();
        return true;
    }

    // 할 일을 끝내고 미룬 화면 맞춤을 한다.
    bool Update() noexcept {
        const bool settled = Mode() == nullptr || Settle();
        panel->FlushPending();
        panel->Inspector()->FlushPending();
        return settled;
    }

    ui::PropertyGridSource& Rows() noexcept {
        return panel->Inspector()->Grid()->Source();
    }

    // index번 범주의 이름이다.
    StringView CategoryName(uint32 index) noexcept {
        ui::PropertyGridItem item;
        return index < Rows().RootCount() && Rows().Describe(Rows().RootKey(index), item)
                   ? item.displayName.text.SourcePattern()
                   : StringView();
    }

    // index번 범주가 name이고 그 줄이 tags와 같은 차례인지다.
    bool HasCategory(uint32 index, StringView name, Span<const StringView> tags) noexcept {
        if (!(CategoryName(index) == name)) {
            return false;
        }

        const uint64 category = Rows().RootKey(index);
        if (Rows().ChildCount(category) != tags.Size()) {
            return false;
        }

        for (usize row = 0; row < tags.Size(); ++row) {
            if (!IsRow(Rows().ChildKey(category, static_cast<uint32>(row)), tags[row])) {
                return false;
            }
        }

        return true;
    }

    // index번 범주가 edit layer 목록이고 그다음이 그 layer의 스크립트 brush 목록인지다.
    bool HasEditLayers(uint32 index) noexcept {
        return HasCategory(index, "Edit Layers", {{"EditLayers", "EditLayerList"}}) &&
               HasCategory(index + 1, "Edit Layer Script Brushes", {{"ScriptBrushList"}});
    }

    // 첫 범주의 줄이 tags와 같은 차례인지다. 다른 범주는 도구에 따라 보이는 edit layer와
    // 그 brush의 목록뿐이다.
    bool HasRows(Span<const StringView> tags) noexcept {
        const bool showsLayers = Mode()->ShowsEditLayers();
        if (Rows().RootCount() != (showsLayers ? 3u : 1u) || (showsLayers && !HasEditLayers(1)) ||
            Rows().ChildCount(Rows().RootKey(0)) != tags.Size()) {
            return false;
        }

        for (usize index = 0; index < tags.Size(); ++index) {
            const uint64 key = Rows().ChildKey(Rows().RootKey(0), static_cast<uint32>(index));
            if (!IsRow(key, tags[index])) {
                return false;
            }
        }

        return true;
    }

    bool IsRow(uint64 key, StringView tag) noexcept {
        ui::PropertyGridItem item;
        if (!Rows().Describe(key, item) || !item.persistId.EndsWith(tag)) {
            return false;
        }

        const usize before = item.persistId.ByteCount() - tag.ByteCount();
        return before > 0 && item.persistId.Data()[before - 1] == '/';
    }

    // tag 줄의 key다(없으면 0). 범주의 줄을 먼저 보고, 없으면 묶음의 줄을 본다.
    uint64 RowKey(StringView tag) noexcept {
        for (const bool looksInside : {false, true}) {
            for (uint32 root = 0; root < Rows().RootCount(); ++root) {
                const uint64 category = Rows().RootKey(root);
                for (uint32 index = 0; index < Rows().ChildCount(category); ++index) {
                    const uint64 row = Rows().ChildKey(category, index);
                    const uint64 key = looksInside ? ChildRowKey(row, tag) : row;
                    if (key != 0 && IsRow(key, tag)) {
                        return key;
                    }
                }
            }
        }

        return 0;
    }

    // parent의 자식 가운데 tag 줄의 key다(없으면 0).
    uint64 ChildRowKey(uint64 parent, StringView tag) noexcept {
        for (uint32 index = 0; index < Rows().ChildCount(parent); ++index) {
            if (const uint64 key = Rows().ChildKey(parent, index); IsRow(key, tag)) {
                return key;
            }
        }

        return 0;
    }

    // tag 줄의 값 칸이나 줄 전체를 새로 만든다(격자가 행을 묶을 때와 같다). 부르는 쪽이 쥔 동안
    // 살아 있는 칸이다.
    SharedPtr<ui::Element> MakeCell(StringView tag) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = RowKey(tag);
        if (key == 0 || !Rows().Describe(key, item)) {
            return {};
        }

        auto whole = Rows().MakeWholeRowElement(item, allocator);
        if (whole && whole.Value()) {
            return whole.Value();
        }

        auto made = Rows().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    // 도구 설정을 읽는다.
    template <typename Call>
    void WithSettings(const Call& call) noexcept {
        auto borrow = Mode()->Settings().Read();
        REQUIRE(borrow);
        auto settings = borrow.Value().Get();
        REQUIRE(settings);
        call(static_cast<const TerrainToolSettings&>(*settings.Value()));
    }

    TerrainSizing Sizing() noexcept {
        TerrainSizing sizing;
        WithSettings(
            [&](const TerrainToolSettings& settings) noexcept { sizing = settings.Sizing(); });
        return sizing;
    }

    usize SettingsUndo() noexcept {
        return Mode()->Settings().History().UndoCount();
    }

    Allocator& allocator;
    editor::InspectorValueEditors editors;
    // 패널을 만들기 전에 채운다.
    editor::InspectorAssetContext assets;
    bool hasEditors = false;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<TerrainEditorPanel> panel;
};

using PanelScene = PanelSceneOf<ModeScene>;

} // namespace rocks::test::terrain_editor::panel_support

#endif // ROCKS_WITH_EDITOR_DATA
