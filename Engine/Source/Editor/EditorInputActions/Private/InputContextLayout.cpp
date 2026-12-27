#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputContextLayout.h"

#include "EditorInputActionsLog.h"
#include "InputActionAssets.h"
#include "InputKeyBox.h"
#include "InputMappingClipboard.h"
#include "InputRuleText.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr usize ShownInlineBytes = 1024;

constexpr TextLiteral CombinedText =
    Loc("InputEditor.Mapping.Combined",
        "''{Action}'' already has mappings in this context. They were combined.");
constexpr TextLiteral ChangeFailedText =
    Loc("InputEditor.Mapping.ChangeFailed", "The input context could not be changed ({Error}).");
constexpr TextLiteral CopyFailedText =
    Loc("InputEditor.Mapping.CopyFailed", "The mappings could not be copied ({Error}).");
constexpr TextLiteral NoActionText = Loc("InputEditor.Mapping.NoAction", "None");
constexpr TextLiteral EmbeddedActionText =
    Loc("InputEditor.Mapping.EmbeddedAction", "Embedded Action");
constexpr TextLiteral MissingActionText =
    Loc("InputEditor.Mapping.MissingAction", "Missing Action");
constexpr TextLiteral EmbeddedNoteText =
    Loc("InputEditor.Mapping.EmbeddedNote", "This action is stored inside the context ({Id}).");
constexpr TextLiteral MissingNoteText =
    Loc("InputEditor.Mapping.MissingNote",
        "The action {Id} cannot be found. Choose another action or remove its mappings.");
constexpr TextLiteral UnnamedProfileText =
    Loc("InputEditor.Mapping.UnnamedProfile", "Unnamed Profile");

// 길이를 앞에 적어 이어 붙인 값이 섞이지 않게 한다.
Result<void> AppendValue(StringBuilderBase& out, StringView value) noexcept {
    return out.TryAppendFormat("{}:{};", value.ByteCount(), value);
}

Result<void> AppendText(StringBuilderBase& out, const Text& text) noexcept {
    if (text.IsEmpty()) {
        return AppendValue(out, {});
    }

    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    return resolved ? AppendValue(out, resolved.Value().value.View())
                    : Result<void>::Failure(resolved.Error());
}

} // namespace

InputContextLayout::InputContextLayout(Allocator& allocator) noexcept
    : allocator_(allocator), places_(allocator), cells_(allocator), shown_(allocator) {
}

InputContextLayout::~InputContextLayout() noexcept {
    Release();
}

Result<void> InputContextLayout::Start(InputContextLayoutArgs&& args) noexcept {
    if (isStarted_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.document == nullptr || args.commands == nullptr || args.assets == nullptr ||
        !args.assets->IsOpen()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    isStarted_ = true;
    layouts_[0] = {.type = ObjectTypeIdOf<input::InputContext>(),
                   .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                       this, &InputContextLayout::Customize)};
    Result<void> started = args_.document->AddListener(*this);
    if (started) {
        started = args_.document->Editing().Observers().Add(*this);
    }

    if (started && args_.assetEvents != nullptr) {
        auto subscribed = args_.assetEvents->Subscribe(
            ShellAssetEvents::Listener::CreateLambda([this](uint64) noexcept { Sync(); }));
        started = subscribed ? Result<void>::Success() : Result<void>::Failure(subscribed.Error());
        assetSubscription_ = subscribed ? subscribed.Value() : 0;
    }

    if (!started) {
        Release();
    }

    return started;
}

void InputContextLayout::Release() noexcept {
    if (!isStarted_) {
        return;
    }

    isStarted_ = false;
    if (args_.assetEvents != nullptr && assetSubscription_ != 0) {
        args_.assetEvents->Unsubscribe(assetSubscription_);
    }

    assetSubscription_ = 0;
    args_.document->Editing().Observers().Remove(*this);
    args_.document->RemoveListener(*this);
    refresh_ = {};
    args_ = {};
}

void InputContextLayout::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    Sync();
}

void InputContextLayout::OnBeforeEdit(const EditBatch&) noexcept {
}

void InputContextLayout::OnAfterEdit(const EditBatch& batch) noexcept {
    SyncAfter(batch);
}

void InputContextLayout::OnEditCancelled(const EditBatch& batch) noexcept {
    SyncAfter(batch);
}

void InputContextLayout::OnUndoApplied(const EditBatch& batch) noexcept {
    SyncAfter(batch);
}

void InputContextLayout::SyncAfter(const EditBatch& batch) noexcept {
    // 액션은 다른 문서의 객체라 이 문서의 revision이 오르지 않는다. 그 밖의 문서는 이 화면과
    // 상관없다(값을 끄는 동안에는 편집이 프레임마다 온다).
    const input::InputContext* context = Context();
    if (context == nullptr) {
        return;
    }

    for (const ObjectHandle object : batch.objects) {
        bool isShown = object == args_.context;
        for (usize index = 0; !isShown && index < context->actions.Size(); ++index) {
            isShown = context->actions[index] == object;
        }

        if (isShown) {
            Sync();
            return;
        }
    }
}

void InputContextLayout::Sync() noexcept {
    // 아직 보이지 않으면 처음 지을 때 읽는다.
    if (!isStarted_ || !refresh_.IsLive()) {
        return;
    }

    const Result<bool> changed = UpdateShown();
    if (!changed) {
        Log::Warning(LogEditorInputActions, "The input mappings could not be read again ({Error})",
                     ErrorCodeName(changed.Error()));
    }

    if (!changed || changed.Value()) {
        refresh_.Request();
        return;
    }

    if (auto updated = UpdateLiveCells(); !updated) {
        Log::Warning(LogEditorInputActions, "The input mapping rows could not be updated ({Error})",
                     ErrorCodeName(updated.Error()));
        refresh_.Request();
    }
}

Result<void> InputContextLayout::AddLiveCell(LiveCell&& cell) noexcept {
    // 스크롤로 다시 만든 줄의 앞 칸은 사라졌다.
    for (usize index = cells_.Size(); index > 0; --index) {
        const LiveCell& old = cells_[index - 1];
        if (!old.key.Lock() && !old.name.Lock()) {
            if (auto removed = cells_.TryRemoveAt(index - 1); !removed) {
                return removed;
            }
        }
    }

    return cells_.TryPushBack(Move(cell));
}

Result<void> InputContextLayout::UpdateLiveCells() noexcept {
    for (const LiveCell& cell : cells_) {
        Result<void> updated = Result<void>::Success();
        if (const SharedPtr<InputKeyBox> key = cell.key.Lock()) {
            updated = key->ShowKey(StoredKey(cell.list, cell.index));
        } else if (const SharedPtr<ui::TextLabel> name = cell.name.Lock()) {
            updated =
                ui::BindPlainLabel(*name, rowUi_.shaper, ProfileName(cell.list), rowUi_.fontSize);
        }

        if (!updated) {
            return updated;
        }
    }

    return Result<void>::Success();
}

Result<bool> InputContextLayout::UpdateShown() noexcept {
    String shown(allocator_);
    if (auto described = DescribeShown(shown); !described) {
        // 무엇이 바뀌었는지 모르므로 앞의 줄을 쓰지 않는다.
        ++build_;
        cells_.Clear();
        shown_.Clear();
        return Result<bool>::Failure(described.Error());
    }

    if (shown.View() == shown_.View()) {
        return Result<bool>::Success(false);
    }

    shown_ = Move(shown);
    ++build_;
    cells_.Clear();
    return Result<bool>::Success(true);
}

Result<void> InputContextLayout::DescribeShown(String& out) const noexcept {
    const input::InputContext* context = Context();
    if (context == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    StringBuilder<ShownInlineBytes> text(allocator_);
    Result<void> described = AppendValue(text, CanEdit() ? "edit" : "read");
    if (described) {
        described = DescribeMappings(text, context->data.bindings.View());
    }

    for (const input::InputProfileBindings& profile : context->data.profileOverrides) {
        if (described) {
            described = DescribeMappings(text, profile.bindings.View());
        }
    }

    return described ? out.TryAssign(text.View()) : Result<void>::Failure(described.Error());
}

Result<void>
InputContextLayout::DescribeMappings(StringBuilderBase& out,
                                     Span<const input::InputBinding> bindings) const noexcept {
    Result<void> described = out.TryAppendFormat("{}[", bindings.Size());
    for (const input::InputBinding& binding : bindings) {
        if (described) {
            described = out.TryAppendFormat("{};", binding.action);
        }

        if (described) {
            described = AppendText(out, ActionName(binding.action));
        }

        const input::InputAction* action = FindAction(binding.action);
        if (!described || action == nullptr) {
            continue;
        }

        const auto triggers = SummarizeInputTriggers(action->settings.triggers.View());
        const auto modifiers = SummarizeInputModifiers(action->settings.modifiers.View());
        if (!triggers || !modifiers) {
            return Result<void>::Failure(triggers ? modifiers.Error() : triggers.Error());
        }

        described = AppendText(out, triggers.Value());
        if (described) {
            described = AppendText(out, modifiers.Value());
        }
    }

    return described;
}

const input::InputContext* InputContextLayout::Context() const noexcept {
    if (!isStarted_) {
        return nullptr;
    }

    EditorPackageSet& packages = args_.assets->Packages();
    auto borrowed =
        packages.Registry().Resolve<input::InputContext>(packages.Access(), args_.context);
    auto context =
        borrowed ? borrowed.Value().Get() : Result<input::InputContext*>::Failure(borrowed.Error());
    return context ? context.Value() : nullptr;
}

const Array<input::InputBinding>* InputContextLayout::Mappings(uint32 list) const noexcept {
    const input::InputContext* context = Context();
    if (context == nullptr) {
        return nullptr;
    }

    if (list == BaseInputMappings) {
        return &context->data.bindings;
    }

    const auto& profiles = context->data.profileOverrides;
    return list < profiles.Size() ? &profiles[list].bindings : nullptr;
}

const input::InputAction* InputContextLayout::FindAction(const Guid& action) const noexcept {
    const input::InputContext* context = Context();
    if (context == nullptr || AssetId{action}.IsNull()) {
        return nullptr;
    }

    EditorPackageSet& packages = args_.assets->Packages();
    for (usize index = 0; index < context->actions.Size(); ++index) {
        auto borrowed = packages.Registry().Resolve<input::InputAction>(packages.Access(),
                                                                        context->actions[index]);
        if (!borrowed) {
            continue;
        }

        auto found = borrowed.Value().Get();
        if (found && found.Value()->EffectiveId() == action) {
            return found.Value();
        }
    }

    return nullptr;
}

Text InputContextLayout::ActionName(const Guid& action) const noexcept {
    if (AssetId{action}.IsNull()) {
        return Text(NoActionText);
    }

    Text name = AssetNameText(*args_.assets, AssetId{action});
    if (!name.IsEmpty()) {
        return name;
    }

    return FindAction(action) != nullptr ? Text(EmbeddedActionText) : Text(MissingActionText);
}

Text InputContextLayout::ActionNote(const Guid& action) const noexcept {
    if (AssetId{action}.IsNull() || !AssetNameText(*args_.assets, AssetId{action}).IsEmpty()) {
        return {};
    }

    return Text::Format(Text(FindAction(action) != nullptr ? EmbeddedNoteText : MissingNoteText),
                        {{"Id", ActionIdText(action)}});
}

Text InputContextLayout::ProfileName(uint32 profile) const noexcept {
    const input::InputContext* context = Context();
    if (context == nullptr || profile >= context->data.profileOverrides.Size() ||
        context->data.profileOverrides[profile].profile.View().IsEmpty()) {
        return Text(UnnamedProfileText);
    }

    return Text::FromValue(context->data.profileOverrides[profile].profile.View());
}

StringView InputContextLayout::StoredKey(uint32 list, uint32 index) const noexcept {
    const Array<input::InputBinding>* mappings = Mappings(list);
    return mappings != nullptr && index < mappings->Size() ? (*mappings)[index].key.View()
                                                           : StringView();
}

bool InputContextLayout::CanEdit() const noexcept {
    return isStarted_ && !args_.document->IsReadOnly();
}

bool InputContextLayout::CanAddMapping(uint32 list) const noexcept {
    const Array<input::InputBinding>* mappings = Mappings(list);
    return mappings != nullptr &&
           (mappings->IsEmpty() || !AssetId{(*mappings)[mappings->Size() - 1].action}.IsNull());
}

InputContextEditTarget InputContextLayout::Target() const noexcept {
    return {.packages = &args_.assets->Packages(),
            .document = args_.document,
            .commands = args_.commands,
            .context = args_.context};
}

template <class Edit>
bool InputContextLayout::Apply(Reveal reveal, const Edit& edit) noexcept {
    if (!isStarted_) {
        return false;
    }

    reveal_ = reveal;
    const Result<void> edited = edit(Target());
    if (edited) {
        return true;
    }

    reveal_.Reset();
    Log::Warning(LogEditorInputActions, "The input context could not be changed ({Error})",
                 ErrorCodeName(edited.Error()));
    Notify(Text::Format(Text(ChangeFailedText),
                        {{"Error", Text::FromValue(ErrorCodeName(edited.Error()))}}));
    return false;
}

void InputContextLayout::AddMapping(uint32 list, const Guid& action) noexcept {
    Apply({.list = list, .action = action}, [&](const InputContextEditTarget& target) noexcept {
        return AddInputMapping(target, list, action);
    });
}

void InputContextLayout::RemoveGroup(uint32 list, const Guid& action) noexcept {
    Apply({}, [&](const InputContextEditTarget& target) noexcept {
        return RemoveInputMappingGroup(target, list, action);
    });
}

void InputContextLayout::RemoveMapping(uint32 list, uint32 index) noexcept {
    Apply({}, [&](const InputContextEditTarget& target) noexcept {
        return RemoveInputMapping(target, list, index);
    });
}

void InputContextLayout::ClearMappings(uint32 list) noexcept {
    Apply({}, [&](const InputContextEditTarget& target) noexcept {
        return ClearInputMappings(target, list);
    });
}

void InputContextLayout::CopyMappings(uint32 list) noexcept {
    if (!isStarted_) {
        return;
    }

    StringBuilder<> text(allocator_);
    Result<void> copied = rowUi_.platform.writeClipboardText != nullptr
                              ? CopyInputMappings(Target(), list, text)
                              : Result<void>::Failure(ErrorCode::Unsupported);
    if (copied) {
        copied = rowUi_.platform.writeClipboardText(text.View());
    }

    if (!copied) {
        Log::Warning(LogEditorInputActions, "The input mappings could not be copied ({Error})",
                     ErrorCodeName(copied.Error()));
        Notify(Text::Format(Text(CopyFailedText),
                            {{"Error", Text::FromValue(ErrorCodeName(copied.Error()))}}));
    }
}

void InputContextLayout::PasteMappings(uint32 list) noexcept {
    Apply({.list = list}, [&](const InputContextEditTarget& target) noexcept {
        String text(allocator_);
        auto read = rowUi_.platform.readClipboardText != nullptr
                        ? rowUi_.platform.readClipboardText(text)
                        : Result<void>::Failure(ErrorCode::Unsupported);
        return read ? PasteInputMappings(target, list, text.View()) : Move(read);
    });
}

bool InputContextLayout::CanPasteMappings() const noexcept {
    String text(allocator_);
    return CanEdit() && rowUi_.platform.readClipboardText != nullptr &&
           rowUi_.platform.readClipboardText(text) && IsInputMappingsText(text.View());
}

void InputContextLayout::ChangeAction(uint32 list, const Guid& action, AssetId chosen) noexcept {
    bool isCombined = false;
    // 묶음의 이름표가 액션이라 바꾸면 새 묶음이다. 합쳐진 묶음이 접혀 있었어도 결과가 보이게 편다.
    const Reveal reveal{.list = list, .action = chosen.value};
    const bool isChanged = Apply(reveal, [&](const InputContextEditTarget& target) noexcept {
        const Result<bool> set = SetInputMappingAction(target, list, action, chosen);
        isCombined = set && set.Value();
        return set ? Result<void>::Success() : Result<void>::Failure(set.Error());
    });
    if (isChanged && isCombined) {
        Notify(Text::Format(Text(CombinedText), {{"Action", ActionName(chosen.value)}}));
    }
}

void InputContextLayout::ChangeKey(uint32 list, uint32 index, input::InputKey key) noexcept {
    Apply({}, [&](const InputContextEditTarget& target) noexcept {
        return SetInputMappingKey(target, list, index,
                                  key.IsValid() ? input::InputKeyName(key) : StringView());
    });
}

void InputContextLayout::Drop(const InputMappingRowPlace& moved, const InputMappingRowPlace& onto,
                              InputDropSide side) noexcept {
    if (!CanDropInputMapping(moved, onto, side) || onto.build != build_) {
        return;
    }

    Apply({}, [&](const InputContextEditTarget& target) noexcept {
        return onto.isGroup
                   ? MoveInputMappingGroup(target, onto.list, moved.action, onto.action, side)
                   : MoveInputMapping(target, onto.list, moved.index, onto.index, side);
    });
}

void InputContextLayout::AddProfile() noexcept {
    const input::InputContext* context = Context();
    if (context == nullptr) {
        return;
    }

    const uint32 added = static_cast<uint32>(context->data.profileOverrides.Size());
    Apply({.profiles = true, .list = added}, [](const InputContextEditTarget& target) noexcept {
        return AddInputMappingProfile(target);
    });
}

void InputContextLayout::RemoveProfile(uint32 profile) noexcept {
    Apply({}, [&](const InputContextEditTarget& target) noexcept {
        return RemoveInputMappingProfile(target, profile);
    });
}

void InputContextLayout::ClearProfiles() noexcept {
    Apply({}, [](const InputContextEditTarget& target) noexcept {
        return ClearInputMappingProfiles(target);
    });
}

void InputContextLayout::Notify(const Text& text) const noexcept {
    args_.notify.ExecuteIfBound(text);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
