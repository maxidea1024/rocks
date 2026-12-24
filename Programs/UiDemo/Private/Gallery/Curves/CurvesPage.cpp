#include "CurvesPage.h"

#include "../../DemoLog.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <Base/InitializerList.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveIcons.h>
#include <ToolElements/Curves/CurveKeyFields.h>
#include <ToolElements/Curves/CurveViewCommandIds.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::ui::gallery {

namespace {

constexpr Vec2 CurveSampleSize{900, 280};
constexpr Vec2 StackedSampleSize{900, 330};
constexpr Vec2 GradientSampleSize{480, 75};
constexpr float DistributionSampleWidth = 420;
constexpr Interval<double> CurveSampleTime{-0.25, 4.25};
constexpr Interval<double> CurveSampleValue{-1, 1.2};
constexpr double CurveSampleSnap = 0.05;

Result<SharedPtr<CurveView>> MakeView(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                                      CurveSampleData& data) noexcept {
    auto view = SharedPtr<CurveView>::TryMake(allocator, allocator, shaper);
    if (!view) {
        return view;
    }

    auto ready = view.Value()->Initialize({});
    for (CurveSource* source :
         {static_cast<CurveSource*>(&data.size), static_cast<CurveSource*>(&data.rotation),
          static_cast<CurveSource*>(&data.state)}) {
        if (ready) {
            auto added = view.Value()->AddCurve(*source);
            ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    if (ready) {
        ready = view.Value()->SetView(CurveSampleTime, CurveSampleValue);
    }

    if (!ready) {
        return Result<SharedPtr<CurveView>>::Failure(ready.Error());
    }

    view.Value()->SetTimeSnap(CurveSampleSnap);
    return view;
}

// 곡선 화면의 명령과 키 칸이 놓인 도구 막대다.
Result<SharedPtr<ToolBar>> MakeCurveToolBar(Allocator& allocator,
                                            const SharedPtr<TextShaper>& shaper,
                                            const SharedPtr<CurveView>& view) noexcept {
    ToolBarBuilder bar(allocator, shaper, {}, ToolBarKind::Slim);
    const CommandList& commands = view->Commands();
    bar.AddCommand(CurveFitCommand, commands);
    bar.AddSeparator();
    bar.AddCommand(CurveInterpAutoCommand, commands, MenuCheckKind::Radio, icons::CurveKeyCubic);
    bar.AddCommand(CurveInterpUserCommand, commands, MenuCheckKind::Radio, icons::CurveKeyCubic);
    bar.AddCommand(CurveInterpBreakCommand, commands, MenuCheckKind::Radio, icons::CurveKeyCubic);
    bar.AddCommand(CurveInterpLinearCommand, commands, MenuCheckKind::Radio, icons::CurveKeyLinear);
    bar.AddCommand(CurveInterpConstantCommand, commands, MenuCheckKind::Radio,
                   icons::CurveKeyConstant);
    bar.AddSeparator();
    bar.AddCommand(CurveViewAbsoluteCommand, commands, MenuCheckKind::Radio);
    bar.AddCommand(CurveViewNormalizedCommand, commands, MenuCheckKind::Radio);
    bar.AddCommand(CurveViewStackedCommand, commands, MenuCheckKind::Radio);
    return bar.MakeToolBar();
}

Result<SharedPtr<Element>> StackUp(Allocator& allocator,
                                   Span<const SharedPtr<Element>> parts) noexcept {
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    if (!stack) {
        return Result<SharedPtr<Element>>::Failure(stack.Error());
    }

    for (const SharedPtr<Element>& part : parts) {
        if (auto added = stack.Value()->TryAddChild(part); !added) {
            return Result<SharedPtr<Element>>::Failure(added.Error());
        }
    }

    return Result<SharedPtr<Element>>::Success(stack.Value());
}

} // namespace

Result<CurvesPage> BuildCurvesPage(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    CurvesPage page;
    auto grid = UniquePtr<GalleryGrid>::TryMake(allocator, context, 1u);
    auto data = UniquePtr<CurveSampleData>::TryMake(allocator, allocator);
    auto shaped = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    if (const ErrorCode error = FirstError(grid, data, shaped); error != ErrorCode::None) {
        return Result<CurvesPage>::Failure(error);
    }

    page.grid = Move(grid.Value());
    page.data = Move(data.Value());
    const SharedPtr<TextShaper> shaper = shaped.Value();
    CurveSampleData& samples = *page.data;
    GalleryGrid& rows = *page.grid;
    BuildStatus build;
    auto filled = samples.Fill();
    build.Take(filled, "curve samples");

    if (build.Ok()) {
        auto view = MakeView(allocator, shaper, samples);
        if (build.Take(view, "curve view")) {
            page.curves = view.Value();
            auto bar = MakeCurveToolBar(allocator, shaper, page.curves);
            auto fields =
                SharedPtr<CurveKeyFields>::TryMake(allocator, allocator, shaper, Platform{});
            auto sized = Sized(context, page.curves, CurveSampleSize);
            if (build.Take(bar, "curve tool bar") && build.Take(fields, "curve key fields") &&
                build.Take(sized, "curve view size")) {
                auto ready = fields.Value()->Initialize(page.curves, SmallFontSize);
                build.Take(ready, "curve key fields");
                const SharedPtr<Element> parts[] = {bar.Value(), fields.Value(), sized.Value()};
                auto stack = StackUp(allocator, parts);
                if (build.Take(stack, "curve view stack")) {
                    rows.AddRow("Curve View", "CurveView + ToolBar + CurveKeyFields",
                                stack.Value());
                }
            }
        }
    }

    if (build.Ok()) {
        auto view = MakeView(allocator, shaper, samples);
        if (build.Take(view, "stacked curve view")) {
            page.stacked = view.Value();
            page.stacked->SetMode(CurveViewMode::Stacked);
            page.stacked->SetTangentVisibility(CurveTangentVisibility::All);
            auto sized = Sized(context, page.stacked, StackedSampleSize);
            if (build.Take(sized, "stacked curve view size")) {
                rows.AddRow("Stacked Curves", "CurveView SetMode(Stacked), all tangents",
                            sized.Value());
            }
        }
    }

    if (build.Ok()) {
        auto editor = SharedPtr<GradientEditor>::TryMake(allocator, allocator, shaper, Platform{});
        if (build.Take(editor, "gradient editor")) {
            page.gradient = editor.Value();
            auto ready = page.gradient->Initialize({.themes = context.colorThemes});
            if (ready) {
                ready = page.gradient->SetSources(
                    {&samples.red, &samples.green, &samples.blue, &samples.alpha});
            }

            auto sized = Sized(context, page.gradient, GradientSampleSize);
            if (build.Take(ready, "gradient editor") && build.Take(sized, "gradient editor size")) {
                rows.AddRow("Gradient", "GradientEditor (color stops above, opacity below)",
                            sized.Value());
            }
        }
    }

    struct Distribution {
        StringView name;
        StringView usage;
        DistributionValueSource* source;
    };
    const Distribution distributions[DistributionSampleCount] = {
        {"Lifetime", "DistributionValueBox, one channel", &samples.lifetime},
        {"Velocity", "DistributionValueBox, three channels", &samples.velocity},
        {"Scale Over Life", "DistributionValueBox, click a preview to edit it above",
         &samples.scale},
        {"Tint", "DistributionValueBox, color channels", &samples.tint}};
    for (usize i = 0; i < DistributionSampleCount && build.Ok(); ++i) {
        const Distribution& sample = distributions[i];
        auto box =
            SharedPtr<DistributionValueBox>::TryMake(allocator, allocator, shaper, Platform{});
        if (!build.Take(box, sample.name)) {
            break;
        }

        page.distributions[i] = box.Value();
        auto ready = box.Value()->Initialize({.themes = context.colorThemes});
        if (ready) {
            ready = box.Value()->SetSource(sample.source);
        }

        box.Value()->SetOnEditCurve(DistributionValueBox::EditCurveHandler::CreateLambda(
            [view = page.curves, source = sample.source](uint32 channel) noexcept {
                auto added = view->AddCurve(source->Curve(channel));
                if (!added && added.Error() != ErrorCode::AlreadyExists) {
                    Log::Warning(LogUiDemo, "The distribution curve could not be shown: {Error}",
                                 ErrorCodeName(added.Error()));
                    return;
                }

                view->FitAll();
            }));
        auto sized = SharedPtr<SizeBox>::TryMake(allocator, allocator);
        if (ready && sized) {
            ready = sized.Value()->SetWidthOverride(DistributionSampleWidth);
        }

        if (ready && sized) {
            ready = sized.Value()->TryAddChild(box.Value());
        }

        if (build.Take(ready, sample.name) && build.Take(sized, sample.name)) {
            rows.AddRow(sample.name, sample.usage, sized.Value());
        }
    }

    if (!build.Ok()) {
        return Result<CurvesPage>::Failure(build.Error());
    }

    auto root = rows.Finish();
    if (!root) {
        return Result<CurvesPage>::Failure(root.Error());
    }

    page.root = root.Value();
    return Result<CurvesPage>::Success(Move(page));
}

} // namespace rocks::ui::gallery
