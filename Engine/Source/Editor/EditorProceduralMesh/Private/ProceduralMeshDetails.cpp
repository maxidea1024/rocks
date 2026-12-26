#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorProceduralMeshLog.h"
#include "ProceduralMeshDetails.h"
#include "ShellStaticMeshDialogs.h"
#include "StaticMeshConversion.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ProceduralMeshCategoryText =
    Loc("ProceduralMeshEditor.Details.Category", "Procedural Mesh");
constexpr TextLiteral CreateStaticMeshText =
    Loc("ProceduralMeshEditor.Details.CreateStaticMesh", "Create Static Mesh");
constexpr TextLiteral CreateStaticMeshToolTipText =
    Loc("ProceduralMeshEditor.Details.CreateStaticMeshToolTip",
        "Saves the current shape of this component as a new static mesh asset. The component does "
        "not change.");

// 단추 행 하나의 상태다. 행의 delegate와 단추가 나눠 쥔다. registry는 보기의 문서가 쥐고, 문서가
// 닫히면 보기가 행을 놓는다.
struct ConversionRow {
    ConversionRow(Allocator& allocatorIn, ObjectRegistry& registryIn,
                  const ObjectAccessContext& accessIn, ObjectHandle componentIn,
                  const InspectorRowUi& uiIn,
                  const SharedPtr<StaticMeshConversionDialogs>& dialogsIn) noexcept
        : allocator(allocatorIn), registry(registryIn), access(accessIn), component(componentIn),
          ui(uiIn), dialogs(dialogsIn) {
    }

    // 저장할 수 있는지다. 클래스 기본값 화면의 컴포넌트는 World에 없다.
    bool CanConvert() const noexcept {
        auto borrowed = registry.Resolve<ProceduralMeshComponent>(access, component);
        if (!borrowed) {
            return false;
        }

        auto mesh = borrowed.Value().Get();
        return mesh && mesh.Value()->HasWorld() && ui.assets.assets->IsOpen();
    }

    void Convert(const ui::Element& from) const noexcept {
        auto borrowed = registry.Resolve<ProceduralMeshComponent>(access, component);
        if (!borrowed || !CanConvert()) {
            Log::Warning(LogEditorProceduralMesh,
                         "The procedural mesh component is no longer available to save as a "
                         "static mesh");
            return;
        }

        if (auto mesh = borrowed.Value().Get()) {
            StartStaticMeshConversion(allocator, *mesh.Value(), from, *ui.assets.assets, dialogs);
        }
    }

    Allocator& allocator;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    ObjectHandle component;
    InspectorRowUi ui;
    SharedPtr<StaticMeshConversionDialogs> dialogs;
};

Result<SharedPtr<ui::Element>> MakeConversionCell(Allocator& allocator,
                                                  const SharedPtr<ConversionRow>& row) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto holder =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label =
        ui::MakePlainLabel(allocator, row->ui.shaper, Text(CreateStaticMeshText), row->ui.fontSize);
    if (!holder || !button || !label) {
        return ElementResult::Failure(!holder   ? holder.Error()
                                      : !button ? button.Error()
                                                : label.Error());
    }

    // 누르는 동안 단추는 살아 있다.
    const ui::Button* pressed = button.Value().Get();
    auto made =
        button.Value()->Construct({.content = label.Value(),
                                   .horizontalAlignment = ui::StackAlignment::Center,
                                   .verticalAlignment = ui::StackAlignment::Center,
                                   .onClicked = Delegate<void()>::CreateLambda(
                                       [row, pressed]() noexcept { row->Convert(*pressed); })});
    if (made) {
        made = ui::SetTextToolTip(*button.Value(), allocator, row->ui.shaper,
                                  Text(CreateStaticMeshToolTipText));
    }

    if (made) {
        made =
            holder.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    return made ? ElementResult::Success(holder.Value()) : ElementResult::Failure(made.Error());
}

// 이름 칸은 비운다. 단추 글자가 이름이다.
Result<SharedPtr<ui::Element>> MakeBlankNameCell(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto blank =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    return blank ? ElementResult::Success(blank.Value()) : ElementResult::Failure(blank.Error());
}

} // namespace

Result<void> LayoutProceduralMesh(InspectorLayoutBuilder& layout) noexcept {
    const InspectorRowUi& ui = layout.RowUi();
    if (layout.Targets().IsEmpty() || ui.assets.assets == nullptr ||
        ui.assets.browsing == nullptr || !ui.shaper) {
        return Result<void>::Success();
    }

    // 보기를 닫아도 경로 대화 상자는 남을 수 있다. 저장할 에셋 세션의 allocator를 쓴다.
    Allocator& allocator = ui.assets.assets->Packages().Registry().ObjectAllocator();
    auto dialogs = SharedPtr<ShellStaticMeshDialogs>::TryMake(
        allocator, allocator, *ui.assets.browsing, ui.shaper, ui.platform);
    if (!dialogs) {
        return Result<void>::Failure(dialogs.Error());
    }

    auto made =
        SharedPtr<ConversionRow>::TryMake(allocator, allocator, layout.Registry(), layout.Access(),
                                          layout.Targets()[0], ui, dialogs.Value());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto edited =
            layout.EditCategory(ProceduralMeshCategory, InspectorCategoryPriority::Default,
                                Text(ProceduralMeshCategoryText));
        !edited) {
        return edited;
    }

    InspectorCustomRow row;
    row.tag = CreateStaticMeshRowTag;
    row.name = Text(CreateStaticMeshText);
    row.enabled = Delegate<bool()>::CreateLambda(
        [state = made.Value()]() noexcept { return state->CanConvert(); });
    row.makeName = InspectorRowFactory::CreateStatic(&MakeBlankNameCell);
    row.makeValue =
        InspectorRowFactory::CreateLambda([state = made.Value()](Allocator& cells) noexcept {
            return MakeConversionCell(cells, state);
        });
    return layout.AddCustomRow(ProceduralMeshCategory, Move(row));
}

Result<void> RegisterProceduralMeshLayout(InspectorClassLayouts& layouts) noexcept {
    return layouts.Register(ObjectTypeIdOf<ProceduralMeshComponent>(), ProceduralMeshLayoutOwner,
                            &LayoutProceduralMesh);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
