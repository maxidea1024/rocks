#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialUsageLayout.h"

#include "EditorMaterialLog.h"
#include "MaterialUsages.h"
#include "Parameters/MaterialParameterList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <RenderData/MaterialEnums.h>
#include <UiFramework/Controls/CheckBox.h>

namespace rocks::editor {

namespace {

constexpr StringView UsageField = "usage";
constexpr StringView UsageCategory = "Usage";
constexpr TextLiteral UsageCategoryText = Loc("MaterialEditor.UsedWith.Category", "Usage");
constexpr TextLiteral UnknownUsageToolTip =
    Loc("MaterialEditor.UsedWith.UnknownToolTip",
        "This material names a vertex input that is not in the list. Turn it off to stop compiling "
        "shaders for it.");
// 필드 없는 분류는 맨 뒤로 가므로 앞의 순서를 다시 적는다(Material.h의 PrioritizeCategories).
constexpr StringView UsageLeadingCategories[] = {"Material", "Layered Surface", UsageCategory};

// bool 칸의 복사 글이다(ReflectionText와 같다).
constexpr StringView UsedText = "true";
constexpr StringView UnusedText = "false";
constexpr usize UsageTextBytes = 160;

Guid FindUsageField() noexcept {
    for (const FieldSchema& field : GeneratedType<Material>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == UsageField) {
            return field.id;
        }
    }

    return {};
}

// 머티리얼에 read를 부른다. 읽지 못하면 그 오류다.
template <class Read>
Result<void> ReadMaterial(const EditDocument* document, ObjectHandle object,
                          const Read& read) noexcept {
    if (document == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ObjectRegistry& objects = document->History().Registry();
    auto borrowed = objects.Resolve<Material>(objects.OwnerAccess(), object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto material = borrowed.Value().Get();
    return material ? read(*material.Value()) : Result<void>::Failure(material.Error());
}

// usage를 isUsed로 맞추고 바뀌었는지를 돌려준다.
Result<bool> ApplyUsed(material::VertexInputUsage& usage, Name vertexInput, bool isUsed) noexcept {
    if (isUsed == material::ContainsVertexInput(usage, vertexInput)) {
        return Result<bool>::Success(false);
    }

    if (isUsed) {
        auto added = material::AddVertexInput(usage, vertexInput);
        return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
    }

    // 손으로 적은 옛 배열에는 같은 이름이 둘일 수 있다.
    for (usize index = usage.vertexInputs.Size(); index > 0; --index) {
        if (!(usage.vertexInputs[index - 1] == vertexInput)) {
            continue;
        }

        if (auto removed = usage.vertexInputs.TryRemoveAt(index - 1); !removed) {
            return Result<bool>::Failure(removed.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace

MaterialUsageLayout::MaterialUsageLayout(EditDocument& document, EditCommands& commands,
                                         ObjectHandle material) noexcept
    : document_(&document), commands_(&commands), material_(material) {
}

void MaterialUsageLayout::Release() noexcept {
    document_ = nullptr;
    commands_ = nullptr;
}

Result<void> MaterialUsageLayout::Build(InspectorLayoutBuilder& layout) noexcept {
    Allocator& allocator = layout.GetAllocator();
    Array<Name> declared(allocator);
    if (auto read = ReadMaterial(document_, material_,
                                 [&declared](const Material& material) noexcept {
                                     return declared.TryAppend(material.usage.vertexInputs.View());
                                 });
        !read) {
        return read;
    }

    platform_ = layout.RowUi().platform;
    NamePool& names = *layout.Registry().Names();
    auto defaultInput = names.TryIntern(material::StaticMeshVertexInputName);
    if (!defaultInput) {
        return Result<void>::Failure(defaultInput.Error());
    }

    defaultInput_ = defaultInput.Value();
    auto built = layout.HideField(UsageField);
    if (built) {
        built = layout.SortCategories(UsageLeadingCategories);
    }

    for (const MaterialUsage& usage : MaterialUsages()) {
        if (!built) {
            return built;
        }

        auto name = names.TryIntern(usage.vertexInput);
        built = name ? AddRow(layout, name.Value(), &usage) : Result<void>::Failure(name.Error());
    }

    for (usize index = 0; built && index < declared.Size(); ++index) {
        const auto text = names.Acquire(declared[index]);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        bool isListed = FindMaterialUsage(text.Value().View()) != nullptr;
        for (usize before = 0; before < index; ++before) {
            isListed = isListed || declared[before] == declared[index];
        }

        if (!isListed) {
            built = AddRow(layout, declared[index], nullptr);
        }
    }

    return built;
}

Result<void> MaterialUsageLayout::AddRow(InspectorLayoutBuilder& layout, Name vertexInput,
                                         const MaterialUsage* usage) noexcept {
    const auto name = layout.Registry().Names()->Acquire(vertexInput);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    StringBuilder<UsageTextBytes> tag(layout.GetAllocator());
    if (auto named = AppendEscapedMaterialName(tag, name.Value().View()); !named) {
        return named;
    }

    const WeakPtr<MaterialUsageLayout> weak = WeakFromThis();
    const bool isDefault = vertexInput == defaultInput_;
    InspectorCustomRow row;
    row.tag = tag.View();
    row.name = usage != nullptr ? Text(usage->usedWith) : Text::FromValue(name.Value().View());
    row.filterText = row.name.Clone();
    row.toolTip = Text(usage != nullptr ? usage->toolTip : UnknownUsageToolTip);
    row.categoryName = Text(UsageCategoryText);
    row.advanced = isDefault;
    row.editsTargets = true;
    row.makeValue =
        InspectorRowFactory::CreateLambda([weak, vertexInput](Allocator& cells) noexcept {
            const SharedPtr<MaterialUsageLayout> self = weak.Lock();
            return self ? self->MakeCell(cells, vertexInput)
                        : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        });
    // UI 머티리얼은 Static Mesh만 보인다(UE FMaterialDetailCustomization).
    row.visible = Delegate<bool()>::CreateLambda([weak, isDefault]() noexcept {
        const SharedPtr<MaterialUsageLayout> self = weak.Lock();
        return isDefault || !self || !self->IsUserInterface();
    });
    row.reset = Delegate<void()>::CreateLambda([weak, vertexInput]() noexcept {
        if (const SharedPtr<MaterialUsageLayout> self = weak.Lock()) {
            (void)self->SetUsed(vertexInput, vertexInput == self->defaultInput_);
        }
    });
    row.resetVisible = Delegate<bool()>::CreateLambda([weak, vertexInput]() noexcept {
        const SharedPtr<MaterialUsageLayout> self = weak.Lock();
        return self && self->Differs(vertexInput);
    });
    if (platform_.writeClipboardText != nullptr) {
        row.copy = Delegate<void()>::CreateLambda([weak, vertexInput]() noexcept {
            if (const SharedPtr<MaterialUsageLayout> self = weak.Lock()) {
                self->Copy(vertexInput);
            }
        });
    }

    if (platform_.readClipboardText != nullptr) {
        row.paste = Delegate<void()>::CreateLambda([weak, vertexInput]() noexcept {
            if (const SharedPtr<MaterialUsageLayout> self = weak.Lock()) {
                self->Paste(vertexInput);
            }
        });
    }

    return layout.AddCustomRow(UsageCategory, Move(row));
}

Result<SharedPtr<ui::Element>> MaterialUsageLayout::MakeCell(Allocator& allocator,
                                                             Name vertexInput) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return ElementResult::Failure(check.Error());
    }

    // undo와 다른 화면의 편집도 따라가게 값을 묶는다.
    const WeakPtr<MaterialUsageLayout> weak = WeakFromThis();
    check.Value()->BindState(
        Delegate<ui::CheckState()>::CreateLambda([weak, vertexInput]() noexcept {
            const SharedPtr<MaterialUsageLayout> self = weak.Lock();
            return self ? self->StateOf(vertexInput) : ui::CheckState::Indeterminate;
        }));
    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak, vertexInput](ui::CheckState state) noexcept {
            if (const SharedPtr<MaterialUsageLayout> self = weak.Lock()) {
                (void)self->SetUsed(vertexInput, state == ui::CheckState::Checked);
            }
        }));
    return ElementResult::Success(check.Value());
}

ui::CheckState MaterialUsageLayout::StateOf(Name vertexInput) const noexcept {
    ui::CheckState state = ui::CheckState::Indeterminate;
    (void)ReadMaterial(document_, material_, [&](const Material& material) noexcept {
        state = material::ContainsVertexInput(material.usage, vertexInput)
                    ? ui::CheckState::Checked
                    : ui::CheckState::Unchecked;
        return Result<void>::Success();
    });
    return state;
}

Result<void> MaterialUsageLayout::SetUsed(Name vertexInput, bool isUsed) noexcept {
    if (document_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ObjectRegistry& objects = document_->History().Registry();
    const auto name = objects.Names()->Acquire(vertexInput);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    const MaterialUsage* usage = FindMaterialUsage(name.Value().View());
    const Text label =
        usage != nullptr ? Text(usage->usedWith) : Text::FromValue(name.Value().View());
    StringBuilder<UsageTextBytes> title(objects.ObjectAllocator());
    if (auto written = title.TryAppendFormat("Set {}", label.SourcePattern()); !written) {
        return written;
    }

    return SetUsed(vertexInput, isUsed, title.View());
}

Result<void> MaterialUsageLayout::SetUsed(Name vertexInput, bool isUsed,
                                          StringView title) noexcept {
    if (document_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ObjectRegistry& objects = document_->History().Registry();
    const Guid fields[] = {FindUsageField()};
    CommandHeader header;
    header.document = document_->Id();
    header.expectedRevision = AnyRevision;
    const CommandResult result = commands_->EditFields(
        header, Span<const ObjectHandle>(&material_, 1), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
                auto borrowed = objects.ResolveForWrite<Material>(objects.OwnerAccess(), object);
                if (!borrowed) {
                    return Result<bool>::Failure(borrowed.Error());
                }

                auto material = borrowed.Value().Get();
                return material ? ApplyUsed(material.Value()->usage, vertexInput, isUsed)
                                : Result<bool>::Failure(material.Error());
            }),
        title);
    if (result.IsSuccess()) {
        return Result<void>::Success();
    }

    Log::Warning(LogEditorMaterial,
                 "'{Title}' could not change the material usage: {Status} ({Issue}, {Error})",
                 title, CommandStatusName(result.status), CommandIssueName(result.issue),
                 ErrorCodeName(result.error));
    // 까닭 코드가 없는 거절(읽기 전용 등)도 실패다.
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

bool MaterialUsageLayout::Differs(Name vertexInput) const noexcept {
    const ui::CheckState normal =
        vertexInput == defaultInput_ ? ui::CheckState::Checked : ui::CheckState::Unchecked;
    const ui::CheckState state = StateOf(vertexInput);
    return state != ui::CheckState::Indeterminate && state != normal;
}

bool MaterialUsageLayout::IsUserInterface() const noexcept {
    bool isUserInterface = false;
    (void)ReadMaterial(document_, material_, [&](const Material& material) noexcept {
        isUserInterface = material.traits.domain == MaterialDomain::UserInterface;
        return Result<void>::Success();
    });
    return isUserInterface;
}

void MaterialUsageLayout::Copy(Name vertexInput) const noexcept {
    const ui::CheckState state = StateOf(vertexInput);
    if (state == ui::CheckState::Indeterminate) {
        return;
    }

    if (auto copied =
            platform_.writeClipboardText(state == ui::CheckState::Checked ? UsedText : UnusedText);
        !copied) {
        Log::Warning(LogEditorMaterial, "The material usage could not be copied ({Error})",
                     ErrorCodeName(copied.Error()));
    }
}

void MaterialUsageLayout::Paste(Name vertexInput) noexcept {
    if (document_ == nullptr) {
        return;
    }

    String clipboard(document_->History().Registry().ObjectAllocator());
    if (auto read = platform_.readClipboardText(clipboard); !read) {
        Log::Warning(LogEditorMaterial, "The material usage could not read the clipboard ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    const StringView text = clipboard.View().TrimAscii();
    const bool isUsed = EqualsIgnoringAsciiCase(text, UsedText);
    if (!isUsed && !EqualsIgnoringAsciiCase(text, UnusedText)) {
        Log::Warning(
            LogEditorMaterial,
            "The clipboard text cannot be pasted into a material usage; it must be true or "
            "false");
        return;
    }

    (void)SetUsed(vertexInput, isUsed);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
