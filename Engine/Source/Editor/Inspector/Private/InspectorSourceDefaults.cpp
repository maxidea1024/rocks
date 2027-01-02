#include "Editors/ValueEditorSupport.h"
#include "InspectorLog.h"
#include "InspectorResetNotice.h"
#include "InspectorSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/EditChange.h>
#include <Object/ObjectAccessContext.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>

// 기본값 다름·되돌리기와 단일 값 복사·붙여넣기다(Docs/Design/RocksStrata 29장 STD114·STD117·ST6c2
// 세부 4–7 — UE FPropertyNode::GetDiffersFromDefault·ResetToDefault·SDetailSingleItemRow
// 복사·붙여넣기).
namespace rocks::editor {

namespace {

// 붙여넣기 범위 이름이다(UE SDetailSingleItemRow "Paste Property"와 같다).
constexpr StringView InspectorPasteTitle = "Paste Property";

// 객체 구획 행의 되돌리기·붙여넣기 범위 이름 앞이다(UE "Reset Location"·"Paste Location" — 29장
// ST6d 세부 3).
constexpr StringView InspectorResetTitlePrefix = "Reset ";
constexpr StringView InspectorPasteTitlePrefix = "Paste ";

// 값 글자 하나의 inline byte 수다(복사 글자 — 대부분의 단일 값이 들어간다).
constexpr usize InspectorCopyInlineBytes = 128;

// Warning에 붙이는 붙여넣기 글자 앞부분 byte 수다.
constexpr usize InspectorPasteEchoBytes = 64;

// 복사·붙여넣기를 받는 단일 값 종류다(세부 7 — 참조·Text·Digest 빼고).
bool IsCopyableKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
    case ValueKind::Enum:
    case ValueKind::Utf8String:
    case ValueKind::Name:
    case ValueKind::Guid:
    case ValueKind::AssetId:
        return true;
    default:
        return IsNumericValueKind(kind);
    }
}

} // namespace

void InspectorSource::MarkResettable() noexcept {
    TypeRegistry& types = Registry().Types();
    for (InspectorNode& node : table_.nodes) {
        node.resettable = false;
        node.differs = false;
        const bool kindOk =
            node.kind == InspectorNodeKind::Value || node.kind == InspectorNodeKind::Struct ||
            node.kind == InspectorNodeKind::Container || node.kind == InspectorNodeKind::Optional ||
            node.kind == InspectorNodeKind::Instanced;
        // 플랫폼 덮어쓰기 행은 되돌리기가 없다(머리 행이 덮어쓰기까지 되돌린다 — 29장 ST6d8).
        if (!kindOk || node.field == nullptr || node.element != InspectorNoElement ||
            node.platformOverride || HidesValueActions(node)) {
            continue;
        }

        // 저장 차이 단위다: 선택자 없는 필드 단계이고 조상 필드가 모두 비Atomic 단일 struct다.
        const PropertyPath path = table_.FieldPathOf(node);
        bool unit = !node.insideAtomic;
        for (const PathStep& step : path.steps) {
            unit = unit && step.selector == PathSelector::None;
        }

        for (uint32 parent = node.parent; unit && parent != InspectorNoNode;
             parent = table_.nodes[parent].parent) {
            const InspectorNode& owner = table_.nodes[parent];
            if (owner.field == nullptr) {
                continue;
            }

            if (owner.insideAtomic) {
                unit = false;
                break;
            }

            if (owner.kind != InspectorNodeKind::Struct || owner.element != InspectorNoElement) {
                unit = false;
                break;
            }

            auto lease = types.AcquireValueType(owner.value.type, TypeKind::Struct);
            unit = lease && !HasFlag(lease.Value().Schema().flags, TypeFlags::Atomic);
        }

        node.resettable = unit;
    }
}

bool InspectorSource::HidesValueActions(const InspectorNode& node) const noexcept {
    return node.pathCustom != InspectorNoCustom && node.pathCustom < Customs().Size() &&
           Customs()[node.pathCustom].row.hidesValueActions;
}

void InspectorSource::ReadEditGate() noexcept {
    for (InspectorNode& node : table_.nodes) {
        node.gateReadOnly = false;
        node.gateAllowsReset = true;
        node.gateNote.Reset();
    }

    if (editGate_ == nullptr) {
        return;
    }

    // 한 대상이라도 막으면 행이 읽기 전용이고, 안내는 첫 대상의 것이다(31장 세부 14 c1).
    for (uint32 group = 0; group <= groups_.Size(); ++group) {
        for (const ObjectHandle target : TargetsOf(group)) {
            for (InspectorNode& node : table_.nodes) {
                if (node.group != group || node.pathCount == 0) {
                    continue;
                }

                InspectorEditState state = editGate_->EditState(target, table_.FieldPathOf(node));
                node.gateReadOnly = node.gateReadOnly || state.readOnly;
                node.gateAllowsReset =
                    node.gateAllowsReset && (!state.readOnly || state.allowsReset);
                if (node.gateNote.IsEmpty() && !state.note.IsEmpty()) {
                    node.gateNote = Move(state.note);
                }
            }
        }
    }
}

void InspectorSource::ReadTypeLocks() noexcept {
    for (InspectorNode& node : table_.nodes) {
        node.typeLocked = false;
    }

    // 대상 하나라도 거부하면 잠근다(CanEditTargets와 같은 판정 — 대상을 행마다 다시 빌리지 않으려고
    // 여기서 돈다). 대상이 없으면 문서도 없을 수 있다.
    for (uint32 group = 0; group <= groups_.Size(); ++group) {
        for (const ObjectHandle target : TargetsOf(group)) {
            ObjectRegistry& registry = Registry();
            auto lease = registry.AcquireType(Access(), target);
            if (!lease || lease.Value().Ops().editHooks.canEdit == nullptr) {
                continue;
            }

            auto borrowed = registry.Resolve<Object>(Access(), target);
            if (!borrowed) {
                continue;
            }

            auto object = borrowed.Value().Get();
            if (!object) {
                continue;
            }

            const auto canEdit = lease.Value().Ops().editHooks.canEdit;
            const ObjectAccessScope scope(Access());
            for (InspectorNode& node : table_.nodes) {
                if (node.group != group || node.pathCount == 0 || node.pathStale ||
                    node.typeLocked) {
                    continue;
                }

                const PropertyPath path = table_.FieldPathOf(node);
                node.typeLocked = !canEdit(*object.Value(), EditQuery{path.steps[0].fieldId, path});
            }
        }
    }
}

void InspectorSource::ReadDefaults() noexcept {
    bool any = false;
    for (InspectorNode& node : table_.nodes) {
        node.differs = false;
        any = any || node.resettable;
    }

    if (!any) {
        return;
    }

    // hook이 있으면 기준은 hook이 정한다(31장 STD132 — 설정 화면은 아래 설정 층 값).
    if (InspectorDefaultsProvider* defaults = Defaults(); defaults != nullptr) {
        for (uint32 group = 0; group <= groups_.Size(); ++group) {
            for (const ObjectHandle target : TargetsOf(group)) {
                for (InspectorNode& node : table_.nodes) {
                    if (node.group == group && node.resettable && !node.differs) {
                        node.differs = defaults->Differs(target, table_.FieldPathOf(node));
                    }
                }
            }
        }

        return;
    }

    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    Array<PropertyPathBuffer> changed(allocator_);
    ErrorCode firstError = ErrorCode::None;
    uint32 failed = 0;
    // 묶음마다 그 대상의 기준과 견준다(구획 행은 구획 객체 기준 — UE Reset Location도 루트 구성
    // 요소 archetype이다, 29장 ST6d 세부 3).
    for (uint32 group = 0; group <= groups_.Size(); ++group) {
        for (const ObjectHandle target : TargetsOf(group)) {
            // 기본값을 문서가 정하는 대상이다(놓은 prefab 인스턴스의 기본값은 원형의 값).
            auto answered = ReadDocumentDefaults(target, group);
            if (!answered) {
                firstError = firstError == ErrorCode::None ? answered.Error() : firstError;
                ++failed;
                continue;
            }

            if (answered.Value()) {
                continue;
            }

            auto baseline = AcquireObjectBaseline(registry, access, target,
                                                  ClassDefaultsConfiguration::Editor, allocator_);
            if (!baseline) {
                firstError = firstError == ErrorCode::None ? baseline.Error() : firstError;
                ++failed;
                continue;
            }

            // 레코드 없는 타입은 되돌릴 기준이 없다(세부 4 — 다름 판정에서 빠진다).
            if (!baseline.Value().baseline.present) {
                continue;
            }

            if (auto found = FindChangedFields(registry, access, target, baseline.Value().baseline,
                                               allocator_, changed);
                !found) {
                firstError = firstError == ErrorCode::None ? found.Error() : firstError;
                ++failed;
                continue;
            }

            for (InspectorNode& node : table_.nodes) {
                if (node.group == group && node.resettable && !node.differs) {
                    node.differs = ChangedFieldsTouch(changed.View(), table_.FieldPathOf(node));
                }
            }
        }
    }

    if (failed != 0 && warnedDefaults_ != firstError) {
        warnedDefaults_ = firstError;
        Log::Warning(LogInspector,
                     "The Inspector could not compare {Count} objects with their defaults "
                     "({Error}); their rows show no reset",
                     failed, ErrorCodeName(firstError));
    }
}

Result<bool> InspectorSource::ReadDocumentDefaults(ObjectHandle target, uint32 group) noexcept {
    if (document_ == nullptr) {
        return Result<bool>::Success(false);
    }

    Array<PropertyPath> paths(allocator_);
    Array<uint32> rows(allocator_);
    for (uint32 index = 0; index < table_.nodes.Size(); ++index) {
        const InspectorNode& node = table_.nodes[index];
        if (node.group != group || !node.resettable || node.differs) {
            continue;
        }

        if (!paths.TryPushBack(table_.FieldPathOf(node)) || !rows.TryPushBack(index)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    Array<bool> differs(allocator_);
    if (auto sized = differs.TryResize(paths.Size()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    auto answered = document_->FindDefaultDifferences(target, paths.View(),
                                                      Span<bool>(differs.Data(), differs.Size()));
    if (!answered || !answered.Value()) {
        return answered;
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        table_.nodes[rows[index]].differs = differs[index];
    }

    return answered;
}

void InspectorSource::OnResetToDefault(uint64 key) noexcept {
    // 사용자 정의 행은 배치의 되돌리기다(29장 ST6d5).
    if (ResetCustom(key)) {
        return;
    }

    const InspectorNode* node = table_.Find(key);
    if (node != nullptr && UseLayoutToggle(*node, Optional<bool>())) {
        return;
    }

    if (node == nullptr || !node->resettable) {
        Log::Warning(LogInspector, "The Inspector row {Key} cannot be reset to its default", key);
        return;
    }

    if (InspectorDefaultsProvider* defaults = Defaults();
        defaults != nullptr && !RefusesReset(*node) && !node->unreadable && dragKey_ == 0) {
        if (!node->differs) {
            return;
        }

        // hook이 값을 되돌리고(편집 기록 밖일 수 있다) 원본은 값을 다시 읽는다. 문서 통지가 도는
        // 동안 보기가 표를 다시 지으면 이 행이 사라지므로 끝날 때까지 막는다(IsResetting).
        resetting_ = true;
        const auto reset = defaults->Reset(TargetsOf(*node), table_.FieldPathOf(*node));
        resetting_ = false;
        if (!reset) {
            WarnResetRefused(*node, {.status = CommandStatus::Failed, .error = reset.Error()});
        }

        ReadValues();
        RebuildIfChanged();
        return;
    }

    if (!CanEdit() || RefusesReset(*node) || node->unreadable || dragKey_ != 0) {
        CommandResult refused{.status = CommandStatus::Rejected,
                              .issue = CommandIssue::NotEditable,
                              .error = ErrorCode::PermissionDenied};
        if (dragKey_ != 0) {
            refused.issue = CommandIssue::Busy;
            refused.error = ErrorCode::Busy;
        } else if (document_ != nullptr && document_->IsReadOnly()) {
            refused.issue = CommandIssue::ReadOnly;
        }

        WarnResetRefused(*node, refused);
        return;
    }

    // 기준과 같은 행은 쓰지 않는다(화살표가 없는 행 — 격자 메뉴 경로).
    if (!node->differs) {
        return;
    }

    // 구획 행은 "Reset {이름}"이다(UE "Reset Location" — 29장 ST6d 세부 3).
    String title(allocator_);
    if (auto titled = SectionTitle(*node, InspectorResetTitlePrefix, title); !titled) {
        WarnResetRefused(*node, {.status = CommandStatus::Failed, .error = titled.Error()});
        return;
    }

    // 명령이 문서 구독자를 부르는 동안 행이 바뀔 수 있어 이름과 대상 수를 먼저 적어 둔다.
    const Text name = node->nameText.Clone();
    const usize targetCount = TargetsOf(*node).Size();
    const CommandResult result = commands_->ResetToDefault(
        Header(readRevision_, 0), TargetsOf(*node), table_.FieldPathOf(*node), title.View());
    // 다시 읽기는 표를 다시 짓지 않는다. 원소 수·모양이 바뀌었으면 보기가 다음 다시 읽기에서 표와
    // 격자를 함께 짓는다(StructureChanged — 격자는 되돌리기 뒤 스스로 Refresh하지 않는다).
    AfterCommand(*node, result, "reset");
    NotifyFailedReset(allocator_, notifications_, name, result, targetCount);
}

void InspectorSource::WarnResetRefused(const InspectorNode& node,
                                       const CommandResult& result) noexcept {
    Log::Warning(LogInspector, "The Inspector could not reset {Field} ({Error})",
                 node.persistId.View(), ErrorCodeName(result.error));
    NotifyFailedReset(allocator_, notifications_, node.nameText, result, TargetsOf(node).Size());
}

void InspectorSource::RebuildIfChanged() noexcept {
    if (!structureChanged_) {
        return;
    }

    if (auto rebuilt = Rebuild(); !rebuilt) {
        Log::Warning(LogInspector, "The Inspector could not rebuild its rows ({Error})",
                     ErrorCodeName(rebuilt.Error()));
    }
}

const InspectorNode* InspectorSource::CopyNode(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || !IsValueNode(*node) || !IsCopyableKind(node->value.kind) ||
        HidesValueActions(*node)) {
        return nullptr;
    }

    return node;
}

Result<void> InspectorSource::ScalarTypeOf(const InspectorNode& node, TypeLease& lease,
                                           reflection_text::TextScalarType& out) const noexcept {
    out.type = node.value;
    out.enumSchema = nullptr;
    if (node.value.kind == ValueKind::Enum) {
        auto acquired = AcquireEnum(node.key);
        if (!acquired) {
            return Result<void>::Failure(acquired.Error());
        }

        lease = Move(acquired.Value());
        out.enumSchema = &lease.Enum();
    }

    return Result<void>::Success();
}

Result<void> InspectorSource::PasteTitle(const InspectorNode& node, String& out) const noexcept {
    // 구획 행은 "Paste {이름}"이다(UE "Paste Location" — 29장 ST6d 세부 3).
    auto section = SectionTitle(node, InspectorPasteTitlePrefix, out);
    if (!section) {
        return Result<void>::Failure(section.Error());
    }

    return section.Value() ? Result<void>::Success() : out.TryAssign(InspectorPasteTitle);
}

void InspectorSource::WarnPasteText(const InspectorNode& node, StringView text,
                                    StringView reason) const noexcept {
    Log::Warning(LogInspector, "The Inspector could not paste \"{Text}\" into {Field} ({Reason})",
                 text.LeftBytesAtCodePoint(InspectorPasteEchoBytes), node.persistId.View(), reason);
}

bool InspectorSource::CanCopy(uint64 key) const noexcept {
    const CustomCall call(*this);
    // 사용자 정의 행은 배치의 복사 동작이다(29장 ST6d4 — 클립보드도 배치 몫).
    if (const InspectorLayoutBuilder::Custom* custom = CustomOf(key); custom != nullptr) {
        if (!custom->row.copy.IsBound()) {
            return false;
        }

        // canCopy가 비면 copy가 있음이다(29장 ST6d5 — UE CopyAction CanExecute).
        if (!custom->row.canCopy.IsBound()) {
            return true;
        }

        return custom->row.canCopy.Execute();
    }

    if (platform_.writeClipboardText == nullptr) {
        return false;
    }

    // struct 행은 모든 멤버가 같은 값일 때만이다(29장 ST6d2c1).
    if (const InspectorNode* row = StructCopyNode(key); row != nullptr) {
        return StructMembersSettled(*row);
    }

    const InspectorNode* node = CopyNode(key);
    // 섞인 값·읽기 실패는 복사하지 않는다(UE는 값 글자 읽기가 Success일 때만 — 세부 1).
    return node != nullptr && !node->undetermined && !node->unreadable;
}

bool InspectorSource::CanPaste(uint64 key) const noexcept {
    const CustomCall call(*this);
    if (const InspectorLayoutBuilder::Custom* custom = CustomOf(key); custom != nullptr) {
        if (!custom->row.paste.IsBound()) {
            return false;
        }

        if (!custom->row.canPaste.IsBound()) {
            return true;
        }

        return custom->row.canPaste.Execute();
    }

    if (platform_.readClipboardText == nullptr) {
        return false;
    }

    if (const InspectorNode* row = StructCopyNode(key); row != nullptr) {
        return StructPastable(*row);
    }

    return CopyNode(key) != nullptr && CanWrite(key);
}

Result<void> InspectorSource::CopyText(uint64 key, String& out) const noexcept {
    // struct 행은 모든 멤버가 같은 값일 때만, 단일 값 행은 섞인 값·읽기 실패가 아닐 때만이다.
    if (const InspectorNode* row = StructCopyNode(key); row != nullptr) {
        if (!StructMembersSettled(*row)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        return StructCopyText(*row, out);
    }

    const InspectorNode* node = CopyNode(key);
    if (node == nullptr || node->undetermined || node->unreadable) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    FieldValue value(allocator_);
    auto read = ReadNode(*node, value);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    TypeLease lease;
    reflection_text::TextScalarType type;
    auto typed = ScalarTypeOf(*node, lease, type);
    if (!typed) {
        return typed;
    }

    reflection_text::TextCodecOptions options;
    options.names = Registry().Names();
    reflection_text::TextDiagnostics diagnostics(allocator_);
    reflection_text::TextCodecContext context(Registry().Types(), options, diagnostics, allocator_);
    StringBuilder<InspectorCopyInlineBytes> text(allocator_);
    auto formatted = reflection_text::FormatTextScalar(context, type, value, text);
    if (!formatted) {
        return formatted;
    }

    return out.TryAssign(text.View());
}

void InspectorSource::OnCopy(uint64 key) noexcept {
    const CustomCall call(*this);
    if (const InspectorLayoutBuilder::Custom* custom = CustomOf(key); custom != nullptr) {
        if (!CanCopy(key)) {
            Log::Warning(LogInspector, "The Inspector row {Tag} cannot be copied",
                         custom->tag.View());
            return;
        }

        custom->row.copy.Execute();
        return;
    }

    if (!CanCopy(key)) {
        Log::Warning(LogInspector, "The Inspector row {Key} cannot be copied", key);
        return;
    }

    String text(allocator_);
    auto written = CopyText(key, text);
    if (written) {
        written = platform_.writeClipboardText(text.View());
    }

    if (!written) {
        const InspectorNode* node = table_.Find(key);
        Log::Warning(LogInspector, "The Inspector could not copy {Field} ({Error})",
                     node != nullptr ? node->persistId.View() : StringView(),
                     ErrorCodeName(written.Error()));
    }
}

void InspectorSource::OnPaste(uint64 key) noexcept {
    {
        // 필드 붙여넣기는 이 구간 밖이다(그 알림의 다시 짓기를 미루지 않는다).
        const CustomCall call(*this);
        if (const InspectorLayoutBuilder::Custom* custom = CustomOf(key);
            custom != nullptr && CanPaste(key)) {
            custom->row.paste.Execute();
            return;
        }
    }

    if (!CanPaste(key)) {
        Log::Warning(LogInspector, "The Inspector row {Key} cannot be pasted into", key);
        return;
    }

    String clipboard(allocator_);
    if (auto read = platform_.readClipboardText(clipboard); !read) {
        Log::Warning(LogInspector, "The Inspector could not read the clipboard ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    const StringView text = clipboard.View().TrimAscii();
    if (const InspectorNode* row = StructCopyNode(key); row != nullptr) {
        PasteStruct(*row, text);
        return;
    }

    const InspectorNode& node = *CopyNode(key);
    TypeLease lease;
    reflection_text::TextScalarType type;
    if (auto typed = ScalarTypeOf(node, lease, type); !typed) {
        Log::Warning(LogInspector, "The Inspector could not paste into {Field} ({Error})",
                     node.persistId.View(), ErrorCodeName(typed.Error()));
        return;
    }

    reflection_text::TextCodecOptions options;
    options.names = Registry().Names();
    reflection_text::TextDiagnostics diagnostics(allocator_);
    reflection_text::TextCodecContext context(Registry().Types(), options, diagnostics, allocator_);
    FieldValue value(allocator_);
    auto parsed = reflection_text::ParseTextScalar(context, type, text,
                                                   reflection_text::TextSource::Assignment(0),
                                                   node.persistId.View(), value);
    if (!parsed || !parsed.Value()) {
        WarnPasteText(node, text,
                      parsed && diagnostics.Count() != 0
                          ? reflection_text::TextDiagnosticCodeName(diagnostics.Get(0).code)
                          : ErrorCodeName(parsed ? ErrorCode::InvalidArgument : parsed.Error()));
        return;
    }

    if (dragKey_ != 0) {
        Log::Warning(LogInspector, "The Inspector could not paste into {Field} ({Error})",
                     node.persistId.View(), ErrorCodeName(ErrorCode::Busy));
        return;
    }

    // 에셋 id는 칸의 형 필터를 거친다(에셋 칸 붙여넣기 ParseAsset과 같다 — 경로 쓰기 층은 형을
    // 보지 않는다). 빈 id(None)는 받는다.
    if (value.kind == ValueKind::AssetId && value.guid != Guid{}) {
        auto accepted = AcceptsAsset(key, AssetId{.value = value.guid});
        if (!accepted || !accepted.Value()) {
            Log::Warning(LogInspector,
                         "The Inspector could not paste into {Field}: the asset is not accepted "
                         "here ({Error})",
                         node.persistId.View(),
                         ErrorCodeName(accepted ? ErrorCode::TypeMismatch : accepted.Error()));
            return;
        }
    }

    String title(allocator_);
    if (auto titled = PasteTitle(node, title); !titled) {
        Log::Warning(LogInspector, "The Inspector could not paste into {Field} ({Error})",
                     node.persistId.View(), ErrorCodeName(titled.Error()));
        return;
    }

    const CommandResult result =
        commands_->SetProperty(Header(readRevision_, 0), TargetsOf(node), table_.PathOf(node),
                               value, nullptr, title.View());
    AfterCommand(node, result, "paste into");
}

} // namespace rocks::editor
