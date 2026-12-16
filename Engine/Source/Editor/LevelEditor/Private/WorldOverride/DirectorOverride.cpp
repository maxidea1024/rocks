#include "DirectorOverride.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditorDisplayText.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// World Override 메뉴의 Director 후보·읽기·쓰기다(Docs/Design/RocksStrata 41장 41.6절 1 — UE
// LevelEditorActionHelpers GetSelectSettingsClassSubMenu·OnSelectGameModeClassPicked).
namespace rocks::editor {

namespace {

// 쓰는 필드 도구 이름이다(WorldSettings Director 범주 — WorldSettings 3장).
constexpr StringView DirectorOverrideFieldName = "directorOverride";

// 후보 순서다(원문 표시 이름 byte 순, 같으면 TypeId 순 — 결정적, 번역 글자로 정렬하지 않는다).
bool DirectorChoiceBefore(const DirectorClassChoice& left,
                          const DirectorClassChoice& right) noexcept {
    const int order = StringView::CompareBytes(left.displayName.SourcePattern(),
                                               right.displayName.SourcePattern());
    if (order != 0) {
        return order < 0;
    }

    return left.type.high != right.type.high ? left.type.high < right.type.high
                                             : left.type.low < right.type.low;
}

// 고르기 목록에 보일 클래스인지다(UE Class Viewer — Abstract·Deprecated·HiddenInPicker 제외).
bool PickableDirectorClass(const TypeLease& candidate) noexcept {
    const TypeSchema& schema = candidate.Schema();
    if (HasFlag(schema.flags, TypeFlags::Deprecated) ||
        HasFlag(schema.flags, TypeFlags::Abstract)) {
        return false;
    }

    return schema.editor == nullptr ||
           !HasFlag(schema.editor->flags, TypeEditFlags::HiddenInPicker);
}

CommandResult DirectorRejected(const OutlinerEditTarget& target, CommandIssue issue) noexcept {
    CommandResult result;
    result.status = CommandStatus::Rejected;
    result.issue = issue;
    result.revision = target.document != nullptr ? target.document->Revision() : 0;
    return result;
}

} // namespace

Result<void> CollectDirectorClasses(TypeRegistry& types, Array<DirectorClassChoice>& out) noexcept {
    out.Clear();
    Array<TypeVersionEntry> listed(out.GetAllocator());
    if (auto got = types.ListTypeVersions(listed); !got) {
        return got;
    }

    const TypeId base = ObjectTypeIdOf<GameDirector>();
    for (const TypeVersionEntry& entry : listed) {
        if (entry.kind != TypeKind::Class) {
            continue;
        }

        auto lease = types.Acquire(entry.type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const TypeLease& candidate = lease.Value();
        if (!candidate.IsA(base) || !PickableDirectorClass(candidate)) {
            continue;
        }

        auto named = TypeDisplayName(candidate.Schema());
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        DirectorClassChoice choice;
        choice.type = entry.type;
        choice.displayName = Move(named.Value());
        if (auto pushed = out.TryPushBack(Move(choice)); !pushed) {
            return pushed;
        }
    }

    out.Sort(&DirectorChoiceBefore);
    return Result<void>::Success();
}

Result<TypeId> ReadDirectorOverride(World& world) noexcept {
    if (world.WorldSettingsActor().IsNull()) {
        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    return world.WithWorldSettings<WorldSettings>(
        [](WorldSettings& settings) noexcept { return settings.directorOverride.Id(); });
}

CommandResult SetDirectorOverride(const OutlinerEditTarget& target, TypeId type) noexcept {
    if (target.allocator == nullptr || target.world == nullptr || target.document == nullptr ||
        target.commands == nullptr) {
        return DirectorRejected(target, CommandIssue::UnknownDocument);
    }

    auto current = ReadDirectorOverride(*target.world);
    if (!current) {
        return DirectorRejected(target, CommandIssue::InvalidTarget);
    }

    if (current.Value() == type) {
        CommandResult unchanged;
        unchanged.revision = target.document->Revision();
        return unchanged;
    }

    const ObjectHandle settings = target.world->WorldSettingsActor();
    PropertyPathBuffer path;
    if (!ParsePropertyPath(target.world->Objects(), target.world->Access(), settings,
                           DirectorOverrideFieldName, path)) {
        return DirectorRejected(target, CommandIssue::UnknownField);
    }

    FieldValue value(*target.allocator);
    value.kind = ValueKind::ClassReference;
    value.guid = type;
    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = target.document->Revision();
    const ObjectHandle targets[] = {settings};
    return target.commands->SetProperty(header, targets, path.View(), value, nullptr,
                                        DirectorOverrideTitle);
}

} // namespace rocks::editor
