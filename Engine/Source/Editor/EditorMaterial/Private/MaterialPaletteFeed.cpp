#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPaletteFeed.h"

#include "EditorMaterialLog.h"
#include "GraphTools/MaterialConvertEntries.h"
#include "GraphTools/MaterialOperatorEdit.h"
#include "MaterialFunctionLibrary.h"
#include "MaterialNodeFavorites.h"
#include "MaterialNodeKeys.h"
#include "MaterialPalette.h"
#include "Reroutes/MaterialRerouteEntries.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphCommentAction.h>
#include <GraphView/GraphPalette.h>
#include <GraphView/GraphViewModel.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// 분류 이름은 노드 등록부의 것과 같은 영어 글이다(UE "Favorites").
constexpr StringView MaterialFavoritesCategory = "Favorites";
constexpr StringView MaterialReroutesCategory = "Named Reroutes";

} // namespace

MaterialPaletteFeed::MaterialPaletteFeed(Allocator& allocator) noexcept
    : allocator_(allocator), expressions_(allocator), converts_(allocator) {
}

MaterialPaletteFeed::~MaterialPaletteFeed() noexcept {
    Stop();
}

Result<void> MaterialPaletteFeed::Start(const Sources& sources, GraphCanvas& canvas,
                                        const SharedPtr<ui::TextShaper>& shaper) noexcept {
    if (palette_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const NamePool& names = sources.registry.Names();
    auto call = names.TryFind(material::MaterialFunctionCallNodeTypeName);
    if (!call) {
        Log::Error(LogEditorMaterial,
                   "The material node registry has no {Type} node type; the material editor does "
                   "not open",
                   material::MaterialFunctionCallNodeTypeName);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 머티리얼과 함수는 쓸 수 있는 노드가 다르다.
    Name domain;
    {
        auto read = canvas.Model() ? canvas.Model()->Read()
                                   : Result<GraphViewRead>::Failure(ErrorCode::InvalidArgument);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        domain = read.Value().Document().domain;
    }

    auto palette = SharedPtr<MaterialPalette>::TryMake(allocator_, allocator_, shaper);
    auto functions = UniquePtr<MaterialFunctionLibrary>::TryMake(
        allocator_, allocator_, sources.index, sources.editedFunction);
    auto reroutes = UniquePtr<MaterialRerouteEntries>::TryMake(allocator_, allocator_);
    if (!palette || !functions || !reroutes) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto ready = palette.Value()->Initialize(); !ready) {
        return ready;
    }

    if (auto refreshed = functions.Value()->Refresh(); !refreshed) {
        return Result<void>::Failure(refreshed.Error());
    }

    functionCallType_ = call.Value();
    functions_ = Move(functions.Value());
    reroutes_ = Move(reroutes.Value());
    palette_ = Move(palette.Value());
    registry_ = &sources.registry;
    nodes_ = &sources.nodes;
    favorites_ = sources.favorites;
    auto started = CollectExpressions(sources, domain);
    if (started) {
        started = ShowExpressions();
    }

    if (started) {
        started = ShowFunctions();
    }

    if (started && sources.events != nullptr) {
        auto subscribed = sources.events->Subscribe(ShellAssetEvents::Listener::CreateLambda(
            [this](uint64) noexcept { RefreshFunctions(); }));
        started = subscribed ? Result<void>::Success() : Result<void>::Failure(subscribed.Error());
        if (subscribed) {
            events_ = sources.events;
            eventsHandle_ = subscribed.Value();
        }
    }

    if (!started) {
        Stop();
        palette_.Reset();
        functions_ = nullptr;
        return started;
    }

    canvas_ = &canvas;
    if (auto connected = ConnectKeys(sources, canvas); !connected) {
        Stop();
        palette_.Reset();
        functions_ = nullptr;
        return connected;
    }

    canvas.SetMenuEntrySource(GraphCanvas::MenuEntrySource::CreateLambda(
        [this](const nodegraph::GraphMenuQuery& query,
               Array<nodegraph::GraphActionEntry>& entries) noexcept {
            return AppendMenuEntries(query, entries);
        }));
    return Result<void>::Success();
}

void MaterialPaletteFeed::Stop() noexcept {
    if (events_ != nullptr) {
        events_->Unsubscribe(eventsHandle_);
        events_ = nullptr;
    }

    if (canvas_ != nullptr) {
        canvas_->SetNodeKeySource({});
        canvas_->SetMenuEntrySource({});
        canvas_->CloseActionMenu();
        canvas_ = nullptr;
    }

    // 탭 생성기가 쥔 Palette는 이 객체보다 오래 살 수 있다. 등록부와 함수 목록의 글을 놓게 한다.
    if (palette_) {
        palette_->Actions()->SetKeyTextSource({});
        (void)palette_->SetExpressions({});
        (void)palette_->SetFunctions({});
    }

    expressions_.Clear();
    converts_.Clear();
    favorites_ = nullptr;
    keys_.Reset();
}

void MaterialPaletteFeed::Update() noexcept {
    if (favorites_ == nullptr || favoritesRevision_ == favorites_->Revision()) {
        return;
    }

    // 실패해도 프레임마다 다시 하지 않는다.
    if (auto shown = ShowExpressions(); !shown) {
        Log::Warning(LogEditorMaterial, "The favorite nodes could not be listed ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> MaterialPaletteFeed::ConnectKeys(const Sources& sources,
                                              GraphCanvas& canvas) noexcept {
    if (!sources.nodeCommands || sources.bindings == nullptr) {
        return Result<void>::Success();
    }

    auto keys = UniquePtr<MaterialNodeKeys>::TryMake(allocator_, allocator_);
    if (!keys) {
        return Result<void>::Failure(keys.Error());
    }

    GraphPalette* actions = palette_->Actions();
    if (auto started =
            keys.Value()->Start(sources.registry, sources.nodeCommands, *sources.bindings,
                                MaterialNodeKeys::ChangedHandler::CreateLambda(
                                    [actions]() noexcept { actions->RefreshKeyTexts(); }));
        !started) {
        return started;
    }

    keys_ = Move(keys.Value());
    canvas.SetNodeKeySource(GraphCanvas::NodeKeySource::CreateLambda(
        [this](const ui::KeyChord& chord) noexcept { return keys_->EntryOf(chord); }));
    actions->SetKeyTextSource(
        GraphActionKeyText::CreateLambda([this](const nodegraph::GraphActionEntry& entry) noexcept {
            return keys_->TextOf(entry);
        }));
    actions->RefreshKeyTexts();
    return Result<void>::Success();
}

Result<void> MaterialPaletteFeed::CollectExpressions(const Sources& sources, Name domain) noexcept {
    Array<nodegraph::GraphActionEntry> listed(allocator_);
    if (auto collected =
            nodegraph::CollectNodeTypeActions(sources.registry, domain, allocator_, listed);
        !collected) {
        return collected;
    }

    // 결과 노드는 늘 하나 있으므로 목록에서 뺀다(UE는 식이 아니라 목록에 없다). 주석은 식 목록에
    // 든다(UE GetPaletteActions).
    for (const nodegraph::GraphActionEntry& entry : listed) {
        const material::MaterialNodeDefinition* definition = sources.nodes.Find(entry.nodeType);
        if (definition != nullptr &&
            material::HasNodeFlag(definition->flags,
                                  material::MaterialNodeFlags::HiddenFromPalette)) {
            continue;
        }

        if (auto added = expressions_.TryPushBack(entry); !added) {
            return added;
        }

        if (definition != nullptr && definition->type == MaterialConvertNodeType) {
            if (auto added = AppendMaterialConvertEntries(entry, converts_); !added) {
                return added;
            }
        }
    }

    if (auto added = expressions_.TryAppend(converts_.View()); !added) {
        return added;
    }

    return expressions_.TryPushBack(MakeCommentAction(false));
}

Result<void> MaterialPaletteFeed::ShowExpressions() noexcept {
    favoritesRevision_ = favorites_ != nullptr ? favorites_->Revision() : 0;
    Array<nodegraph::GraphActionEntry> entries(allocator_);
    if (auto copied = entries.TryAppend(expressions_.View()); !copied) {
        return copied;
    }

    if (auto added = AppendFavorites(entries); !added) {
        return added;
    }

    return palette_->SetExpressions(entries.View());
}

Result<void>
MaterialPaletteFeed::AppendFavorites(Array<nodegraph::GraphActionEntry>& entries) const noexcept {
    if (favorites_ == nullptr) {
        return Result<void>::Success();
    }

    const usize own = entries.Size();
    for (const String& favorite : favorites_->Types()) {
        // 지금 없는 종류는 건너뛴다(이름은 설정에 남는다).
        const auto type = registry_->Names().TryFind(favorite.View());
        for (usize index = 0; type && index < own; ++index) {
            nodegraph::GraphActionEntry entry = entries[index];
            if (entry.kind != nodegraph::GraphActionKind::NodeType ||
                entry.nodeType != type.Value() || !(entry.hostItem == Guid{})) {
                continue;
            }

            entry.category = MaterialFavoritesCategory;
            entry.order = static_cast<uint32>(entries.Size());
            if (auto added = entries.TryPushBack(entry); !added) {
                return added;
            }

            break;
        }
    }

    return Result<void>::Success();
}

Result<void>
MaterialPaletteFeed::AppendMenuEntries(const nodegraph::GraphMenuQuery& query,
                                       Array<nodegraph::GraphActionEntry>& entries) noexcept {
    if (auto added = AppendFavorites(entries); !added) {
        return added;
    }

    if (auto added =
            AppendConnectableConvertEntries(allocator_, *nodes_, query, converts_.View(), entries);
        !added) {
        return added;
    }

    if (auto added = AppendReroutes(query, entries); !added) {
        return added;
    }

    if (query.fromPins.IsEmpty()) {
        return functions_->AppendAll(functionCallType_, entries);
    }

    if (query.view == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 메뉴의 다른 종류와 같이 첫 핀으로 거른다.
    const nodegraph::GraphMenuPin& from = query.fromPins[0];
    const nodegraph::Graph* graph = query.view->FindGraph(query.graph);
    const nodegraph::GraphNode* node =
        graph != nullptr ? query.view->FindNode(*graph, from.pin.node) : nullptr;
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    nodegraph::PinList pins(allocator_);
    if (auto collected = query.view->CollectPins(*graph, *node, pins); !collected) {
        return collected;
    }

    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        if (pin.key == from.pin.pin && pin.direction == from.direction) {
            return functions_->AppendConnectable(functionCallType_, pin.type, pin.direction,
                                                 entries);
        }
    }

    // 정의에서 사라진 핀(고아)과는 새로 이을 수 없다.
    return Result<void>::Success();
}

Result<void>
MaterialPaletteFeed::AppendReroutes(const nodegraph::GraphMenuQuery& query,
                                    Array<nodegraph::GraphActionEntry>& entries) noexcept {
    if (query.view == nullptr || (!query.fromPins.IsEmpty() &&
                                  query.fromPins[0].direction != nodegraph::PinDirection::Input)) {
        return Result<void>::Success();
    }

    // 앞 메뉴는 닫혔다(캔버스가 새 메뉴의 항목을 모으기 전에 닫는다).
    if (auto collected = reroutes_->Collect(*query.view); !collected) {
        return collected;
    }

    return reroutes_->AppendTo(MaterialReroutesCategory, entries);
}

void MaterialPaletteFeed::RefreshFunctions() noexcept {
    auto refreshed = functions_->Refresh();
    if (refreshed && refreshed.Value()) {
        functionsPending_ = true;
    }

    if (refreshed && !functionsPending_) {
        return;
    }

    auto shown = refreshed ? Result<void>::Success() : Result<void>::Failure(refreshed.Error());
    if (shown) {
        // 열린 메뉴는 바뀌기 전 목록의 글을 빌리고 있다.
        canvas_->CloseActionMenu();
        shown = ShowFunctions();
    }

    if (!shown) {
        Log::Warning(LogEditorMaterial,
                     "The material function list could not be refreshed ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> MaterialPaletteFeed::ShowFunctions() noexcept {
    functionsPending_ = true;
    Array<nodegraph::GraphActionEntry> entries(allocator_);
    if (auto listed = functions_->AppendAll(functionCallType_, entries); !listed) {
        // 앞 목록의 글을 가리키는 항목을 남기지 않는다.
        (void)palette_->SetFunctions({});
        return listed;
    }

    auto shown = palette_->SetFunctions(entries.View());
    functionsPending_ = !shown;
    return shown;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
