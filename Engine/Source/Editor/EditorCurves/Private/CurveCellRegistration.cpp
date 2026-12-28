#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCellRegistration.h"

#include "CurveCell.h"
#include "CurveCellPart.h"

#include <CurveAssets/ColorCurveSource.generated.h>
#include <CurveAssets/ColorCurveSource.h>
#include <CurveAssets/FloatCurveSource.generated.h>
#include <CurveAssets/FloatCurveSource.h>
#include <CurveAssets/VectorCurveSource.generated.h>
#include <CurveAssets/VectorCurveSource.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorValueEditors.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>

namespace rocks::editor {

namespace {

// 칸은 열을 채우고 이보다 좁아지지 않는다(UE FCurveStructCustomization의 HAlign_Fill과
// MinDesiredWidth).
constexpr ui::PropertyGridValueWidth CurveCellWidth{.min = 200.0f, .max = 200.0f, .fills = true};

Result<InspectorValueCell> MakeCurveCell(const InspectorValueArgs& args) noexcept {
    using Cell = Result<InspectorValueCell>;
    auto cell = SharedPtr<CurveCell>::TryMake(args.allocator, args.allocator, args.ui.shaper,
                                              CurveCellParts(args.handle.Type().type));
    if (!cell) {
        return Cell::Failure(cell.Error());
    }

    auto built = cell.Value()->Initialize(args.ui.fontSize);
    if (built) {
        built = cell.Value()->Show(args);
    }

    if (!built) {
        return Cell::Failure(built.Error());
    }

    return Cell::Success({.element = cell.Value(),
                          .sync = InspectorValueSync::CreateLambda(
                              [](ui::Element& element, const InspectorValueArgs& shown) noexcept {
                                  auto* curves = ui::ElementCast<CurveCell>(&element);
                                  return curves != nullptr
                                             ? curves->Show(shown)
                                             : Result<void>::Failure(ErrorCode::TypeMismatch);
                              }),
                          .syncsWhileFocused = true});
}

} // namespace

Result<void> RegisterCurveCells(InspectorValueEditors& editors) noexcept {
    const TypeId types[] = {GeneratedType<FloatCurveSource>::Id(),
                            GeneratedType<VectorCurveSource>::Id(),
                            GeneratedType<ColorCurveSource>::Id()};
    for (const TypeId type : types) {
        if (auto registered = editors.RegisterStruct(type, CurveCellOwner, &MakeCurveCell,
                                                     {.valueWidth = CurveCellWidth});
            !registered) {
            (void)editors.UnregisterOwner(CurveCellOwner);
            return registered;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
