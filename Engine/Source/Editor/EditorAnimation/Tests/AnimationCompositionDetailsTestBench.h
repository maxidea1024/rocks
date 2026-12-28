#pragma once

#include "../Private/Composition/AnimationCompositionDetails.h"
#include "../Private/Composition/AnimationCompositionItemDetails.h"
#include "../Private/Details/AnimationCells.h"
#include "AnimationCompositionEditorTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>

// 컴포지션의 두 속성 화면 시험이 쓰는 장면이다(Docs/Design/AnimationComposition 13.14.8절). 진짜
// 속성 화면에 배치를 건다.
namespace rocks::editor::animation_composition_details_test_support {

using namespace animation_composition_editor_test_support;
using namespace inspector_rows_test_support;
using Kind = AnimationCompositionItemKind;

// 두 프로필 행의 꼬리표다.
inline constexpr StringView BlendInTag = "blendIn.boneProfile";
inline constexpr StringView BlendOutTag = "blendOut.boneProfile";

struct DetailsBenchBase : InspectorRows {
    DetailsBenchBase() noexcept
        : InspectorRows(screen.allocator), cells(assets.env.allocator),
          editors(assets.env.allocator) {
        ready = assets.ready && RegisterDefaultValueEditors(editors);
    }

    ~DetailsBenchBase() noexcept {
        if (view) {
            CHECK(view->SetTargets({}));
        }

        view.Reset();
        cells.Clear();
    }

    bool MakeView(Span<const InspectorInstanceLayout> layouts) noexcept {
        auto shown = SharedPtr<InspectorView>::TryMake(
            screen.allocator, screen.allocator, screen.MakeShaper(), BlendWindowBench::Clipboard());
        if (!shown) {
            return false;
        }

        view = shown.Value();
        view->SetAssetContext({.assets = &assets.assets.session});
        targets[0] = assets.Asset(CompositionId);
        return view->Initialize({.editors = &editors, .instanceLayouts = layouts}) &&
               view->SetTargets({.document = assets.document, .objects = targets});
    }

    const AnimationCompositionDraft& Draft() noexcept {
        (void)assets.edits.Revision();
        return assets.edits.Draft();
    }

    usize Steps() noexcept {
        return assets.History().UndoCount();
    }

    bool HasWarning(uint64 key) const noexcept {
        ui::PropertyGridItem item;
        return key != 0 && Source().Describe(key, item) && !item.nameWarning.text.IsEmpty();
    }

    bool IsRowEnabled(uint64 key) const noexcept {
        ui::PropertyGridItem item;
        return key != 0 && Source().Describe(key, item) && item.enabled;
    }

    // 블렌드 하나(blendIn, blendOut)의 field 행이다.
    uint64 BlendRow(StringView blend, StringView field) const noexcept {
        const uint64 row = Row("Blend Option", blend);
        return row != 0 ? FindBelow(row, field) : 0;
    }

    // 값이 없는 숫자 칸을 눌러 text를 치고 Enter를 누른다. 칸은 화면의 뿌리다.
    bool TypeInto(ui::NumericEntryBox& box, StringView text) noexcept {
        const ui::Geometry& geometry = box.GetGeometry();
        if (!screen.Click(geometry.render.Apply(geometry.size * 0.5f)) ||
            !screen.Key(input::Key::LeftControl) || !screen.Key(input::Key::A) ||
            !screen.Key(input::Key::A, false) || !screen.Key(input::Key::LeftControl, false)) {
            return false;
        }

        for (usize index = 0; index < text.ByteCount(); ++index) {
            if (!screen.app.RouteKey(
                    0, input::InputEvent::Text(static_cast<uint8>(text.Data()[index])))) {
                return false;
            }
        }

        return screen.Key(input::Key::Enter) && screen.Key(input::Key::Enter, false) &&
               screen.Paint();
    }

    // category 범주의 tag 행의 콤보다.
    ui::TextComboBox* List(StringView category, StringView tag) noexcept {
        const uint64 row = Row(category, tag);
        held = row != 0 ? Cell(row) : SharedPtr<ui::Element>();
        return Part<ui::TextComboBox>(held);
    }

    CompositionBench assets;
    GridBenchBase screen;
    AnimationCells cells;
    InspectorValueEditors editors;
    ObjectHandle targets[1]{};
    // List가 돌려준 칸이다.
    SharedPtr<ui::Element> held;
    bool ready = false;
};

struct AssetDetailsBench : DetailsBenchBase {
    AssetDetailsBench() noexcept {
        auto made = SharedPtr<AnimationCompositionDetails>::TryMake(assets.env.allocator,
                                                                    assets.env.allocator);
        ready = ready && made;
        if (ready) {
            details = made.Value();
            details->Start(
                {.edits = &assets.edits, .packages = &assets.Packages(), .cells = &cells});
            ready = MakeView(details->Layouts());
        }
    }

    ~AssetDetailsBench() noexcept {
        if (view) {
            CHECK(view->SetTargets({}));
        }

        view.Reset();
        if (details) {
            details->Release();
        }
    }

    // 창의 프레임 하나다.
    void Frame() noexcept {
        (void)assets.edits.Revision();
        details->Refresh();
        cells.Refresh();
    }

    SharedPtr<AnimationCompositionDetails> details;
};

struct ItemDetailsBench : DetailsBenchBase {
    ItemDetailsBench() noexcept {
        auto made = SharedPtr<AnimationCompositionItemDetails>::TryMake(assets.env.allocator,
                                                                        assets.env.allocator);
        ready = ready && made;
        if (ready) {
            details = made.Value();
            details->Start({.edits = &assets.edits,
                            .cells = &cells,
                            .renameSection = Delegate<void(uint32, StringView)>::CreateLambda(
                                [this](uint32 number, StringView name) noexcept {
                                    renamed = number;
                                    isRenamedToEnd = name == "End";
                                }),
                            .setSectionTime = Delegate<void(uint32, double)>::CreateLambda(
                                [this](uint32 number, double time) noexcept {
                                    moved = number;
                                    movedTo = time;
                                }),
                            .replaceClip = Delegate<void(uint32, AssetId)>::CreateLambda(
                                [this](uint32 number, AssetId) noexcept { replaced = number; }),
                            .couldReplace = Delegate<bool(uint32, AssetId)>::CreateLambda(
                                [](uint32, AssetId) noexcept { return true; })});
        }
    }

    ~ItemDetailsBench() noexcept {
        if (view) {
            CHECK(view->SetTargets({}));
        }

        view.Reset();
        if (details) {
            details->Release();
        }
    }

    ui::TrackItemId Segment(uint32 track, uint32 index) const noexcept {
        return ToTrackItemId(Kind::Segment, assets.edits.SegmentNumber(track, index));
    }

    ui::TrackItemId Section(uint32 index) const noexcept {
        return ToTrackItemId(Kind::Section, assets.edits.SectionNumber(index));
    }

    // 고르고 창의 프레임 하나를 지난다.
    bool Show(Span<const ui::TrackItemId> items) noexcept {
        if (!details->SetItems(items)) {
            return false;
        }

        Frame();
        return view ? true : MakeView(details->Layouts());
    }

    void Frame() noexcept {
        (void)assets.edits.Revision();
        details->Refresh();
        cells.Refresh();
    }

    SharedPtr<AnimationCompositionItemDetails> details;
    Optional<uint32> renamed{};
    Optional<uint32> moved{};
    Optional<uint32> replaced{};
    double movedTo = 0.0;
    bool isRenamedToEnd = false;
};

} // namespace rocks::editor::animation_composition_details_test_support
