#include "ShellMissingReferences.h"

#include "ShellAssetEditing.h"
#include "ShellReferenceLocation.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 끊긴 참조가 있는 에셋의 저장 물음이다(Docs/Design/RocksStrata 60장).
namespace rocks::editor {

namespace {

constexpr TextLiteral MissingReferencesTitleText =
    Loc("Shell.MissingReferences.Title", "Missing References");
constexpr TextLiteral MissingReferencesMessageText =
    Loc("Shell.MissingReferences.Message",
        "These assets refer to other assets that could not be found. Saving now removes those "
        "references.");
constexpr TextLiteral MissingReferencesRemoveText =
    Loc("Shell.MissingReferences.Remove", "Remove and Save");
constexpr TextLiteral MissingReferencesRemoveToolTip =
    Loc("Shell.MissingReferences.RemoveToolTip", "Clear the listed references and save the assets");
constexpr TextLiteral MissingReferencesCancelToolTip =
    Loc("Shell.MissingReferences.CancelToolTip",
        "Do not save these assets, so the references stay in their files");
constexpr TextLiteral MissingReferencesRequiredText =
    Loc("Shell.MissingReferences.Required", "Must be assigned before saving");

// 목록 모양이다. 칸 폭을 고정해 에셋이 달라도 열이 맞고, 긴 글은 줄여 툴팁으로 보인다.
constexpr float ReferenceIndent = 16.0f;
constexpr float ReferenceLocationWidth = 240.0f;
constexpr float ReferenceTypeWidth = 140.0f;
constexpr float ReferenceTargetWidth = 250.0f;
constexpr float ReferenceColumnGap = 12.0f;
constexpr float ReferenceRowGap = 2.0f;
constexpr float ReferenceAssetGap = 12.0f;
constexpr float ReferencePathWidth = ReferenceIndent + ReferenceLocationWidth + ReferenceTypeWidth +
                                     ReferenceTargetWidth + 2 * ReferenceColumnGap;

ui::StackSlot FixedSlot(float width, float before) noexcept {
    ui::StackSlot slot = ui::Auto;
    slot.minSize = width;
    slot.maxSize = width;
    slot.before = before;
    slot.alignment = ui::StackAlignment::Center;
    return slot;
}

} // namespace

ShellMissingReferences::ShellMissingReferences(Allocator& allocator, ShellAssetEditing& editing,
                                               SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), editing_(editing), shaper_(Move(shaper)), assets_(allocator),
      chosen_(allocator), drops_(allocator) {
}

ShellMissingReferences::~ShellMissingReferences() noexcept {
    CloseQuestion();
}

bool ShellMissingReferences::IsRefusal(const AssetDiagnostic& failure) const noexcept {
    if (failure.code != AssetDiagnosticCode::MissingDependency ||
        failure.error != ErrorCode::InvalidArgument) {
        return false;
    }

    const EditorPackageSet& set = editing_.Assets().Packages();
    const EditorPackageInfo* info = set.Find(failure.asset);
    return info != nullptr && set.FirstUnresolved(*info) != nullptr;
}

Result<void> ShellMissingReferences::Ask(const ui::Element& from, Span<const AssetId> refused,
                                         SaveCallback&& save, CancelCallback&& cancel) noexcept {
    if (IsPrompting()) {
        Log::Info(LogEditorFramework,
                  "The missing references prompt is already open; the request is ignored");
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Clear();
    Result<void> shown = Collect(refused);
    if (shown && assets_.IsEmpty()) {
        shown = Result<void>::Failure(ErrorCode::NotFound);
    }

    SharedPtr<ui::Element> content;
    if (shown) {
        auto built = BuildContent();
        if (built) {
            content = Move(built.Value());
        } else {
            shown = Result<void>::Failure(built.Error());
        }
    }

    if (shown) {
        auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
        if (dialog) {
            prompt_ = Move(dialog.Value());
        } else {
            shown = Result<void>::Failure(dialog.Error());
        }
    }

    if (shown) {
        // 순서는 MissingReferencesButton이다. 참조를 잃는 쪽이 기본이 되지 않게 취소가 초점을
        // 받는다.
        ui::CustomDialogButton buttons[] = {{.text = MissingReferencesRemoveText,
                                             .toolTip = MissingReferencesRemoveToolTip,
                                             .enabled = !chosen_.IsEmpty()},
                                            {.text = ui::CommonText::Cancel,
                                             .toolTip = MissingReferencesCancelToolTip,
                                             .role = ui::CustomDialogButtonRole::Cancel,
                                             .primary = true,
                                             .focus = true}};
        shown = prompt_->Initialize(
            {.title = MissingReferencesTitleText, .content = content, .buttons = buttons});
    }

    if (shown) {
        save_ = Move(save);
        cancel_ = Move(cancel);
        ShellMissingReferences* self = this;
        shown =
            prompt_->Show(from, ui::CustomDialog::ClosedCallback::CreateLambda(
                                    [self](int32 result) noexcept { self->HandleClosed(result); }));
    }

    if (!shown) {
        Log::Error(LogEditorFramework, "The missing references prompt could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
        Clear();
    }

    return shown;
}

void ShellMissingReferences::CloseQuestion() noexcept {
    if (IsPrompting()) {
        (void)prompt_->Close();
    }

    Clear();
}

bool ShellMissingReferences::IsPrompting() const noexcept {
    return prompt_ && prompt_->IsOpen();
}

ui::CustomDialog* ShellMissingReferences::Dialog() const noexcept {
    return IsPrompting() ? prompt_.Get() : nullptr;
}

Result<void> ShellMissingReferences::Collect(Span<const AssetId> refused) noexcept {
    const EditorPackageSet& set = editing_.Assets().Packages();
    for (const AssetId id : refused) {
        // 먼저 저장할 에셋이 막으면 id도 저장할 수 없다.
        Array<AssetId> saves(allocator_);
        Result<void> collected = set.PendingSaves(id, saves);
        if (collected) {
            collected = saves.TryPushBack(id);
        }

        bool isBlocked = false;
        for (usize at = 0; collected && at < saves.Size(); ++at) {
            bool hasRequired = false;
            collected = AddAsset(saves[at], hasRequired);
            isBlocked = isBlocked || hasRequired;
        }

        for (usize at = 0; collected && !isBlocked && at < saves.Size(); ++at) {
            collected = AddDrops(saves[at]);
        }

        if (collected && !isBlocked) {
            collected = chosen_.TryPushBack(id);
        }

        if (!collected) {
            return collected;
        }

        isComplete_ = isComplete_ && !isBlocked;
    }

    return Result<void>::Success();
}

Result<void> ShellMissingReferences::AddAsset(AssetId id, bool& hasRequired) noexcept {
    EditorPackageSet& set = editing_.Assets().Packages();
    const EditorPackageInfo* info = set.Find(id);
    if (info == nullptr) {
        return Result<void>::Success();
    }

    const MissingReferenceAsset* known = FindAsset(id);
    if (known == nullptr) {
        Array<EditorUnresolvedReference> references(allocator_);
        if (auto listed = set.ListUnresolved(*info, references); !listed) {
            return listed;
        }

        if (references.IsEmpty()) {
            return Result<void>::Success();
        }

        MissingReferenceAsset asset{
            .id = id, .path = String(allocator_), .rows = Array<MissingReferenceRow>(allocator_)};
        Result<void> built = asset.path.TryAssign(editing_.PathOf(id));
        for (usize at = 0; built && at < references.Size(); ++at) {
            EditorUnresolvedReference& reference = references[at];
            Text shown = ReferenceLocationText(allocator_, set.Registry(), set.Access(),
                                               reference.object, reference.location.View());
            built = asset.rows.TryPushBack(
                MissingReferenceRow{.target = reference.record.target,
                                    .location = Move(reference.location),
                                    .shownLocation = Move(shown),
                                    .type = TypeNameOf(reference.record.type),
                                    .isRequired = reference.isRequired});
        }

        if (built) {
            built = assets_.TryPushBack(Move(asset));
        }

        if (!built) {
            return built;
        }

        known = &assets_[assets_.Size() - 1];
    }

    for (const MissingReferenceRow& row : known->rows) {
        hasRequired = hasRequired || row.isRequired;
    }

    return Result<void>::Success();
}

Result<void> ShellMissingReferences::AddDrops(AssetId id) noexcept {
    const MissingReferenceAsset* asset = FindAsset(id);
    if (asset == nullptr) {
        return Result<void>::Success();
    }

    for (const MissingReferenceRow& row : asset->rows) {
        bool isKnown = false;
        for (const EditorApprovedDrop& drop : drops_) {
            isKnown = isKnown || (drop.package == id && drop.target == row.target);
        }

        if (!isKnown) {
            if (auto pushed =
                    drops_.TryPushBack(EditorApprovedDrop{.package = id, .target = row.target});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

const MissingReferenceAsset* ShellMissingReferences::FindAsset(AssetId id) const noexcept {
    for (const MissingReferenceAsset& asset : assets_) {
        if (asset.id == id) {
            return &asset;
        }
    }

    return nullptr;
}

Text ShellMissingReferences::TypeNameOf(TypeId type) const noexcept {
    auto lease = editing_.Assets().Packages().Registry().Types().Acquire(type);
    if (!lease) {
        return Text();
    }

    auto name = TypeDisplayName(lease.Value().Schema());
    return name ? Move(name.Value()) : Text();
}

Result<SharedPtr<ui::Element>> ShellMissingReferences::BuildContent() const noexcept {
    using Built = Result<SharedPtr<ui::Element>>;
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Built::Failure(column.Error());
    }

    auto message =
        ui::MakePlainLabel(allocator_, shaper_, MissingReferencesMessageText, ui::NormalFontSize);
    Result<void> built = message ? column.Value()->TryAddSlot(message.Value(), ui::Auto)
                                 : Result<void>::Failure(message.Error());
    for (usize at = 0; built && at < assets_.Size(); ++at) {
        const MissingReferenceAsset& asset = assets_[at];
        built = AddLabelRow(*column.Value(), Text::FromValue(asset.path.View()), ReferenceAssetGap);
        for (usize row = 0; built && row < asset.rows.Size(); ++row) {
            built = AddReferenceRow(*column.Value(), asset.rows[row]);
        }
    }

    return built ? Built::Success(Move(column.Value())) : Built::Failure(built.Error());
}

Result<void> ShellMissingReferences::AddLabelRow(ui::VerticalStack& column, const Text& text,
                                                 float before) const noexcept {
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!line) {
        return Result<void>::Failure(line.Error());
    }

    auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    // 긴 경로는 앞을 줄인다(에셋 이름이 뒤에 있다).
    auto built = ui::EnableEllipsis(*label.Value(), allocator_, shaper_, ui::NormalFontSize,
                                    ui::TextOverflow::Start);
    if (built) {
        built = line.Value()->TryAddSlot(label.Value(), FixedSlot(ReferencePathWidth, 0));
    }

    if (built) {
        ui::StackSlot slot = ui::Auto;
        slot.before = before;
        built = column.TryAddSlot(line.Value(), slot);
    }

    return built;
}

Result<void>
ShellMissingReferences::AddReferenceRow(ui::VerticalStack& column,
                                        const MissingReferenceRow& row) const noexcept {
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!line) {
        return Result<void>::Failure(line.Error());
    }

    StringBuilder<> target(allocator_);
    if (auto formatted = target.TryAppendFormat("{}", row.target); !formatted) {
        return formatted;
    }

    const auto addCell = [&](const Text& text, float width, float before,
                             ui::ColorSource color) noexcept {
        auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetColor(ui::ColorRef{
            .source = color, .slot = ui::ThemeSlot::White, .value = LinearColor{1, 1, 1, 1}});
        if (auto cut = ui::EnableEllipsis(*label.Value(), allocator_, shaper_, ui::NormalFontSize);
            !cut) {
            return cut;
        }

        return line.Value()->TryAddSlot(label.Value(), FixedSlot(width, before));
    };
    auto built = addCell(row.shownLocation, ReferenceLocationWidth, ReferenceIndent,
                         ui::ColorSource::Foreground);
    if (built) {
        built = addCell(row.type, ReferenceTypeWidth, ReferenceColumnGap,
                        ui::ColorSource::SubduedForeground);
    }

    if (built) {
        // 비운 채로 저장할 수 없는 칸은 찾는 데 쓸 id 대신 할 일을 보인다.
        built = row.isRequired ? addCell(Text(MissingReferencesRequiredText), ReferenceTargetWidth,
                                         ReferenceColumnGap, ui::ColorSource::Foreground)
                               : addCell(Text::FromValue(target.View()), ReferenceTargetWidth,
                                         ReferenceColumnGap, ui::ColorSource::SubduedForeground);
    }

    if (built) {
        ui::StackSlot slot = ui::Auto;
        slot.before = ReferenceRowGap;
        built = column.TryAddSlot(line.Value(), slot);
    }

    return built;
}

void ShellMissingReferences::HandleClosed(int32 result) noexcept {
    // 콜백이 다시 저장하다 새 물음을 열 수 있어 이 물음의 것을 먼저 옮긴다.
    SaveCallback save = Move(save_);
    CancelCallback cancel = Move(cancel_);
    Array<AssetId> chosen = Move(chosen_);
    const Array<EditorApprovedDrop> drops = Move(drops_);
    const bool isComplete = isComplete_;
    Clear();
    if (result != static_cast<int32>(MissingReferencesButton::Remove)) {
        Log::Info(LogEditorFramework, "The missing references prompt was canceled");
        cancel.ExecuteIfBound();
        return;
    }

    const EditorPackageSet& set = editing_.Assets().Packages();
    for (usize at = chosen.Size(); at-- > 0;) {
        if (set.Find(chosen[at]) == nullptr) {
            (void)chosen.TryRemoveAt(at);
        }
    }

    save.ExecuteIfBound(MissingReferencesAnswer{
        .assets = chosen.View(), .drops = drops.View(), .isComplete = isComplete});
}

void ShellMissingReferences::Clear() noexcept {
    prompt_.Reset();
    assets_.Clear();
    chosen_.Clear();
    drops_.Clear();
    isComplete_ = true;
    save_ = {};
    cancel_ = {};
}

} // namespace rocks::editor
