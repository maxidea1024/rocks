#pragma once

#include "../Private/Blend/AnimationBlendAnalyzer.h"
#include "../Private/Blend/AnimationBlendCells.h"
#include "../Private/Blend/AnimationBlendDetails.h"
#include "../Private/Blend/AnimationBlendSampleCells.h"
#include "AnimationBlendWindowTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>

// 블렌드의 속성 화면과 표본의 칸 시험이 함께 쓰는 장면이다(Docs/Design/AnimationBlend 10.6.2절).
namespace rocks::editor::animation_blend_details_test_support {

using namespace animation_blend_window_test_support;
using namespace inspector_rows_test_support;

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
struct BlendDetailsBench : BlendCellsBench, InspectorRows {
    // 이 장면에서 행은 메뉴의 것이 아니라 속성 화면의 것이다.
    using InspectorRows::Row;

    BlendDetailsBench() noexcept : InspectorRows(screen.allocator), editors(assets.env.allocator) {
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

    InspectorValueEditors editors;
    SharedPtr<AnimationBlendDetails> details;
    ObjectHandle targets[1]{};
    Optional<uint32> selected{};
};

} // namespace rocks::editor::animation_blend_details_test_support
