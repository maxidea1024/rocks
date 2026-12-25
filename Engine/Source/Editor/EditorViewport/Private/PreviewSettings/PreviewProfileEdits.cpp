#include "PreviewProfileEdits.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorViewport/AssetPreviewSettings.generated.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/PreviewRigState.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <SettingsEditor/SettingsSectionEditing.h>
#include <SettingsEditor/SettingsSectionObject.generated.h>
#include <SettingsEditor/SettingsSectionObject.h>

namespace rocks::editor {

namespace {

// 고치는 필드의 도구 이름이다.
constexpr StringView PreviewSectionValueField = "value";
constexpr StringView PreviewProfilesField = "profiles";
constexpr StringView PreviewSelectedField = "selectedProfile";
constexpr StringView PreviewProfileNameField = "name";
constexpr StringView PreviewLightPitchField = "directionalLightPitch";
constexpr StringView PreviewLightYawField = "directionalLightYaw";
constexpr StringView PreviewSkyRotationField = "skyRotation";
constexpr StringView PreviewShowEnvironmentField = "showEnvironment";
constexpr StringView PreviewShowFloorField = "showFloor";
constexpr StringView PreviewPostProcessingField = "postProcessing";

// Transaction 제목이다(UE와 같다).
constexpr StringView AddProfileTitle = "Adding Preview Scene Profile";
constexpr StringView CloneProfileTitle = "Cloning Preview Scene Profile";
constexpr StringView SelectProfileTitle = "Select Preview Scene Profile";
// viewport의 조명 조작이다(UE는 기록하지 않는다).
constexpr StringView ChangeRigTitle = "Change Preview Lighting";

// schema에서 도구 이름이 tool인 필드의 ID다(생성 스키마라 늘 있다 — 없으면 빈 ID이고 명령이
// UnknownField로 거절한다).
Guid PreviewFieldId(const TypeSchema& schema, StringView tool) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) == tool) {
            return field.id;
        }
    }

    return {};
}

} // namespace

const AssetPreviewSettings* PreviewProfileEdits::Value() noexcept {
    return static_cast<const AssetPreviewSettings*>(editing_.Value());
}

Result<const AssetPreviewSettings*> PreviewProfileEdits::Writable() noexcept {
    using Read = Result<const AssetPreviewSettings*>;
    if (!editing_.CanWrite()) {
        return Read::Failure(ErrorCode::PermissionDenied);
    }

    const AssetPreviewSettings* value = Value();
    return value != nullptr ? Read::Success(value) : Read::Failure(ErrorCode::NotReady);
}

Result<void> PreviewProfileEdits::Add() noexcept {
    return Append(AddProfileTitle, nullptr);
}

Result<void> PreviewProfileEdits::Clone(usize source) noexcept {
    return Append(CloneProfileTitle, &source);
}

Result<void> PreviewProfileEdits::Remove(usize index) noexcept {
    auto settings = Writable();
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    const Array<AssetPreviewProfile>& profiles = settings.Value()->profiles;
    if (index >= profiles.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto title =
        TryFormat(allocator_, "Remove Preview Scene Profile ({})", profiles[index].name.View());
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    return Transact(title.Value().View(), [this, index](uint64 transaction) noexcept {
        return RemoveInside(transaction, index);
    });
}

Result<void> PreviewProfileEdits::Select(usize index) noexcept {
    auto settings = Writable();
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    if (index >= settings.Value()->profiles.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (settings.Value()->selectedProfile == static_cast<int32>(index)) {
        return Result<void>::Success();
    }

    return Transact(SelectProfileTitle, [this, index](uint64 transaction) noexcept {
        return SetSelected(transaction, index);
    });
}

Result<void> PreviewProfileEdits::SetRig(const PreviewRigState& rig) noexcept {
    auto settings = Writable();
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    const AssetPreviewProfile* profile = SelectedPreviewProfile(settings.Value());
    if (profile == nullptr) {
        return Result<void>::Success();
    }

    const usize index = static_cast<usize>(profile - settings.Value()->profiles.Data());
    // 쓰는 동안 profile이 바뀌므로 먼저 견준다.
    // 범위 밖의 각을 적은 프로필도 장면에서는 맞춘 값이다. 사용자가 돌리지 않은 각은 쓰지 않는다.
    const PreviewRigState now = NormalizePreviewRig(rig);
    const PreviewRigState old = PreviewRigOf(*profile);
    if (IsSamePreviewRig(now, old)) {
        return Result<void>::Success();
    }

    const float pitch = static_cast<float>(now.lightPitch);
    const float yaw = static_cast<float>(now.lightYaw);
    const float sky = static_cast<float>(now.skyRotation);
    const bool setsPitch = static_cast<float>(old.lightPitch) != pitch;
    const bool setsYaw = static_cast<float>(old.lightYaw) != yaw;
    const bool setsSky = static_cast<float>(old.skyRotation) != sky;
    const bool setsEnvironment = old.showEnvironment != now.showEnvironment;
    const bool setsFloor = old.showFloor != now.showFloor;
    const bool setsPostProcessing = old.postProcessing != now.postProcessing;

    return Transact(ChangeRigTitle, [&](uint64 transaction) noexcept {
        Result<void> set = Result<void>::Success();
        if (setsPitch) {
            set = SetNumber(transaction, index, PreviewLightPitchField, pitch);
        }

        if (set && setsYaw) {
            set = SetNumber(transaction, index, PreviewLightYawField, yaw);
        }

        if (set && setsSky) {
            set = SetNumber(transaction, index, PreviewSkyRotationField, sky);
        }

        if (set && setsEnvironment) {
            set = SetFlag(transaction, index, PreviewShowEnvironmentField, now.showEnvironment);
        }

        if (set && setsFloor) {
            set = SetFlag(transaction, index, PreviewShowFloorField, now.showFloor);
        }

        if (set && setsPostProcessing) {
            set = SetFlag(transaction, index, PreviewPostProcessingField, now.postProcessing);
        }

        return set;
    });
}

Result<String>
PreviewProfileEdits::UniqueName(const AssetPreviewSettings& settings) const noexcept {
    // 프로필 수만큼 겹쳐도 그다음 번호는 빈다.
    for (usize number = settings.profiles.Size();; ++number) {
        auto name = TryFormat(allocator_, "Profile_{}", number);
        if (!name) {
            return name;
        }

        bool used = false;
        for (const AssetPreviewProfile& profile : settings.profiles) {
            used = used || profile.name.View() == name.Value().View();
        }

        if (!used) {
            return name;
        }
    }
}

Result<void> PreviewProfileEdits::Append(StringView title, const usize* source) noexcept {
    auto settings = Writable();
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    const usize added = settings.Value()->profiles.Size();
    if (source != nullptr && *source >= added) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto name = UniqueName(*settings.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    const StringView view = name.Value().View();
    return Transact(title, [this, added, view, source](uint64 transaction) noexcept {
        return AppendInside(transaction, added, view, source);
    });
}

Result<void> PreviewProfileEdits::AppendInside(uint64 transaction, usize added, StringView name,
                                               const usize* source) noexcept {
    const ObjectHandle targets[] = {editing_.Object()};
    if (auto grown = Finish(editing_.Commands().EditContainer(
            Header(transaction), targets, ProfilesPath().View(), ContainerOp::Add));
        !grown) {
        return grown;
    }

    if (source != nullptr) {
        if (auto copied =
                CopyFields(transaction, GeneratedType<AssetPreviewProfile>::Schema(),
                           ProfilePath(*source), ProfilePath(added), PreviewProfileNameField);
            !copied) {
            return copied;
        }
    }

    if (auto named = SetName(transaction, added, name); !named) {
        return named;
    }

    return SetSelected(transaction, added);
}

Result<void> PreviewProfileEdits::RemoveInside(uint64 transaction, usize index) noexcept {
    const ObjectHandle targets[] = {editing_.Object()};
    if (auto removed = Finish(editing_.Commands().EditContainer(
            Header(transaction), targets, ProfilePath(index).View(), ContainerOp::Delete));
        !removed) {
        return removed;
    }

    return SetSelected(transaction, index > 0 ? index - 1 : 0);
}

Result<void> PreviewProfileEdits::CopyFields(uint64 transaction, const TypeSchema& schema,
                                             const Path& from, const Path& to,
                                             StringView skip) noexcept {
    if (from.count >= MaxPropertyPathSteps || to.count >= MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 꺼진 스위치에 매인 필드(EnableIf)는 명령이 거절한다. 스위치를 모두 켠 채 나머지를 쓰고,
    // 스위치의 제 값은 마지막에 쓴다.
    constexpr CopyStep Steps[] = {CopyStep::TurnOn, CopyStep::Values, CopyStep::Switches};
    for (const CopyStep step : Steps) {
        if (auto copied = CopyFieldsOf(step, transaction, schema, from, to, skip); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> PreviewProfileEdits::CopyFieldsOf(CopyStep step, uint64 transaction,
                                               const TypeSchema& schema, const Path& from,
                                               const Path& to, StringView skip) noexcept {
    TransactionHistory& history = editing_.Document().History();
    const ObjectHandle targets[] = {editing_.Object()};
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> tool = EffectiveToolName(field);
        const bool isSwitch = field.value.kind == ValueKind::Bool;
        if (StringView(tool.Data(), tool.Size()) == skip ||
            isSwitch == (step == CopyStep::Values)) {
            continue;
        }

        Path source = from;
        Path target = to;
        source.steps[source.count++].fieldId = field.id;
        target.steps[target.count++].fieldId = field.id;
        if (field.value.kind == ValueKind::Struct) {
            auto lease =
                history.Registry().Types().AcquireValueType(field.value.type, TypeKind::Struct);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            if (auto copied =
                    CopyFields(transaction, lease.Value().Schema(), source, target, StringView());
                !copied) {
                return copied;
            }

            continue;
        }

        FieldValue value(allocator_);
        if (step == CopyStep::TurnOn) {
            value.kind = ValueKind::Bool;
            value.boolean = true;
        } else if (auto read = PathRead(history.Registry(), history.Access(), targets[0],
                                        source.View(), value);
                   !read) {
            return read;
        }

        if (auto written = Finish(editing_.Commands().SetProperty(Header(transaction), targets,
                                                                  target.View(), value));
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> PreviewProfileEdits::SetSelected(uint64 transaction, usize index) noexcept {
    Path path;
    path.steps[0].fieldId =
        PreviewFieldId(GeneratedType<SettingsSectionObject>::Schema(), PreviewSectionValueField);
    path.steps[1].fieldId =
        PreviewFieldId(GeneratedType<AssetPreviewSettings>::Schema(), PreviewSelectedField);
    path.count = 2;
    FieldValue value(allocator_);
    value.kind = ValueKind::Int32;
    value.signedInteger = static_cast<int64>(index);
    const ObjectHandle targets[] = {editing_.Object()};
    return Finish(
        editing_.Commands().SetProperty(Header(transaction), targets, path.View(), value));
}

Result<void> PreviewProfileEdits::SetName(uint64 transaction, usize index,
                                          StringView name) noexcept {
    FieldValue value(allocator_);
    value.kind = ValueKind::Utf8String;
    if (auto assigned = value.string.TryAssign(name); !assigned) {
        return assigned;
    }

    return SetField(transaction, index, PreviewProfileNameField, value);
}

Result<void> PreviewProfileEdits::SetNumber(uint64 transaction, usize index, StringView field,
                                            float value) noexcept {
    FieldValue written(allocator_);
    written.kind = ValueKind::Float32;
    written.float32 = value;
    return SetField(transaction, index, field, written);
}

Result<void> PreviewProfileEdits::SetFlag(uint64 transaction, usize index, StringView field,
                                          bool value) noexcept {
    FieldValue written(allocator_);
    written.kind = ValueKind::Bool;
    written.boolean = value;
    return SetField(transaction, index, field, written);
}

Result<void> PreviewProfileEdits::SetField(uint64 transaction, usize index, StringView field,
                                           const FieldValue& value) noexcept {
    Path path = ProfilePath(index);
    path.steps[path.count++].fieldId =
        PreviewFieldId(GeneratedType<AssetPreviewProfile>::Schema(), field);
    const ObjectHandle targets[] = {editing_.Object()};
    return Finish(
        editing_.Commands().SetProperty(Header(transaction), targets, path.View(), value));
}

template <class Edit>
Result<void> PreviewProfileEdits::Transact(StringView title, Edit&& edit) noexcept {
    EditCommands& commands = editing_.Commands();
    const CommandResult begun = commands.BeginTransaction(Header(0), title);
    if (!begun.IsSuccess()) {
        return Finish(begun);
    }

    // 실패하면 되돌리고, 되돌리지 못하면 로그를 남기고 닫는다(범위를 열어 두지 않는다).
    Result<void> edited = edit(begun.transactionId);
    CommandResult last = begun;
    if (!edited) {
        last.status = CommandStatus::Failed;
        last.error = edited.Error();
    }

    const CommandResult closed =
        FinishCommandScope(commands, editing_.Document().Id(), begun.transactionId, last,
                           "change the preview profiles");
    // 돌려주는 것은 처음 실패다.
    return edited ? Finish(closed) : Move(edited);
}

CommandHeader PreviewProfileEdits::Header(uint64 transaction) noexcept {
    return {.requestId = ++requests_,
            .document = editing_.Document().Id(),
            .transactionId = transaction};
}

Result<void> PreviewProfileEdits::Finish(const CommandResult& result) noexcept {
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    // 거절에는 원인 오류가 없을 수 있다.
    return Result<void>::Failure(result.error != ErrorCode::None ? result.error
                                                                 : ErrorCode::PermissionDenied);
}

PreviewProfileEdits::Path PreviewProfileEdits::ProfilesPath() noexcept {
    Path path;
    path.steps[0].fieldId =
        PreviewFieldId(GeneratedType<SettingsSectionObject>::Schema(), PreviewSectionValueField);
    path.steps[1].fieldId =
        PreviewFieldId(GeneratedType<AssetPreviewSettings>::Schema(), PreviewProfilesField);
    path.count = 2;
    return path;
}

PreviewProfileEdits::Path PreviewProfileEdits::ProfilePath(usize index) noexcept {
    Path path = ProfilesPath();
    path.steps[1].index = static_cast<uint32>(index);
    path.steps[1].selector = PathSelector::Index;
    return path;
}

} // namespace rocks::editor
