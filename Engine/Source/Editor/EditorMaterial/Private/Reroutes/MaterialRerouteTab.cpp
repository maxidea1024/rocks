#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialRerouteTab.h"

#include "../EditorMaterialLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <GraphView/GraphPalette.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphReadView.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral RerouteTabEmptyText =
    Loc("MaterialEditor.Reroutes.Empty",
        "Add a Named Reroute Declaration node to the graph to list it here.");
constexpr TextLiteral RerouteTabSelectUsagesText =
    Loc("MaterialEditor.Reroutes.SelectUsages", "Select Named Reroute Usages");
constexpr TextLiteral RerouteTabSelectUsagesToolTipText =
    Loc("MaterialEditor.Reroutes.SelectUsagesToolTip",
        "Find all usage nodes of this named reroute and show them in Find Results");

} // namespace

MaterialRerouteTab::MaterialRerouteTab(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

MaterialRerouteTab::~MaterialRerouteTab() noexcept {
    Stop();
}

Result<void> MaterialRerouteTab::Start(MaterialRerouteTabArgs&& args) noexcept {
    if (list_ || args.document == nullptr || !args.model || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<GraphPalette>::TryMake(allocator_, allocator_, args.shaper);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    auto ready = list.Value()->Initialize();
    if (ready) {
        ready = list.Value()->SetEmptyText(Text(RerouteTabEmptyText));
    }

    if (!ready) {
        return ready;
    }

    list.Value()->SetSwatchSource(GraphPalette::SwatchSource::CreateLambda(
        [this](const nodegraph::GraphActionEntry& entry) noexcept {
            const material::MaterialRerouteDeclaration* declaration = entries_.Find(entry.hostItem);
            return declaration != nullptr ? Optional<LinearColor>(declaration->color)
                                          : Optional<LinearColor>();
        }));
    list.Value()->SetOnEntryActivated(GraphPalette::EntryHandler::CreateLambda(
        [this](const nodegraph::GraphActionEntry& entry) noexcept {
            if (const auto* declaration = entries_.Find(entry.hostItem)) {
                showDeclaration_.ExecuteIfBound(
                    MaterialNodePlace{.graph = declaration->graph, .node = declaration->node});
            }
        }));
    list.Value()->SetOnExtendEntryMenu(
        GraphPalette::EntryMenuHandler::CreateRaw(this, &MaterialRerouteTab::ExtendMenu));
    list_ = Move(list.Value());
    document_ = args.document;
    model_ = Move(args.model);
    showDeclaration_ = Move(args.showDeclaration);
    showUsages_ = Move(args.showUsages);
    readRevision_ = 0;
    return Result<void>::Success();
}

void MaterialRerouteTab::ExtendMenu(const nodegraph::GraphActionEntry& entry,
                                    ui::MenuBuilder& menu) noexcept {
    // 메뉴가 열린 채 이 객체가 멈출 수 있다. Stop이 메뉴를 닫는다.
    menu.AddEntry(
        Text(RerouteTabSelectUsagesText),
        {.execute = Delegate<void()>::CreateLambda([this, declaration = entry.hostItem]() noexcept {
             showUsages_.ExecuteIfBound(declaration);
         }),
         .toolTip = Text(RerouteTabSelectUsagesToolTipText)});
}

void MaterialRerouteTab::Stop() noexcept {
    if (list_ && document_ != nullptr) {
        // 탭 생성기가 쥔 목록은 이 객체보다 오래 살 수 있다. 빌린 글을 놓게 한다.
        list_->EntryMenu()->Close();
        list_->SetOnExtendEntryMenu({});
        list_->SetOnEntryActivated({});
        list_->SetSwatchSource({});
        (void)list_->SetEntries({});
    }

    showDeclaration_ = {};
    showUsages_ = {};
    model_.Reset();
    document_ = nullptr;
}

bool MaterialRerouteTab::NeedsFrames(bool canRead, bool isShown) const noexcept {
    return document_ != nullptr && canRead && isShown && document_->Revision() != readRevision_;
}

void MaterialRerouteTab::Update(bool canRead, bool isShown) noexcept {
    if (!NeedsFrames(canRead, isShown)) {
        return;
    }

    const uint64 revision = document_->Revision();
    const Result<void> refreshed = Refresh();
    if (!refreshed && refreshed.Error() == ErrorCode::Busy) {
        // 다음 프레임에 다시 한다.
        return;
    }

    // 실패해도 문서가 바뀔 때까지 다시 하지 않는다.
    readRevision_ = revision;
    if (!refreshed) {
        Log::Error(LogEditorMaterial, "The named reroutes could not be listed ({Error})",
                   ErrorCodeName(refreshed.Error()));
    }
}

Result<void> MaterialRerouteTab::Refresh() noexcept {
    MaterialRerouteEntries next(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto collected = next.Collect(read.Value().View()); !collected) {
            return collected;
        }
    }

    if (next.IsSame(entries_)) {
        return Result<void>::Success();
    }

    Array<nodegraph::GraphActionEntry> listed(allocator_);
    if (auto added = next.AppendTo({}, listed); !added) {
        return added;
    }

    // 목록은 새 항목을 받을 때까지 앞 항목의 글을 읽는다.
    MaterialRerouteEntries previous = Move(entries_);
    entries_ = Move(next);
    auto shown = list_->SetEntries(listed.View());
    if (!shown) {
        // 비워 두면 다음 갱신이 같은 선언이어도 목록을 다시 채운다.
        (void)list_->SetEntries({});
        entries_ = MaterialRerouteEntries(allocator_);
    }

    return shown;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
