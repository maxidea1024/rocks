#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCellRegistration.h"

#include "CurveCell.h"
#include "CurveRow.h"
#include "ExternalCurve.h"
#include "ExternalCurveCell.h"

#include <CurveAssets/ColorCurveSource.generated.h>
#include <CurveAssets/ColorCurveSource.h>
#include <CurveAssets/FloatCurveSource.generated.h>
#include <CurveAssets/FloatCurveSource.h>
#include <CurveAssets/VectorCurveSource.generated.h>
#include <CurveAssets/VectorCurveSource.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellNewAssetDialogs.h>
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
    auto row = CurveRow::FindOrMake(args);
    if (!row) {
        return Cell::Failure(row.Error());
    }

    auto cell = SharedPtr<CurveCell>::TryMake(args.allocator, args.allocator, args.ui.shaper,
                                              row.Value()->Binding());
    if (!cell) {
        return Cell::Failure(cell.Error());
    }

    if (auto built = cell.Value()->Initialize(args); !built) {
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

// 셸이 없는 보기(시험, 헤드리스)에서는 null이다. 그때 만들기 단추가 꺼진다.
Result<SharedPtr<NewAssetDialogs>> MakeDialogs(const InspectorValueArgs& args) noexcept {
    using Dialogs = Result<SharedPtr<NewAssetDialogs>>;
    const InspectorAssetContext context = args.handle.AssetContext();
    if (context.assets == nullptr || context.browsing == nullptr) {
        return Dialogs::Success({});
    }

    // 보기를 닫아도 대화상자는 남을 수 있어서 에셋 세션의 allocator를 쓴다.
    Allocator& allocator = context.assets->Packages().Registry().ObjectAllocator();
    auto made = SharedPtr<ShellNewAssetDialogs>::TryMake(allocator, allocator, *context.browsing,
                                                         args.ui.shaper, args.ui.platform);
    return made ? Dialogs::Success(made.Value()) : Dialogs::Failure(made.Error());
}

Result<InspectorValueCell> MakeExternalCurveCell(const InspectorValueArgs& args) noexcept {
    using Cell = Result<InspectorValueCell>;
    auto dialogs = MakeDialogs(args);
    if (!dialogs) {
        return Cell::Failure(dialogs.Error());
    }

    auto cell = SharedPtr<ExternalCurveCell>::TryMake(args.allocator, args.allocator);
    if (!cell) {
        return Cell::Failure(cell.Error());
    }

    if (auto built = cell.Value()->Initialize(args, Move(dialogs.Value())); !built) {
        return Cell::Failure(built.Error());
    }

    // 단추를 누른 뒤에는 초점이 이 칸에 있다. 그때도 켜짐이 새 값을 따른다.
    return Cell::Success({.element = cell.Value(),
                          .sync = InspectorValueSync::CreateLambda(
                              [](ui::Element& element, const InspectorValueArgs& shown) noexcept {
                                  auto* external = ui::ElementCast<ExternalCurveCell>(&element);
                                  return external != nullptr
                                             ? external->Show(shown)
                                             : Result<void>::Failure(ErrorCode::TypeMismatch);
                              }),
                          .syncsWhileFocused = true});
}

// 원천 형식 schema의 외부 곡선 참조 필드의 ID다.
Guid ExternalCurveField(const TypeSchema& schema) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) == ExternalCurveMember) {
            return field.id;
        }
    }

    return {};
}

struct CurveSourceEntry {
    TypeId type{};
    Guid externalField{};
};

template <class Source>
CurveSourceEntry EntryOf() noexcept {
    return {.type = GeneratedType<Source>::Id(),
            .externalField = ExternalCurveField(GeneratedType<Source>::Schema())};
}

} // namespace

Result<void> RegisterCurveCells(InspectorValueEditors& editors) noexcept {
    const CurveSourceEntry sources[] = {EntryOf<FloatCurveSource>(), EntryOf<VectorCurveSource>(),
                                        EntryOf<ColorCurveSource>()};
    for (const CurveSourceEntry& source : sources) {
        auto registered = editors.RegisterStruct(source.type, CurveCellOwner, &MakeCurveCell,
                                                 {.valueWidth = CurveCellWidth});
        if (registered) {
            registered =
                editors.RegisterField(source.externalField, CurveCellOwner, &MakeExternalCurveCell);
        }

        if (!registered) {
            (void)editors.UnregisterOwner(CurveCellOwner);
            return registered;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
