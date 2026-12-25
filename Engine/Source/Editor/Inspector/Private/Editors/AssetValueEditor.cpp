#include "DefaultValueEditors.h"
#include "InspectorAssetLine.h"
#include "InspectorAssetMenu.h"

#include <Inspector/InspectorAssetReferenceCell.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>

// 에셋 참조 값 칸이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5·6, 33.13절 5 — UE
// SPropertyEditorAsset의 에셋 모양: 메뉴 콤보(SPropertyMenuAssetPicker), Use Selected Asset, Browse
// to Asset). AssetId·Soft 값과 에셋 문서의 객체 참조(고르면 그 에셋을 열어 대표 객체 handle을
// 쓴다)가 같은 모양이다. 줄은 공개 에셋 칸(29장 ST6d5)과 같이 쓴다.
namespace rocks::editor {

namespace {

// menu를 보이는 에셋 칸이다(다시 보이기는 칸 Refresh).
Result<InspectorValueCell> MakeCell(const InspectorValueArgs& args,
                                    const Result<SharedPtr<InspectorAssetMenu>>& menu) noexcept {
    if (!menu) {
        return Result<InspectorValueCell>::Failure(menu.Error());
    }

    auto line =
        InspectorAssetLine::Make(args.allocator, menu.Value(), args.ui.shaper, args.ui.fontSize);
    if (!line) {
        return Result<InspectorValueCell>::Failure(line.Error());
    }

    const auto sync = [](ui::Element& element, const InspectorValueArgs&) noexcept {
        auto* shown = ui::ElementCast<InspectorAssetLine>(&element);
        return shown != nullptr ? shown->Refresh() : Result<void>::Failure(ErrorCode::TypeMismatch);
    };
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = line.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

// 필드 행 에셋 칸이다.
Result<InspectorValueCell> MakeAssetCell(const InspectorValueArgs& args) noexcept {
    return MakeCell(args, InspectorAssetMenu::ForField(args.allocator, args.handle,
                                                       args.ui.platform, args.item.readOnly));
}

} // namespace

Result<InspectorValueCell>
MakeAssetReferenceCell(const InspectorValueArgs& args,
                       const InspectorAssetReferenceArgs& reference) noexcept {
    return MakeCell(
        args, InspectorAssetMenu::ForStruct(args.allocator, args.handle, args.ui.platform,
                                            args.item.readOnly || reference.readOnly, reference));
}

Result<InspectorValueCell> MakeAssetValue(const InspectorValueArgs& args) noexcept {
    return MakeAssetCell(args);
}

Result<InspectorValueCell> MakeAssetObjectValue(const InspectorValueArgs& args) noexcept {
    return MakeAssetCell(args);
}

} // namespace rocks::editor
