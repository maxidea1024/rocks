#include "MeshModelingToolsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <MeshModelingTools/MeshTool.h>
#include <MeshModelingTools/MeshToolHost.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <Object/ConstructionContext.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>

// 도구 설정 객체를 만들고 지난번 값을 남긴다(Docs/Design/MeshModeling 2.5절 — UE
// UInteractiveToolPropertySet::SaveProperties와 RestoreProperties).
namespace rocks::editor {

void MeshToolSession::SettleEdits(bool keeps) noexcept {
    if (callDepth_ > 0 || active_ == nullptr || leaving_) {
        return;
    }

    // 도구의 한 획이 결과에 들고 기록부가 쉬게 한다.
    LosePress();
    EndGesture();
    Call call(*this);
    host_.SettleEdits(keeps);
}

Result<void> MeshToolSession::EditSetting(StringView field, float value,
                                          StringView title) noexcept {
    const ObjectHandle settings = Settings();
    if (settings.IsNull() || !AcceptsInput()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    TransactionHistory& history = host_.History();
    ObjectRegistry& objects = history.Registry();
    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(objects, history.Access(), settings, field, path);
        !parsed) {
        return parsed;
    }

    auto token = history.BeginToken(title);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    FieldValue written(allocator_);
    written.kind = ValueKind::Float32;
    written.float32 = value;
    editsSetting_ = true;
    auto edited = EditField(objects, history.Access(), Span<const ObjectHandle>(&settings, 1),
                            path.View(), written, EditChangeKind::Committed, EditOrigin::User);
    editsSetting_ = false;
    // 쓴 것이 없으면 빈 Transaction이라 목록에 남지 않는다.
    auto closed = token.Value().End();
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    const ErrorCode error = edited.Value().firstError;
    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    return closed;
}

Result<void> MeshToolSession::MakeSettings(const MeshToolRegistry::Entry& entry,
                                           ActiveTool& active) noexcept {
    if (entry.settings == TypeId{}) {
        return Result<void>::Success();
    }

    // 앞서 쓴 객체가 아직 회수되지 않았을 수 있어 이름을 늘 새로 짓는다.
    StringBuilder<64> name(allocator_);
    if (auto named = name.TryAppendFormat("MeshToolSettings_{}", registry_.nextSettings_); !named) {
        return named;
    }

    ++registry_.nextSettings_;
    if (const Span<const uint8> kept = registry_.SettingsOf(entry.id.View()); !kept.IsEmpty()) {
        auto restored = RestoreSettings(entry.settings, kept, name.View());
        if (restored) {
            active.settings = Move(restored.Value());
            return Result<void>::Success();
        }

        Log::Warning(
            LogMeshModeling,
            "The last settings of the mesh tool {Tool} could not be restored ({Error}); it "
            "starts with the defaults",
            entry.id.View(), ErrorCodeName(restored.Error()));
    }

    ObjectRegistry& objects = host_.History().Registry();
    auto made = objects.NewObject<Object>(objects.OwnerAccess(), entry.settings,
                                          host_.SettingsOuter(), name.View());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    active.settings = Move(made.Value());
    return Result<void>::Success();
}

Result<RootRef<Object>> MeshToolSession::RestoreSettings(TypeId type, Span<const uint8> bytes,
                                                         StringView name) noexcept {
    using Restored = Result<RootRef<Object>>;
    ObjectRegistry& objects = host_.History().Registry();
    const ObjectAccessContext access = objects.OwnerAccess();
    const ObjectHandle outer = host_.SettingsOuter();
    ConstructionContext transaction(objects, access);
    ObjectGraphInput input;
    input.bytes = bytes;
    const StringView names[] = {name};
    if (!outer.IsNull()) {
        auto described = transaction.DescribeOuter(outer);
        if (!described) {
            return Restored::Failure(described.Error());
        }

        input.hasBase = true;
        input.base = described.Value();
        input.baseNames = names;
    }

    ObjectGraphStage stage(allocator_, objects, objects.Types(), access, {});
    if (auto valid = stage.Validate(input); !valid) {
        return Restored::Failure(valid.Error());
    }

    // 같은 id를 다른 설정 class로 다시 등록했을 수 있다.
    auto node = stage.NodeSummary(0);
    if (!node || node.Value().type != type) {
        return Restored::Failure(ErrorCode::TypeMismatch);
    }

    auto done = stage.CreateObjects(transaction, outer);
    if (done) {
        done = stage.ApplyFields(transaction);
    }

    if (done) {
        done = stage.CheckRequired(transaction);
    }

    if (!done) {
        return Restored::Failure(done.Error());
    }

    const ObjectHandle roots[] = {stage.Nodes()[0]};
    RootRef<Object> held[1];
    if (auto committed = transaction.Commit(roots, held); !committed) {
        return Restored::Failure(committed.Error());
    }

    (void)stage.BindEvents();
    return Restored::Success(Move(held[0]));
}

void MeshToolSession::KeepSettings() noexcept {
    const ObjectHandle settings = Settings();
    if (settings.IsNull()) {
        return;
    }

    ObjectRegistry& objects = host_.History().Registry();
    ObjectGraphSaveOptions options;
    // 설정 class는 Transient라 기본 정책이면 빠진다.
    options.unsaveable = UnsaveablePolicy::Keep;
    auto saved =
        SaveObjectGraph(registry_.allocator_, objects, objects.OwnerAccess(), settings, options);
    auto kept = saved ? registry_.KeepSettings(active_->id.View(), Move(saved.Value()))
                      : Result<void>::Failure(saved.Error());
    if (!kept) {
        Log::Warning(LogMeshModeling,
                     "The settings of the mesh tool {Tool} will not be remembered: {Error}",
                     active_->id.View(), ErrorCodeName(kept.Error()));
    }
}

void MeshToolSession::DropSettings(ActiveTool& active) noexcept {
    const ObjectHandle settings = active.settings.Handle();
    if (settings.IsNull()) {
        return;
    }

    active.settings.Reset();
    ObjectRegistry& objects = host_.History().Registry();
    if (auto destroyed = objects.Discard(objects.OwnerAccess(), settings); !destroyed) {
        Log::Warning(LogMeshModeling, "The settings of a mesh tool stay in memory: {Error}",
                     ErrorCodeName(destroyed.Error()));
    }
}

} // namespace rocks::editor
