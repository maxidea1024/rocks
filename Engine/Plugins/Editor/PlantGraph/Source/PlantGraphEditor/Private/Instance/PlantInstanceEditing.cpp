#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantInstanceEditing.h"

#include "../Parameters/PlantParameterHash.h"
#include "../PlantGraphEditorLog.h"
#include "PlantInstanceValue.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraph/PlantGraphInstance.generated.h>
#include <PlantGraph/PlantGraphInstance.h>

namespace rocks::plant {

namespace {

constexpr StringView OverridesFieldName = "overrides";
constexpr TextLiteral SetValueTitle =
    Loc("PlantGraphEditor.Transaction.SetInstanceValue", "Set Parameter");

Result<void> RefuseInstanceEdit(const editor::CommandResult& result, StringView title) noexcept {
    Log::Warning(LogPlantGraphEditor,
                 "The plant graph instance edit '{Title}' was not made: {Status} ({Issue}, "
                 "{Error})",
                 title, editor::CommandStatusName(result.status),
                 editor::CommandIssueName(result.issue), ErrorCodeName(result.error));
    return Result<void>::Failure(result.error == ErrorCode::None ? ErrorCode::PermissionDenied
                                                                 : result.error);
}

usize FindOverrideIndex(Span<const PlantParameterOverride> overrides, const Guid& id) noexcept {
    usize index = 0;
    while (index < overrides.Size() && overrides[index].id != id) {
        ++index;
    }

    return index;
}

FieldValue NumberField(Allocator& allocator, double number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float64;
    value.float64 = number;
    return value;
}

template <class T>
void AddToHash(ContentHasher& hasher, const T& value) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(T)));
}

void AddToHash(ContentHasher& hasher, StringView text) noexcept {
    AddToHash(hasher, static_cast<uint64>(text.ByteCount()));
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// 인스턴스의 줄을 정하는 것이다.
ContentHash HashInstanceRows(const PlantGraph* graph, const PlantGraphInstance& instance) noexcept {
    ContentHasher hasher;
    AddToHash(hasher, instance.graph.asset);
    AddToHash(hasher, static_cast<uint32>(graph != nullptr ? 1 : 0));
    if (graph != nullptr) {
        AddToHash(hasher, HashPlantParameterRows(graph->parameters.View()));
        for (const PlantGraphParameter& parameter : graph->parameters) {
            AddToHash(hasher, parameter.tooltip.View());
            // 줄의 경고다.
            const PlantInstanceValue value =
                ReadPlantInstanceValue(parameter, instance.overrides.View());
            AddToHash(hasher, value.issue);
        }
    }

    // 그래프에 없는 값만 따로 줄이 있다. 있는 값을 처음 적을 때 줄을 다시 지으면 입력 칸의 초점을
    // 잃는다.
    for (const PlantParameterOverride& value : instance.overrides) {
        bool isUsed = false;
        for (usize at = 0; graph != nullptr && at < graph->parameters.Size(); ++at) {
            isUsed = isUsed || graph->parameters[at].id == value.id;
        }

        if (!isUsed) {
            AddToHash(hasher, value.id);
        }
    }

    return hasher.Finish();
}

// 인스턴스가 적은 값이다.
ContentHash HashInstanceValues(const PlantGraphInstance& instance) noexcept {
    ContentHasher hasher;
    for (const PlantParameterOverride& value : instance.overrides) {
        AddToHash(hasher, value.id);
        AddToHash(hasher, value.type);
        AddToHash(hasher, value.number);
        AddToHash(hasher, value.object.asset);
        AddToHash(hasher, value.object.objectPath.View());
    }

    return hasher.Finish();
}

} // namespace

PlantInstanceEditing::PlantInstanceEditing(Allocator& allocator) noexcept
    : allocator_(allocator), graph_(allocator) {
}

void PlantInstanceEditing::Connect(const Args& args) noexcept {
    args_ = args;
    isStale_ = true;
    (void)Poll();
}

void PlantInstanceEditing::Release() noexcept {
    CancelDrag();
    args_ = {};
    graphObject_ = {};
}

bool PlantInstanceEditing::CanEdit() const noexcept {
    return args_.document != nullptr && !args_.document->IsReadOnly();
}

Result<void> PlantInstanceEditing::Read(const Reader& reader) const noexcept {
    if (args_.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ObjectRegistry& registry = args_.packages->Registry();
    const ObjectAccessContext& access = args_.packages->Access();
    return editor::ReadObject<PlantGraphInstance>(
        registry, access, args_.instance, [&](const PlantGraphInstance& instance) noexcept {
            return graphObject_.IsNull()
                       ? reader.Execute(nullptr, instance)
                       : editor::ReadObject<PlantGraph>(registry, access, graphObject_,
                                                        [&](const PlantGraph& graph) noexcept {
                                                            return reader.Execute(&graph, instance);
                                                        });
        });
}

// ---- 고치기 ----

Result<void> PlantInstanceEditing::Change(const TextLiteral& title, const Edit& edit) noexcept {
    if (args_.packages == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Guid fields[] = {editor::detail::FindDeclaredFieldId(
        GeneratedType<PlantGraphInstance>::Schema(), OverridesFieldName)};
    editor::CommandHeader header;
    header.document = args_.document->Id();
    const editor::CommandResult done = args_.commands->EditFields(
        header, Span<const ObjectHandle>(&args_.instance, 1), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [this, &edit](ObjectHandle object, uint32) noexcept {
                bool isChanged = false;
                auto written = editor::WriteObject<PlantGraphInstance>(
                    args_.packages->Registry(), args_.packages->Access(), object,
                    [&](PlantGraphInstance& instance) noexcept {
                        auto changed = edit.Execute(instance);
                        isChanged = changed && changed.Value();
                        return changed ? Result<void>::Success()
                                       : Result<void>::Failure(changed.Error());
                    });
                return written ? Result<bool>::Success(isChanged)
                               : Result<bool>::Failure(written.Error());
            }),
        title.Source());
    return done.IsSuccess() ? Result<void>::Success() : RefuseInstanceEdit(done, title.Source());
}

Result<void> PlantInstanceEditing::Put(const PlantParameterOverride& value,
                                       const TextLiteral& title) noexcept {
    return Change(title, Edit::CreateLambda([&value](PlantGraphInstance& instance) noexcept {
                      const usize index = FindOverrideIndex(instance.overrides.View(), value.id);
                      if (index < instance.overrides.Size()) {
                          PlantParameterOverride& kept = instance.overrides[index];
                          if (kept.type == value.type && kept.number == value.number &&
                              kept.object.asset == value.object.asset) {
                              return Result<bool>::Success(false);
                          }

                          if (auto copied = kept.object.TryAssign(value.object); !copied) {
                              return Result<bool>::Failure(copied.Error());
                          }

                          kept.type = value.type;
                          kept.number = value.number;
                          return Result<bool>::Success(true);
                      }

                      PlantParameterOverride added(instance.overrides.GetAllocator());
                      added.id = value.id;
                      added.type = value.type;
                      added.number = value.number;
                      auto pushed = added.object.TryAssign(value.object);
                      pushed = pushed ? instance.overrides.TryPushBack(Move(added)) : Move(pushed);
                      return pushed ? Result<bool>::Success(true)
                                    : Result<bool>::Failure(pushed.Error());
                  }));
}

Result<void> PlantInstanceEditing::SetNumber(const Guid& id, PlantParameterType type,
                                             double number) noexcept {
    if (isInteractive_) {
        const editor::CommandResult updated = args_.commands->UpdateInteractive(
            {.document = args_.document->Id(), .transactionId = drag_},
            NumberField(allocator_, number));
        if (updated.issue == editor::CommandIssue::TransactionMismatch) {
            // 밖에서 끌기를 끝냈다(문서를 닫는 중 등).
            isInteractive_ = false;
            drag_ = 0;
        }

        return Result<void>::Success();
    }

    PlantParameterOverride value(allocator_);
    value.id = id;
    value.type = type;
    value.number = number;
    return Put(value, SetValueTitle);
}

Result<void> PlantInstanceEditing::SetObject(const Guid& id, PlantParameterType type,
                                             AssetId asset) noexcept {
    PlantParameterOverride value(allocator_);
    value.id = id;
    value.type = type;
    auto assigned = value.object.TryAssign(asset, StringView());
    return assigned ? Put(value, SetValueTitle) : Move(assigned);
}

Result<void> PlantInstanceEditing::Remove(const Guid& id, const TextLiteral& title) noexcept {
    return Change(title, Edit::CreateLambda([&id](PlantGraphInstance& instance) noexcept {
                      const usize index = FindOverrideIndex(instance.overrides.View(), id);
                      if (index == instance.overrides.Size()) {
                          return Result<bool>::Success(false);
                      }

                      auto removed = instance.overrides.TryRemoveAt(index);
                      return removed ? Result<bool>::Success(true)
                                     : Result<bool>::Failure(removed.Error());
                  }));
}

// ---- 끌기 ----

void PlantInstanceEditing::BeginDrag(const Guid& id, PlantParameterType type,
                                     double number) noexcept {
    if (drag_ != 0) {
        EndDrag(number);
    }

    if (!CanEdit()) {
        return;
    }

    editor::CommandHeader header;
    header.document = args_.document->Id();
    const editor::CommandResult begun =
        args_.commands->BeginTransaction(header, SetValueTitle.Source());
    if (!begun.IsSuccess()) {
        (void)RefuseInstanceEdit(begun, SetValueTitle.Source());
        return;
    }

    drag_ = begun.transactionId;
    if (auto started = StartDrag(id, type, number); !started) {
        FinishDrag(false);
    }
}

Result<void> PlantInstanceEditing::StartDrag(const Guid& id, PlantParameterType type,
                                             double number) noexcept {
    // 아직 적지 않은 값이면 끌 자리를 먼저 만든다.
    PlantParameterOverride value(allocator_);
    value.id = id;
    value.type = type;
    value.number = number;
    if (auto put = Put(value, SetValueTitle); !put) {
        return put;
    }

    usize index = 0;
    auto step = Read(
        Reader::CreateLambda([&](const PlantGraph*, const PlantGraphInstance& instance) noexcept {
            index = FindOverrideIndex(instance.overrides.View(), id);
            return Result<void>::Success();
        }));
    StringBuilder field(allocator_);
    step = step ? field.TryAppendFormat("overrides[{}].number", index) : Move(step);
    const editor::TransactionHistory& history = args_.document->History();
    PropertyPathBuffer path;
    step = step ? ParsePropertyPath(history.Registry(), history.Access(), args_.instance,
                                    field.View(), path)
                : Move(step);
    if (!step) {
        return step;
    }

    const editor::CommandResult begun = args_.commands->BeginInteractive(
        {.document = args_.document->Id()}, Span<const ObjectHandle>(&args_.instance, 1),
        path.View(), SetValueTitle.Source());
    isInteractive_ = begun.IsSuccess();
    return isInteractive_ ? Result<void>::Success()
                          : RefuseInstanceEdit(begun, SetValueTitle.Source());
}

void PlantInstanceEditing::EndDrag(double number) noexcept {
    if (drag_ == 0) {
        return;
    }

    const editor::CommandResult ended = args_.commands->CommitInteractive(
        {.document = args_.document->Id(), .transactionId = drag_},
        NumberField(allocator_, number));
    if (!ended.IsSuccess()) {
        // 확정하지 못한 끌기를 두면 다른 편집을 모두 막는다.
        (void)RefuseInstanceEdit(ended, SetValueTitle.Source());
        CancelDrag();
        return;
    }

    isInteractive_ = false;
    FinishDrag(true);
}

void PlantInstanceEditing::CancelDrag() noexcept {
    if (drag_ == 0) {
        return;
    }

    if (isInteractive_) {
        isInteractive_ = false;
        (void)args_.commands->CancelInteractive(
            {.document = args_.document->Id(), .transactionId = drag_});
    }

    FinishDrag(false);
}

void PlantInstanceEditing::FinishDrag(bool isKept) noexcept {
    const editor::CommandHeader header{.document = args_.document->Id(), .transactionId = drag_};
    drag_ = 0;
    const editor::CommandResult done =
        isKept ? args_.commands->EndTransaction(header) : args_.commands->CancelTransaction(header);
    if (!done.IsSuccess() && done.issue != editor::CommandIssue::TransactionMismatch) {
        (void)RefuseInstanceEdit(done, SetValueTitle.Source());
    }
}

// ---- 따라가기 ----

bool PlantInstanceEditing::NeedsPoll() const noexcept {
    return args_.document != nullptr &&
           (isStale_ || args_.document->Revision() != seenRevision_ ||
            (!graphObject_.IsNull() && !graphState_.IsCurrent(*args_.packages)));
}

void PlantInstanceEditing::RetryGraph() noexcept {
    isStale_ = isStale_ || graphError_ != ErrorCode::None;
}

Result<void> PlantInstanceEditing::OpenGraph() noexcept {
    graphObject_ = {};
    graphState_ = {};
    auto read = editor::ReadObject<PlantGraphInstance>(
        args_.packages->Registry(), args_.packages->Access(), args_.instance,
        [this](const PlantGraphInstance& instance) noexcept {
            return graph_.TryAssign(instance.graph);
        });
    if (!read || graph_.IsNull()) {
        return read;
    }

    auto package = args_.packages->Open(graph_.asset);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto object = args_.packages->Registry().FindChild(args_.packages->Access(), package.Value(),
                                                       graph_.objectPath.View());
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    // 그래프가 아닌 것을 가리킬 수 있다.
    auto checked = editor::ReadObject<PlantGraph>(
        args_.packages->Registry(), args_.packages->Access(), object.Value(),
        [](const PlantGraph&) noexcept { return Result<void>::Success(); });
    if (checked) {
        graphObject_ = object.Value();
        graphState_ = PlantPackageState::Of(*args_.packages->Find(graph_.asset));
    }

    return checked;
}

PlantInstanceEditing::Seen PlantInstanceEditing::Poll() noexcept {
    if (!NeedsPoll()) {
        return Seen::Nothing;
    }

    isStale_ = false;
    const ErrorCode hadError = graphError_;
    const auto opened = OpenGraph();
    graphError_ = opened ? ErrorCode::None : opened.Error();
    if (!opened && graphError_ != hadError) {
        Log::Warning(LogPlantGraphEditor,
                     "The plant graph {Asset} of an instance could not be opened ({Error})",
                     graph_.asset, ErrorCodeName(graphError_));
    }

    const uint64 revision = args_.document->Revision();
    ContentHash rows{};
    ContentHash values{};
    if (auto read = Read(Reader::CreateLambda(
            [&](const PlantGraph* graph, const PlantGraphInstance& instance) noexcept {
                rows = HashInstanceRows(graph, instance);
                values = HashInstanceValues(instance);
                return Result<void>::Success();
            }));
        !read) {
        // 다음 프레임에 다시 읽는다.
        isStale_ = true;
        return Seen::Nothing;
    }

    // 그래프의 다른 곳이 바뀌었어도 다시 계산해야 한다. 결과가 같은지는 세션이 지문으로 안다.
    const bool isGraphOnly = revision == seenRevision_;
    seenRevision_ = revision;
    const Seen seen = rows != seenRows_                      ? Seen::Rows
                      : values != seenValues_ || isGraphOnly ? Seen::Values
                                                             : Seen::Nothing;
    seenRows_ = rows;
    seenValues_ = values;
    return seen;
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
