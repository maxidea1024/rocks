#include "FoliageTypeUpdates.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Tools/FoliagePackageTypeOpener.h"
#include "../Transactions/FoliageEditorSink.h"
#include "FoliageActorUpdate.h"
#include "FoliagePieceUpdate.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Object/ObjectAccessContext.h>
#include <World/World.h>

namespace rocks {

namespace {

// 있었으면 빼고 참이다.
bool TakeAsset(Array<AssetId>& assets, const AssetId& asset) noexcept {
    for (usize index = 0; index < assets.Size(); ++index) {
        if (assets[index] == asset) {
            (void)assets.TryRemoveAt(index);
            return true;
        }
    }

    return false;
}

// 놓인 식생이 type을 가리키는 참조다. 놓인 것이 없으면 빈 참조다.
Result<SoftObjectRef<FoliageType>> FindPlacedFoliageType(World& world,
                                                         const AssetId& type) noexcept {
    using Out = Result<SoftObjectRef<FoliageType>>;
    SoftObjectRef<FoliageType> found(FoliageAllocator());
    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    if (foliage == nullptr) {
        return Out::Success(Move(found));
    }

    Array<ObjectHandle> cells(FoliageAllocator());
    auto listed = foliage->AppendCells(cells);
    for (usize index = 0; listed && found.IsNull() && index < cells.Size(); ++index) {
        (void)world.With<FoliageCellComponent>(
            cells[index], [&](const FoliageCellComponent& cell) noexcept {
                for (const SoftObjectRef<FoliageType>& each : cell.Types()) {
                    if (listed && found.IsNull() && each.asset == type) {
                        listed = found.TryAssign(each.asset, each.objectPath.View());
                    }
                }
            });
    }

    return listed ? Out::Success(Move(found)) : Out::Failure(listed.Error());
}

} // namespace

void FoliageTypeUpdates::Note(Span<const AssetId> packages,
                              editor::PackagesChangeCause cause) noexcept {
    for (const AssetId& package : packages) {
        if (cause == editor::PackagesChangeCause::Restored) {
            // 고친 것을 처리하기 전에 되돌렸다.
            (void)TakeAsset(edited_, package);
            continue;
        }

        if (cause != editor::PackagesChangeCause::Edited || TakeAsset(settled_, package)) {
            continue;
        }

        (void)TakeAsset(edited_, package);
        if (auto added = edited_.TryPushBack(package); !added) {
            Log::Warning(LogFoliageEditor, "The change of asset {Asset} could not be followed",
                         package);
        }
    }
}

void FoliageTypeUpdates::Run(const Editors& editors) noexcept {
    // 앞의 Run이 적은 것의 알림은 이미 왔다.
    settled_.Clear();
    if (edited_.IsEmpty() || editors.packages == nullptr || editors.assetHistory == nullptr ||
        editors.assetHistory->IsOpen() || editors.levelHistory.IsOpen()) {
        return;
    }

    // 처리하는 동안 온 알림은 다음 몫이다.
    const Array<AssetId> edited = Move(edited_);
    edited_ = Array<AssetId>(FoliageAllocator());
    for (const AssetId& type : edited) {
        Update(editors, type);
    }
}

void FoliageTypeUpdates::Update(const Editors& editors, const AssetId& type) noexcept {
    // 그사이 닫은 것은 다시 열지 않는다.
    if (editors.packages->Find(type) == nullptr) {
        return;
    }

    FoliagePackageTypeOpener opener(*editors.packages);
    auto source = opener.Open(type);
    if (!source) {
        return;
    }

    bool hasClass = false;
    {
        ObjectAccessScope scope(source.Value().registry->OwnerAccess());
        const auto read = WithOpenFoliageType<FoliageTypeActor>(
            source.Value(), [&hasClass](const FoliageTypeActor& value) noexcept {
                hasClass = !value.actorClass.IsNull();
                return Result<void>::Success();
            });
        // 다른 에셋이거나, 클래스를 아직 고르지 않았다.
        if (!read || !hasClass) {
            return;
        }
    }

    auto stored = UpdateFoliagePieces(editors.world, *editors.packages, *editors.assetHistory,
                                      source.Value());
    if (!stored) {
        Log::Warning(LogFoliageEditor,
                     "The meshes of foliage type {Type} could not be updated: {Error}", type,
                     ErrorCodeName(stored.Error()));
    } else if (stored.Value() && !settled_.TryPushBack(type)) {
        // 같은 메시를 한 번 더 뽑을 뿐이다. 다르지 않으므로 적지 않는다.
        return;
    }

    if (!editors.isLevelEditable) {
        return;
    }

    auto placed = FindPlacedFoliageType(editors.world, type);
    if (placed && placed.Value().IsNull()) {
        return;
    }

    FoliageEditorSink sink(editors.levelHistory, editors.world);
    sink.SetLevelEditable(true);
    const auto renewed =
        placed ? UpdateFoliageActors(editors.world, sink, placed.Value(), source.Value())
               : Result<usize>::Failure(placed.Error());
    if (!renewed) {
        Log::Warning(LogFoliageEditor,
                     "The placed actors of foliage type {Type} could not be updated: {Error}", type,
                     ErrorCodeName(renewed.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
