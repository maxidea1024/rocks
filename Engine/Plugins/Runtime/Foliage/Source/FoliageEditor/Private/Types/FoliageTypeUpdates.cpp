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

// type의 자리다. 없으면 entries의 크기다.
template <class Entry>
usize IndexOf(const Array<Entry>& entries, const AssetId& type) noexcept {
    usize index = 0;
    while (index < entries.Size() && !(entries[index].type == type)) {
        ++index;
    }

    return index;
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

Optional<FoliageActorTraits> FoliageTypeUpdates::Read(EditorPackageSet& packages,
                                                      const AssetId& type) noexcept {
    // 닫은 것은 다시 열지 않는다.
    if (packages.Find(type) == nullptr) {
        return {};
    }

    FoliagePackageTypeOpener opener(packages);
    auto source = opener.Open(type);
    if (!source) {
        return {};
    }

    Optional<FoliageActorTraits> traits;
    ObjectAccessScope scope(source.Value().registry->OwnerAccess());
    // 다른 에셋이면 실패하고 빈 채로 남는다.
    (void)WithOpenFoliageType<FoliageTypeActor>(source.Value(),
                                                [&traits](const FoliageTypeActor& value) noexcept {
                                                    traits.Emplace(FoliageActorTraits::Of(value));
                                                    return Result<void>::Success();
                                                });
    return traits;
}

void FoliageTypeUpdates::Note(Span<const AssetId> packages, const Change& change) noexcept {
    if (packages.IsEmpty()) {
        baselines_.Clear();
        needsScan_ = true;
        return;
    }

    for (const AssetId& type : packages) {
        if (change.cause == editor::PackagesChangeCause::Unknown) {
            // 닫거나 다시 읽었다. 새 값을 기준으로 삼는다.
            if (const usize at = IndexOf(baselines_, type); at < baselines_.Size()) {
                (void)baselines_.TryRemoveAt(at);
            }

            needsScan_ = true;
        } else if (change.packages != nullptr) {
            NoteOne(type, change);
        }
    }
}

void FoliageTypeUpdates::NoteOne(const AssetId& type, const Change& change) noexcept {
    const Optional<FoliageActorTraits> now = Read(*change.packages, type);
    if (!now) {
        return;
    }

    const usize known = IndexOf(baselines_, type);
    const bool isSettled = known < baselines_.Size() && baselines_[known].traits == *now;
    const bool isEdited = change.cause == editor::PackagesChangeCause::Edited;
    if (const usize at = IndexOf(edits_, type); at < edits_.Size()) {
        Edit& edit = edits_[at];
        if (isSettled) {
            // 처리하기 전에 되돌아왔다.
            (void)edits_.TryRemoveAt(at);
        } else if (!(edit.traits == *now)) {
            edit.traits = *now;
            edit.isLevelEditable = isEdited ? change.isLevelEditable : edit.isLevelEditable;
        }

        return;
    }

    if (isSettled) {
        return;
    }

    if (!isEdited) {
        SetBaseline(type, *now);
        return;
    }

    // 적어 둔 값이 없으면 연 프레임에 고친 것이다. 바뀐 것으로 본다.
    if (auto added = edits_.TryPushBack(Edit{type, *now, change.isLevelEditable}); !added) {
        Log::Warning(LogFoliageEditor, "The change of foliage type {Type} could not be followed",
                     type);
    }
}

void FoliageTypeUpdates::SetBaseline(const AssetId& type,
                                     const FoliageActorTraits& traits) noexcept {
    if (const usize at = IndexOf(baselines_, type); at < baselines_.Size()) {
        baselines_[at].traits = traits;
    } else if (!baselines_.TryPushBack(Baseline{type, traits})) {
        needsScan_ = true;
    }
}

void FoliageTypeUpdates::Scan(EditorPackageSet& packages) noexcept {
    if (!needsScan_ && scannedCount_ == packages.Count()) {
        return;
    }

    needsScan_ = false;
    scannedCount_ = packages.Count();
    for (usize index = baselines_.Size(); index-- > 0;) {
        if (packages.Find(baselines_[index].type) == nullptr) {
            (void)baselines_.TryRemoveAt(index);
        }
    }

    for (usize index = 0; index < packages.Count(); ++index) {
        const AssetId type = packages.At(index).id;
        if (IndexOf(baselines_, type) < baselines_.Size() ||
            IndexOf(edits_, type) < edits_.Size()) {
            continue;
        }

        if (const Optional<FoliageActorTraits> traits = Read(packages, type); traits) {
            SetBaseline(type, *traits);
        }
    }
}

void FoliageTypeUpdates::Run(const Editors& editors) noexcept {
    // 열린 편집의 값은 아직 정해지지 않았다.
    if (editors.packages == nullptr || editors.assetHistory == nullptr ||
        editors.assetHistory->IsOpen()) {
        return;
    }

    Scan(*editors.packages);
    if (edits_.IsEmpty() || editors.levelHistory.IsOpen()) {
        return;
    }

    // 처리하는 동안 온 알림은 다음 몫이다.
    const Array<Edit> edits = Move(edits_);
    edits_ = Array<Edit>(FoliageAllocator());
    for (const Edit& edit : edits) {
        if (const Optional<FoliageActorTraits> now = Read(*editors.packages, edit.type); now) {
            SetBaseline(edit.type, *now);
            // 클래스를 아직 고르지 않았으면 맞출 것이 없다.
            if (!(now->actorClass == TypeId{})) {
                Update(editors, edit);
            }
        }
    }
}

void FoliageTypeUpdates::Update(const Editors& editors, const Edit& edit) noexcept {
    const AssetId& type = edit.type;
    FoliagePackageTypeOpener opener(*editors.packages);
    auto source = opener.Open(type);
    if (!source) {
        return;
    }

    auto stored = UpdateFoliagePieces(editors.world, *editors.packages, *editors.assetHistory,
                                      Span<const FoliageOpenType>(&source.Value(), 1));
    if (!stored) {
        Log::Warning(LogFoliageEditor,
                     "The meshes of foliage type {Type} could not be updated: {Error}", type,
                     ErrorCodeName(stored.Error()));
    }

    if (!editors.isLevelEditable || !edit.isLevelEditable) {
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
