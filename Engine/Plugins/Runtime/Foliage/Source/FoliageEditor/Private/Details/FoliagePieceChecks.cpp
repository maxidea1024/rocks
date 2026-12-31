#include "FoliagePieceChecks.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Tools/FoliagePackageTypeOpener.h"
#include "../Types/FoliagePieceUpdate.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>

namespace rocks {

namespace {

bool ContainsType(Span<const AssetId> types, const AssetId& type) noexcept {
    for (const AssetId& each : types) {
        if (each == type) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> FoliagePieceChecks::Follow(const SharedPtr<FoliagePieceRow>& row) noexcept {
    for (const AssetId& type : row->types) {
        bool isKnown = false;
        for (const Check& check : checks_) {
            isKnown = isKnown || check.type == type;
        }

        if (!isKnown) {
            if (auto added = checks_.TryPushBack(Check{.type = type}); !added) {
                return added;
            }
        }
    }

    return rows_.TryPushBack(WeakPtr<FoliagePieceRow>(row));
}

bool FoliagePieceChecks::IsStale(const AssetId& type) const noexcept {
    for (const Check& check : checks_) {
        if (check.type == type) {
            return check.isStale;
        }
    }

    return false;
}

void FoliagePieceChecks::Note(Span<const AssetId> packages) noexcept {
    for (Check& check : checks_) {
        if (packages.IsEmpty() || ContainsType(packages, check.type)) {
            check.needsCheck = true;
        }
    }
}

void FoliagePieceChecks::Reset() noexcept {
    for (Check& check : checks_) {
        check.isStale = false;
        check.needsCheck = true;
    }

    // 단추가 켜지고 꺼지는 것도 레벨을 따른다.
    RefreshRows();
}

void FoliagePieceChecks::Run(const Editors& editors) noexcept {
    DropUnused();
    if (checks_.IsEmpty() || editors.packages == nullptr || editors.assetHistory == nullptr ||
        editors.assetHistory->IsOpen()) {
        // 열린 편집의 값은 아직 정해지지 않았다.
        return;
    }

    if (!(editors.scripts == program_)) {
        program_ = editors.scripts;
        Note({});
    }

    for (usize index = 0; index < checks_.Size(); ++index) {
        if (checks_[index].needsCheck) {
            CheckOne(editors, index);
        }
    }
}

void FoliagePieceChecks::CheckOne(const Editors& editors, usize index) noexcept {
    Check& check = checks_[index];
    check.needsCheck = false;
    FoliagePackageTypeOpener opener(*editors.packages);
    // 닫은 타입은 다시 열지 않는다.
    const auto source = editors.packages->Find(check.type) != nullptr
                            ? opener.Open(check.type)
                            : Result<FoliageOpenType>::Failure(ErrorCode::NotFound);
    if (!source) {
        return;
    }

    const auto isStale = AreFoliagePiecesStale(editors.world, *editors.packages, source.Value());
    if (!isStale) {
        Log::Warning(LogFoliageEditor,
                     "The meshes of foliage type {Type} could not be compared with its actor "
                     "class: {Error}",
                     check.type, ErrorCodeName(isStale.Error()));
    }

    usize pieceCount = 0;
    (void)WithOpenFoliageType<FoliageTypeActor>(source.Value(),
                                                [&pieceCount](const FoliageTypeActor& type) {
                                                    pieceCount = type.pieces.Size();
                                                    return Result<void>::Success();
                                                });
    const bool now = isStale && isStale.Value();
    const bool isChanged =
        now != check.isStale || (check.pieceCount && *check.pieceCount != pieceCount);
    check.isStale = now;
    check.pieceCount = pieceCount;
    if (isChanged) {
        RefreshRows(check.type);
    }
}

void FoliagePieceChecks::Release() noexcept {
    for (const WeakPtr<FoliagePieceRow>& each : rows_) {
        if (const SharedPtr<FoliagePieceRow> row = each.Lock(); row) {
            row->service = nullptr;
        }
    }

    rows_.Clear();
    checks_.Clear();
}

void FoliagePieceChecks::DropUnused() noexcept {
    for (usize index = rows_.Size(); index-- > 0;) {
        if (!rows_[index].Lock()) {
            (void)rows_.TryRemoveAt(index);
        }
    }

    for (usize index = checks_.Size(); index-- > 0;) {
        bool isUsed = false;
        for (const WeakPtr<FoliagePieceRow>& each : rows_) {
            const SharedPtr<FoliagePieceRow> row = each.Lock();
            isUsed = isUsed || (row && ContainsType(row->types.View(), checks_[index].type));
        }

        if (!isUsed) {
            (void)checks_.TryRemoveAt(index);
        }
    }
}

void FoliagePieceChecks::RefreshRows(AssetId type) noexcept {
    // 그사이 더해진 줄은 이미 새것이다.
    const usize count = rows_.Size();
    for (usize index = 0; index < count; ++index) {
        const SharedPtr<FoliagePieceRow> row = rows_[index].Lock();
        if (row && (type.IsNull() || ContainsType(row->types.View(), type))) {
            row->refresh.Request();
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
