// edit layer의 알파 끌기(Docs/Design/Terrain 8.11.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainEditLayerAlphaDrag.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/TerrainAllocator.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView AlphaDragTitle("Set Layer Alpha");

// 명령이 하지 못한 까닭이다. 까닭만 있고 오류가 없는 거부도 있다.
ErrorCode AlphaDragError(const editor::CommandResult& result) noexcept {
    return result.error != ErrorCode::None ? result.error : ErrorCode::Busy;
}

FieldValue AlphaDragValue(float value) noexcept {
    FieldValue field(TerrainAllocator());
    field.kind = ValueKind::Float32;
    field.float32 = value;
    return field;
}

} // namespace

TerrainEditLayerAlphaDrag::~TerrainEditLayerAlphaDrag() {
    (void)End();
}

Result<void> TerrainEditLayerAlphaDrag::Begin(ObjectHandle layer,
                                              TerrainToolTargetType type) noexcept {
    if (IsActive()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (type == TerrainToolTargetType::Visibility) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    World* world = levels_.GetWorld();
    const editor::WorldDocument* document = levels_.Document();
    if (world == nullptr || document == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto start = world->With<TerrainEditLayer>(
        layer, [type](TerrainEditLayer& value) noexcept { return value.AlphaForTargetType(type); });
    if (!start) {
        return Result<void>::Failure(start.Error());
    }

    auto kind = world->Objects().AcquireType(world->Access(), layer);
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    PropertyPathBuffer path;
    const StringView field =
        type == TerrainToolTargetType::Heightmap ? StringView("heightAlpha") : "weightAlpha";
    if (auto parsed = ParsePropertyPath(kind.Value(), field, path); !parsed) {
        return parsed;
    }

    const editor::CommandResult begun = levels_.Commands().BeginInteractive(
        {.document = document->Id()}, Span<const ObjectHandle>(&layer, 1), path.View(),
        AlphaDragTitle);
    if (!begun.IsSuccess()) {
        return Result<void>::Failure(AlphaDragError(begun));
    }

    document_ = document->Id();
    transaction_ = begun.transactionId;
    type_ = type;
    start_ = start.Value();
    value_ = start_;
    hasWarned_ = false;
    return Result<void>::Success();
}

void TerrainEditLayerAlphaDrag::Drag(float value) noexcept {
    if (!IsActive() || !math::IsFinite(value)) {
        return;
    }

    const Interval<float> range = TerrainEditLayer::AlphaRange(type_);
    const float next = math::Clamp(value, range.min, range.max);
    if (next == value_) {
        return;
    }

    const editor::CommandResult moved =
        levels_.Commands().UpdateInteractive(Header(), AlphaDragValue(next));
    if (moved.IsSuccess()) {
        value_ = next;
    } else if (!ForgetIfGone(moved) && !hasWarned_) {
        // 거부는 끌기 내내 이어진다. 움직일 때마다 적지 않는다.
        hasWarned_ = true;
        Log::Warning(LogTerrainEditor, "The alpha of an edit layer could not be dragged: {Error}",
                     ErrorCodeName(AlphaDragError(moved)));
    }
}

Result<bool> TerrainEditLayerAlphaDrag::End() noexcept {
    if (!IsActive()) {
        return Result<bool>::Success(false);
    }

    isEnding_ = true;
    bool changed = value_ != start_;
    editor::EditCommands& commands = levels_.Commands();
    const editor::CommandResult ended =
        changed ? commands.CommitInteractive(Header(), AlphaDragValue(value_))
                : commands.CancelInteractive(Header());
    ErrorCode failure = ErrorCode::None;
    if (!ended.IsSuccess() && ForgetIfGone(ended)) {
        changed = false;
    } else if (!ended.IsSuccess()) {
        // 확정하지 못한 끌기는 남아 다른 편집을 모두 막는다.
        if (commands.CancelInteractive(Header()).IsSuccess()) {
            failure = AlphaDragError(ended);
        } else {
            // 끌기는 이미 닫혔고 마지막에 쓴 값과 undo가 남았다.
            Log::Warning(LogTerrainEditor,
                         "The alpha of an edit layer kept its last dragged value: {Error}",
                         ErrorCodeName(AlphaDragError(ended)));
        }
    }

    transaction_ = 0;
    isEnding_ = false;
    return failure == ErrorCode::None ? Result<bool>::Success(changed)
                                      : Result<bool>::Failure(failure);
}

void TerrainEditLayerAlphaDrag::Cancel() noexcept {
    value_ = start_;
    (void)End();
}

void TerrainEditLayerAlphaDrag::OnTransactionEnded(uint64 id) noexcept {
    if (!isEnding_ && transaction_ == id) {
        transaction_ = 0;
    }
}

editor::CommandHeader TerrainEditLayerAlphaDrag::Header() const noexcept {
    return {.document = document_, .transactionId = transaction_};
}

bool TerrainEditLayerAlphaDrag::ForgetIfGone(const editor::CommandResult& result) noexcept {
    const bool isGone = result.issue == editor::CommandIssue::TransactionMismatch ||
                        result.issue == editor::CommandIssue::UnknownDocument;
    if (isGone) {
        transaction_ = 0;
    }

    return isGone;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
