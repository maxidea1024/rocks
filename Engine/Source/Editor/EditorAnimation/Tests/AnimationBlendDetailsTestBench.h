#pragma once

#include "../Private/Blend/AnimationBlendAnalyzer.h"
#include "../Private/Blend/AnimationBlendCells.h"
#include "../Private/Blend/AnimationBlendDetails.h"
#include "../Private/Blend/AnimationBlendSampleCells.h"
#include "AnimationBlendWindowTestBench.h"

#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Text/TextLabel.h>

// 블렌드의 속성 화면과 표본의 칸 시험이 함께 쓰는 장면이다(Docs/Design/AnimationBlend 10.6.2절).
namespace rocks::editor::animation_blend_details_test_support {

using namespace animation_blend_window_test_support;

// root 아래(자기 포함)의 number번째 T다. 없으면 null이다.
template <class T>
T* FindPart(ui::Element* root, uint32& number) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* const self = ui::ElementCast<T>(root); self != nullptr && number-- == 0) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* const found = FindPart<T>(root->ChildAt(index), number)) {
            return found;
        }
    }

    return nullptr;
}

template <class T>
T* Part(ui::Element* root, uint32 number = 0) noexcept {
    return FindPart<T>(root, number);
}

template <class T>
T* Part(const SharedPtr<ui::Element>& root, uint32 number = 0) noexcept {
    return FindPart<T>(root.Get(), number);
}

inline bool HasText(ui::Element* root, StringView text) noexcept {
    for (uint32 number = 0;; ++number) {
        ui::TextLabel* const label = Part<ui::TextLabel>(root, number);
        if (label == nullptr || ShowsAs(label->BoundText(), text)) {
            return label != nullptr;
        }
    }
}

inline bool TipShows(ui::Element* element, StringView text) noexcept {
    if (element == nullptr || !element->HasToolTip()) {
        return false;
    }

    auto tip = element->MakeToolTip();
    return tip && HasText(tip.Value().Get(), text);
}

// 꺼진 단추는 눌리지 않는다. 눌렀으면 참이다.
inline bool Press(ui::Button* button) noexcept {
    return button != nullptr && button->IsEnabled() &&
           button->PerformAccessibleAction(ui::AccessibleAction::Invoke, {});
}

inline bool Press(ui::CheckBox* box) noexcept {
    return box != nullptr && box->IsEnabled() &&
           box->PerformAccessibleAction(ui::AccessibleAction::Toggle, {});
}

// Enter로 확정한 것과 같다.
inline bool Enter(ui::Element* root, double value, uint32 number = 0) noexcept {
    ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(root, number);
    return box != nullptr && box->IsEnabled() && box->Spin() != nullptr &&
           box->Spin()->PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = value});
}

// 숫자 칸이 보이는 값이다. 빈 칸이면 비어 있다.
inline Optional<double> Number(ui::Element* root, uint32 number = 0) noexcept {
    const ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(root, number);
    return box != nullptr ? box->Value() : Optional<double>();
}

inline bool IsChecked(ui::Element* root) noexcept {
    const ui::CheckBox* const box = Part<ui::CheckBox>(root);
    return box != nullptr && box->GetState() == ui::CheckState::Checked;
}

// 창처럼 분석기와 칸을 이은 장면이다. 격자의 메뉴에는 넣지 않는다.
struct BlendCellsBench : BlendWindowBench {
    BlendCellsBench() noexcept : cells(assets.env.allocator) {
        auto made = SharedPtr<AnimationBlendSampleCells>::TryMake(assets.env.allocator,
                                                                  assets.env.allocator);
        ready = ready && made;
        if (!ready) {
            return;
        }

        analyzer.Start(
            {.edits = &assets.edits, .measurements = &measurements, .onNotice = Notice()});
        samples = made.Value();
        samples->Start(
            {.edits = &assets.edits,
             .analyzer = &analyzer,
             .cells = &cells,
             .onRefused = Delegate<void(ErrorCode)>::CreateLambda([this](ErrorCode error) noexcept {
                 ++refused;
                 lastRefusal = error;
             }),
             .onAdded = Delegate<void(uint32)>::CreateLambda(
                 [this](uint32 sample) noexcept { added = sample; })});
    }

    ~BlendCellsBench() noexcept {
        if (samples) {
            samples->Release();
        }

        cells.Clear();
        analyzer.Release();
    }

    InspectorRowUi Ui() noexcept {
        return {.shaper = screen.MakeShaper(),
                .platform = Clipboard(),
                .fontSize = ui::SmallFontSize,
                .assets = {.assets = &assets.assets.session}};
    }

    SharedPtr<ui::Element> Value(AnimationBlendSampleRow row, uint32 sample) noexcept {
        auto made = samples->MakeValue(row, sample, screen.allocator, Ui());
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    SharedPtr<ui::Element> NameButton(AnimationBlendSampleRow row, uint32 sample) noexcept {
        auto made = samples->MakeName(row, sample, screen.allocator, Ui());
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    // 창의 프레임 하나다. 바뀐 에셋을 읽고 칸을 맞춘다.
    void Follow() noexcept {
        (void)assets.edits.Revision();
        cells.Refresh();
    }

    // 블렌드를 기록 없이 고친다.
    template <class Fn>
    bool ChangeBlend(Fn&& fn) noexcept {
        const bool isChanged =
            assets.Change<AnimationBlend>(assets.Asset(BlendId), Forward<Fn>(fn));
        Follow();
        return isChanged;
    }

    // 표본 둘의 클립을 재면 Walk는 100, Run은 400이다.
    bool AnalyzeBoth() noexcept {
        return AnalyzeSpeed() && SetSpeed(WalkId, 100.0f) && SetSpeed(RunId, 400.0f) &&
               assets.edits.Revision() != 0;
    }

    const AnimationBlendSample& At(uint32 sample) const noexcept {
        return assets.edits.Samples()[sample];
    }

    AnimationBlendCells cells;
    AnimationBlendAnalyzer analyzer;
    SharedPtr<AnimationBlendSampleCells> samples;
    int32 refused = 0;
    ErrorCode lastRefusal = ErrorCode::None;
    Optional<uint32> added{};
};

// 진짜 속성 화면에 배치를 건 장면이다.
struct BlendDetailsBench : BlendCellsBench {
    BlendDetailsBench() noexcept : editors(assets.env.allocator) {
        ready = ready && RegisterDefaultValueEditors(editors) && MakeView();
    }

    ~BlendDetailsBench() noexcept {
        if (view) {
            CHECK(view->SetTargets({}));
        }

        view.Reset();
        if (details) {
            details->Release();
        }
    }

    bool MakeView() noexcept {
        auto made =
            SharedPtr<AnimationBlendDetails>::TryMake(assets.env.allocator, assets.env.allocator);
        auto shown = SharedPtr<InspectorView>::TryMake(screen.allocator, screen.allocator,
                                                       screen.MakeShaper(), Clipboard());
        if (!made || !shown) {
            return false;
        }

        details = made.Value();
        details->Start({.edits = &assets.edits,
                        .analyzer = &analyzer,
                        .cells = &cells,
                        .samples = samples,
                        .selected = Delegate<Optional<uint32>()>::CreateLambda(
                            [this]() noexcept { return selected; }),
                        .select = Delegate<void(uint32)>::CreateLambda(
                            [this](uint32 sample) noexcept { selected = sample; })});
        view = shown.Value();
        view->SetAssetContext({.assets = &assets.assets.session});
        targets[0] = assets.Asset(BlendId);
        return view->Initialize({.editors = &editors, .instanceLayouts = details->Layouts()}) &&
               view->SetTargets({.document = assets.document, .objects = targets});
    }

    // 창의 프레임 하나다.
    void Frame() noexcept {
        Follow();
        details->Refresh();
    }

    ui::PropertyGridSource& Source() const noexcept {
        return view->Grid()->Source();
    }

    // parent 아래에서 persistId가 "/tag"로 끝나거나 tag인 항목이다. 깊이 우선이고 없으면 0이다.
    uint64 FindBelow(uint64 parent, StringView tag) const noexcept {
        for (uint32 index = 0; index < Source().ChildCount(parent); ++index) {
            const uint64 key = Source().ChildKey(parent, index);
            if (IsTagged(key, tag)) {
                return key;
            }

            if (const uint64 found = FindBelow(key, tag); found != 0) {
                return found;
            }
        }

        return 0;
    }

    bool IsTagged(uint64 key, StringView tag) const noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(key, item) || item.persistId.ByteCount() < tag.ByteCount()) {
            return false;
        }

        const usize start = item.persistId.ByteCount() - tag.ByteCount();
        return item.persistId.SliceBytes(start, tag.ByteCount()) == tag &&
               (start == 0 || item.persistId.Data()[start - 1] == '/');
    }

    // 맨 위 묶음 name이다.
    uint64 Category(StringView name) const noexcept {
        for (uint32 index = 0; index < Source().RootCount(); ++index) {
            if (IsTagged(Source().RootKey(index), name)) {
                return Source().RootKey(index);
            }
        }

        return 0;
    }

    // name 묶음 아래의 tag 행이다. 묶음 안의 행은 "묶음/행"으로 찾는다.
    uint64 Row(StringView name, StringView tag) const noexcept {
        const uint64 category = Category(name);
        return category != 0 ? FindBelow(category, tag) : 0;
    }

    // 화면이 행을 묶을 때처럼 칸을 새로 만든다.
    SharedPtr<ui::Element> Cell(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (key == 0 || !Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, screen.allocator);
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    SharedPtr<ui::Element> WholeRow(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (key == 0 || !Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeWholeRowElement(item, screen.allocator);
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    bool IsNamed(uint64 key, StringView text) const noexcept {
        ui::PropertyGridItem item;
        return key != 0 && Source().Describe(key, item) && ShowsAs(item.displayName.text, text);
    }

    // 되돌리기 화살표가 보이는지다.
    bool CanReset(uint64 key) const noexcept {
        ui::PropertyGridItem item;
        return key != 0 && Source().Describe(key, item) && item.customResetVisible;
    }

    InspectorValueEditors editors;
    SharedPtr<AnimationBlendDetails> details;
    SharedPtr<InspectorView> view;
    ObjectHandle targets[1]{};
    Optional<uint32> selected{};
};

} // namespace rocks::editor::animation_blend_details_test_support
