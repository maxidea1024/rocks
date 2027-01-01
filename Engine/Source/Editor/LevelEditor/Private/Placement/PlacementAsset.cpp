#include "PlacementAsset.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>

// 배치 목록의 에셋 항목이다(Docs/Design/RocksStrata 36.3절 25).
namespace rocks::editor {

namespace {

constexpr StringView PlacementAssetPrefix = "asset:";

} // namespace

StringView PlacementAsset::Name() const noexcept {
    const StringView view = path.View();
    usize start = 0;
    for (usize index = 0; index < view.ByteCount(); ++index) {
        if (view.Data()[index] == '/') {
            start = index + 1;
        }
    }

    return view.SliceBytes(start, view.ByteCount() - start);
}

Result<void> FindPlacementAsset(const LevelEditorMenuContext& context, AssetId id,
                                PlacementAsset& out) noexcept {
    if (context.assets == nullptr || !context.assets->IsOpen() || context.kinds == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto entry = context.assets->Service().Index().FindById(id);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    const TypeId type = entry.Value()->type;
    const AssetPlacement* placement = context.kinds->Placement(type);
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto copied = out.path.TryAssign(entry.Value()->path.View()); !copied) {
        return copied;
    }

    out.actor = placement->actor;
    out.rootField = placement->rootField;
    out.isActorField = placement->isActorField;
    const AssetKindDesc* kind = context.kinds->Find(type);
    out.icon = kind != nullptr ? kind->icon : ui::VectorImageKey{};
    return Result<void>::Success();
}

bool IsPlacementAssetName(StringView name) noexcept {
    return name.StartsWith(PlacementAssetPrefix);
}

Result<void> MakePlacementAssetName(AssetId id, String& out) noexcept {
    auto made = TryFormat(out.GetAllocator(), "{}{}", PlacementAssetPrefix, id.value);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    out = Move(made.Value());
    return Result<void>::Success();
}

Result<AssetId> ParsePlacementAssetName(StringView name) noexcept {
    if (!IsPlacementAssetName(name)) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    const usize prefix = PlacementAssetPrefix.ByteCount();
    return AssetId::TryParse(name.SliceBytes(prefix, name.ByteCount() - prefix));
}

} // namespace rocks::editor
