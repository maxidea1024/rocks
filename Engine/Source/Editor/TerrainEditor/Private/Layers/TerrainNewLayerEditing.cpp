// New 도구의 칠 layer 줄(Docs/Design/Terrain 8.10.6절 TN8e3).
#include "TerrainNewLayerEditing.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditText.h"
#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolPreferences.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainLayerEntry.h"
#include "TerrainLayerInfoAssets.h"
#include "TerrainLayerList.h"
#include "TerrainPaintLayerEditing.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/Tools/TerrainNewLayerChange.h>
#include <TerrainEditor/Tools/TerrainNewLayerSettings.h>
#include <TerrainEditor/Tools/TerrainNewLayerValues.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/World/TerrainTargetLayerRefusal.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView NewLayerAssignTitle("Assigning Asset to Target Layer");
constexpr StringView NewLayerCreateInfoTitle("Creating New Terrain Layer");
constexpr StringView NewLayerAutoFillTitle("Auto-Fill Target Layer Assets");
constexpr StringView NewLayerFileTitle("Choose Layer File");
constexpr StringView NewLayerResetTitle("Reset Target Layer");

// layerInfo를 rows나 changes 가운데 하나가 쓰는지다.
bool NewLayerIsUsed(const Array<TerrainNewLayer>& rows, const Array<TerrainNewLayerChange>& changes,
                    const AssetId& layerInfo) noexcept {
    for (const TerrainNewLayer& row : rows) {
        if (row.layerInfo == layerInfo) {
            return true;
        }
    }

    for (const TerrainNewLayerChange& change : changes) {
        if (change.values.layerInfo == layerInfo) {
            return true;
        }
    }

    return false;
}

const TerrainNewLayer* NewLayerFind(const Array<TerrainNewLayer>& rows, StringView layer) noexcept {
    for (const TerrainNewLayer& row : rows) {
        if (EqualsIgnoringAsciiCase(row.text.View(), layer)) {
            return &row;
        }
    }

    return nullptr;
}

} // namespace

TerrainNewLayerEditing::TerrainNewLayerEditing(const TerrainToolTarget& target,
                                               TerrainToolDocument& document,
                                               const TerrainToolPreferences& preferences,
                                               TerrainEditorWorldService& service,
                                               editor::EditorAssetSession* assets,
                                               const TerrainPaintLayerEditing& folder,
                                               Delegate<void()>&& onEnded) noexcept
    : target_(target), document_(document), preferences_(preferences), service_(service),
      assets_(assets), folder_(folder), materialLayers_(target, service), ended_(Move(onEnded)) {
}

// --- 읽기

bool TerrainNewLayerEditing::HasAssets() const noexcept {
    return assets_ != nullptr && assets_->IsOpen();
}

Result<AssetId> TerrainNewLayerEditing::ReadMaterial() const noexcept {
    auto borrow = document_.Read();
    if (!borrow) {
        return Result<AssetId>::Failure(borrow.Error());
    }

    auto settings = borrow.Value().Get();
    return settings ? Result<AssetId>::Success(settings.Value()->material.asset)
                    : Result<AssetId>::Failure(settings.Error());
}

Result<void> TerrainNewLayerEditing::Collect(Array<TerrainNewLayer>& out) noexcept {
    out.Clear();
    auto material = ReadMaterial();
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    const AssetId& chosen = material.Value();
    auto names = materialLayers_.NamesOf(Span<const AssetId>(&chosen, chosen.IsNull() ? 0u : 1u));
    if (!names) {
        return Result<void>::Failure(names.Error());
    }

    Array<TerrainNewLayer> rows(TerrainAllocator());
    Result<void> read = rows.TryReserve(names.Value().Size());
    for (const Name name : names.Value()) {
        if (!read) {
            return read;
        }

        // NamesOf가 이름 pool이 있음을 보았다.
        auto lease = target_.GetWorld().Objects().Names()->Acquire(name);
        TerrainNewLayer row;
        row.name = name;
        read =
            lease ? row.text.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
        (void)rows.TryPushBack(Move(row)); // 자리를 확보했다
    }

    if (read) {
        read = ReadValues(rows);
    }

    if (read) {
        out = Move(rows);
    }

    return read;
}

Result<void> TerrainNewLayerEditing::ReadValues(Array<TerrainNewLayer>& rows) const noexcept {
    auto borrow = document_.Read();
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto settings = borrow.Value().Get();
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    for (TerrainNewLayer& row : rows) {
        const TerrainNewLayerValues values =
            TerrainNewLayerValues::Of(settings.Value()->FindNewLayer(row.text.View()));
        if (auto copied = row.file.TryAssign(values.file); !copied) {
            return copied;
        }

        // 에셋 세션이 없으면(시험) 지워졌는지 알 수 없다.
        const bool exists =
            !HasAssets() || TerrainLayerInfoAssets(*assets_, preferences_.ProjectSettings())
                                .Exists(values.layerInfo);
        row.layerInfo = !values.layerInfo.IsNull() && exists ? values.layerInfo : AssetId{};
    }

    return Result<void>::Success();
}

Result<void> TerrainNewLayerEditing::ReadEntry(const TerrainNewLayer& layer,
                                               TerrainLayerEntry& out) const noexcept {
    out = {};
    out.layer = layer.name;
    out.layerInfo = layer.layerInfo;
    out.isInMaterial = true;
    auto material = ReadMaterial();
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    out.material = material.Value();
    if (auto named = out.name.TryAssign(layer.text.View()); !named) {
        return named;
    }

    return TerrainLayerList::ReadInfo(target_.GetWorld(), service_, out);
}

bool TerrainNewLayerEditing::CanAssign(StringView layer, const AssetId& asset) const noexcept {
    if (!HasAssets()) {
        return false;
    }

    auto isNamed =
        TerrainLayerInfoAssets(*assets_, preferences_.ProjectSettings()).IsNamed(asset, layer);
    return isNamed && isNamed.Value();
}

bool TerrainNewLayerEditing::HasValue(StringView layer) const noexcept {
    auto borrow = document_.Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    return settings && settings.Value()->FindNewLayer(layer) != nullptr;
}

// --- 명령

bool TerrainNewLayerEditing::Assign(StringView layer, const AssetId& layerInfo) noexcept {
    if (!Begin()) {
        return false;
    }

    if (!layerInfo.IsNull()) {
        Array<TerrainNewLayer> rows(TerrainAllocator());
        const Result<void> read =
            HasAssets() ? Collect(rows) : Result<void>::Failure(ErrorCode::NotReady);
        auto isNamed = read ? TerrainLayerInfoAssets(*assets_, preferences_.ProjectSettings())
                                  .IsNamed(layerInfo, layer)
                            : Result<bool>::Failure(read.Error());
        if (!isNamed) {
            return End(Fail(NewLayerAssignTitle, isNamed.Error(), TerrainLayerFailedText()));
        }

        if (!isNamed.Value()) {
            return End(Refuse(TerrainLayerInfoMismatchText()));
        }

        // 다른 이름으로 넣은 뒤 에셋 안의 이름을 바꾸면 두 줄이 같은 에셋을 쓸 수 있다.
        for (const TerrainNewLayer& row : rows) {
            if (row.layerInfo == layerInfo && !EqualsIgnoringAsciiCase(row.text.View(), layer)) {
                return End(Refuse(
                    TerrainTargetLayerRefusalText(TerrainTargetLayerRefusal::LayerInfoInUse)));
            }
        }
    }

    return End(ChangeRow(NewLayerAssignTitle, layer, [&](TerrainNewLayerValues& values) noexcept {
        values.layerInfo = layerInfo;
    }));
}

AssetId TerrainNewLayerEditing::CreateLayerInfoAt(StringView layer, StringView path) noexcept {
    if (!Begin()) {
        return {};
    }

    Array<TerrainNewLayer> rows(TerrainAllocator());
    Result<void> ready = HasAssets() ? Collect(rows) : Result<void>::Failure(ErrorCode::NotReady);
    const TerrainNewLayer* row = ready ? NewLayerFind(rows, layer) : nullptr;
    if (ready && row == nullptr) {
        ready = Result<void>::Failure(ErrorCode::NotFound);
    } else if (ready && !row->layerInfo.IsNull()) {
        ready = Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto created = ready ? TerrainLayerInfoAssets(*assets_, preferences_.ProjectSettings())
                               .CreateAt(row->text.View(), path)
                         : Result<AssetId>::Failure(ready.Error());
    if (!created) {
        (void)End(Fail(NewLayerCreateInfoTitle, created.Error(), TerrainLayerInfoFailedText()));
        return {};
    }

    const AssetId layerInfo = created.Value();
    const bool changed =
        ChangeRow(NewLayerCreateInfoTitle, layer,
                  [&](TerrainNewLayerValues& values) noexcept { values.layerInfo = layerInfo; });
    return End(changed) ? layerInfo : AssetId{};
}

bool TerrainNewLayerEditing::AutoFill(bool createsMissing) noexcept {
    if (!Begin()) {
        return false;
    }

    String folder(TerrainAllocator());
    Array<TerrainNewLayer> rows(TerrainAllocator());
    Array<TerrainNewLayerChange> changes(TerrainAllocator());
    Result<void> ready =
        HasAssets() ? folder_.ReadFolder(folder) : Result<void>::Failure(ErrorCode::NotReady);
    if (ready) {
        ready = Collect(rows);
    }

    if (ready) {
        ready = changes.TryReserve(rows.Size());
    }

    if (!ready) {
        return End(Fail(NewLayerAutoFillTitle, ready.Error(), TerrainLayerFailedText()));
    }

    const TerrainLayerInfoAssets assets(*assets_, preferences_.ProjectSettings());
    bool hasEmpty = false;
    bool hasFailed = false;
    for (const TerrainNewLayer& row : rows) {
        if (!row.layerInfo.IsNull()) {
            continue;
        }

        hasEmpty = true;
        // 실패는 로그에 남는다.
        auto found = assets.FindOrCreate(row.text.View(), folder.View(), createsMissing);
        // 다른 이름으로 넣은 뒤 에셋 안의 이름을 바꾸면 다른 줄이 쓰는 에셋이 나올 수 있다.
        const bool isUsed =
            found && !found.Value().IsNull() && NewLayerIsUsed(rows, changes, found.Value());
        if (isUsed) {
            Log::Warning(LogTerrainEditor,
                         "Auto-Fill skipped the target layer {Layer}: another target layer "
                         "already uses its layer info",
                         row.text.View());
        }

        hasFailed = hasFailed || !found || isUsed;
        if (found && !found.Value().IsNull() && !isUsed) {
            // 자리를 확보했다. 글은 rows의 것이다.
            (void)changes.TryPushBack(
                {.layer = row.text.View(),
                 .values = {.layerInfo = found.Value(), .file = row.file.View()}});
        }
    }

    if (!changes.IsEmpty()) {
        if (auto set = document_.SetNewLayers(changes.View(), NewLayerAutoFillTitle); !set) {
            return End(Fail(NewLayerAutoFillTitle, set.Error(), TerrainLayerFailedText()));
        }
    }

    if (hasFailed) {
        (void)Refuse(TerrainAutoFillPartialText());
    } else if (changes.IsEmpty()) {
        notice_ = TerrainEditNotice{.kind = ui::NoticeKind::Info,
                                    .message = hasEmpty ? TerrainAutoFillNothingText(folder.View())
                                                        : TerrainAutoFillAssignedText()};
    }

    return End(!changes.IsEmpty());
}

bool TerrainNewLayerEditing::SetFile(StringView layer, StringView file) noexcept {
    return Begin() &&
           End(ChangeRow(NewLayerFileTitle, layer,
                         [&](TerrainNewLayerValues& values) noexcept { values.file = file; }));
}

bool TerrainNewLayerEditing::Reset(StringView layer) noexcept {
    return Begin() && End(ChangeRow(NewLayerResetTitle, layer,
                                    [](TerrainNewLayerValues& values) noexcept { values = {}; }));
}

template <class Change>
bool TerrainNewLayerEditing::ChangeRow(StringView title, StringView layer,
                                       const Change& change) noexcept {
    // 글은 도구 설정의 것이고, SetNewLayers가 바꾸기 전에 복사한다.
    TerrainNewLayerValues before;
    {
        auto borrow = document_.Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        if (!settings) {
            return Fail(title, settings.Error(), TerrainLayerFailedText());
        }

        before = TerrainNewLayerValues::Of(settings.Value()->FindNewLayer(layer));
    }

    TerrainNewLayerValues values = before;
    change(values);
    if (values == before) {
        return false;
    }

    const TerrainNewLayerChange wanted{.layer = layer, .values = values};
    auto set = document_.SetNewLayers(Span<const TerrainNewLayerChange>(&wanted, 1), title);
    return set || Fail(title, set.Error(), TerrainLayerFailedText());
}

bool TerrainNewLayerEditing::Begin() noexcept {
    notice_ = {};
    // 에셋을 만들기 전에 본다. 그러지 않으면 넣지 못한 에셋이 남는다.
    return !document_.History().IsOpen() || End(Refuse(TerrainLayerBusyText()));
}

bool TerrainNewLayerEditing::End(bool changed) noexcept {
    ended_.ExecuteIfBound();
    return changed;
}

bool TerrainNewLayerEditing::Refuse(Text&& message) noexcept {
    notice_ = TerrainEditNotice{.kind = ui::NoticeKind::Warning, .message = Move(message)};
    return false;
}

bool TerrainNewLayerEditing::Fail(StringView what, ErrorCode error, Text&& message) noexcept {
    Log::Error(LogTerrainEditor, "\"{Title}\" failed for the new terrain: {Error}", what,
               ErrorCodeName(error));
    notice_ = TerrainEditNotice{.kind = ui::NoticeKind::Error, .message = Move(message)};
    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
