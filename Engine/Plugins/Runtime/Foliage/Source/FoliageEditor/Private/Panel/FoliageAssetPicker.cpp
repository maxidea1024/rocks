#include "FoliageAssetPicker.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Text.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks {

namespace {

// 메뉴 안 고르기의 크기다(UE와 같다).
constexpr Vec2 FoliagePickerSize{384.0f, 500.0f};

} // namespace

Result<void> AddFoliageAssetPicker(ui::MenuBuilder& menu, Allocator& allocator,
                                   editor::ShellAssetBrowsing& browsing, Span<const TypeId> types,
                                   editor::AssetPickerFilter&& filter,
                                   Delegate<void(AssetId)>&& chosen) noexcept {
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    // 람다는 옮기기만 하는 Delegate를 담지 못한다.
    auto kept = SharedPtr<Delegate<void(AssetId)>>::TryMake(allocator, Move(chosen));
    if (!box || !kept) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const auto choose = [call = kept.Value()](Span<const AssetId> assets) noexcept {
        if (!assets.IsEmpty()) {
            // 부르는 동안 고르기와 이 람다가 사라질 수 있다.
            const SharedPtr<Delegate<void(AssetId)>> alive = call;
            const AssetId asset = assets[0];
            alive->ExecuteIfBound(asset);
        }
    };
    auto picker = browsing.MakeAssetPicker(
        {.types = types,
         .filter = Move(filter),
         .selection = editor::AssetPickerSelectionMode::Single,
         .view = editor::AssetPickerViewMode::List,
         .onSelected = editor::AssetPickerCallback::CreateLambda(choose),
         .onConfirmed = editor::AssetPickerCallback::CreateLambda(choose)});
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    auto built = box.Value()->TryAddChild(picker.Value());
    built = built ? box.Value()->SetWidthOverride(FoliagePickerSize.x) : Move(built);
    built = built ? box.Value()->SetHeightOverride(FoliagePickerSize.y) : Move(built);
    if (built) {
        menu.AddWidget(Text(), SharedPtr<ui::Element>(box.Value()));
    }

    return built;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
