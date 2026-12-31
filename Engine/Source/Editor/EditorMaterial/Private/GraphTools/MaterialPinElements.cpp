#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPinElements.h"

#include "MaterialRecordItems.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialPinElementField.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/UniqueNodeName.h>

namespace rocks::editor {

namespace {

using material::MaterialPinElementField;
using nodegraph::NodePropertyReader;
using nodegraph::NodePropertyWriter;

// 원소 하나의 id와 이름이다(이름 필드가 없는 선언이면 이름은 비었다).
struct PinElementIdentity {
    explicit PinElementIdentity(Allocator& allocator) noexcept : name(allocator) {
    }

    Guid id{};
    String name;
};

// properties의 field 배열을 읽어 out에 담는다(먼저 비운다).
Result<void> ReadPinElements(Allocator& allocator, Span<const uint8> properties,
                             const TypeSchema& schema, const MaterialPinElementField& field,
                             Array<PinElementIdentity>& out) noexcept {
    out.Clear();
    auto reader = NodePropertyReader::Open(allocator, properties, schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto list = reader.Value().OpenStructArray(field.field, field.elementSchema());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto item = list.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        PinElementIdentity element(allocator);
        const auto id = item.Value().ReadGuid(material::MaterialPinElementIdField, Guid{});
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        element.id = id.Value();
        if (!field.nameField.IsEmpty()) {
            const auto name = item.Value().ReadText(field.nameField);
            Result<void> kept =
                name ? element.name.TryAssign(name.Value()) : Result<void>::Failure(name.Error());
            if (!kept) {
                return kept;
            }
        }

        if (auto added = out.TryPushBack(Move(element)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool HasPinElement(Span<const PinElementIdentity> elements, Guid id) noexcept {
    for (const PinElementIdentity& element : elements) {
        if (element.id == id) {
            return true;
        }
    }

    return false;
}

// id를 지킬 원소의 번호다. 같은 id가 여럿이면 문서에서 그 id를 갖던 자리의 원소이고, 그런 원소가
// 없으면 첫 원소다.
usize PinElementOwner(Span<const PinElementIdentity> elements,
                      Span<const PinElementIdentity> before, Guid id) noexcept {
    usize first = IndexNone;
    for (usize index = 0; index < elements.Size(); ++index) {
        if (!(elements[index].id == id)) {
            continue;
        }

        if (index < before.Size() && before[index].id == id) {
            return index;
        }

        first = first == IndexNone ? index : first;
    }

    return first;
}

// 원소마다의 id를 out에 담는다. 바꾼 것이 있으면 참이다.
Result<bool> ChoosePinElementIds(Span<const PinElementIdentity> elements,
                                 Span<const PinElementIdentity> before,
                                 nodegraph::GraphIdSource& ids, Array<Guid>& out) noexcept {
    bool isChanged = false;
    for (usize index = 0; index < elements.Size(); ++index) {
        Guid id = elements[index].id;
        const bool isTaken = id == Guid{} || PinElementOwner(elements, before, id) != index;
        // 원소 수가 같은데 이 노드의 id가 아니면 값을 통째로 바꾼 것이다(되돌리기, 다른 노드에서
        // 붙여넣기). 그 자리의 연결을 지킨다.
        const Guid old = before.Size() == elements.Size() ? before[index].id : Guid{};
        const bool isReplaced = (isTaken || !HasPinElement(before, id)) && !(old == Guid{}) &&
                                !HasPinElement(elements, old) && !out.Contains(old);
        if (isReplaced) {
            id = old;
        } else if (isTaken) {
            auto fresh = ids.Next();
            if (!fresh) {
                return Result<bool>::Failure(fresh.Error());
            }

            id = fresh.Value();
        }

        isChanged = isChanged || isReplaced || isTaken;

        if (auto added = out.TryPushBack(id); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(isChanged);
}

// 이름을 고친 원소인지다. 문서의 겹친 이름은 고치지 않은 원소면 그대로 둔다.
bool IsPinElementRenamed(const PinElementIdentity& element, Guid id,
                         Span<const PinElementIdentity> before) noexcept {
    for (const PinElementIdentity& old : before) {
        if (old.id == id) {
            return !(old.name.View() == element.name.View());
        }
    }

    return true;
}

// 고친 이름을 겹치지 않게 바꾼다. 고치지 않은 원소의 이름이 앞선다(UE ValidateInputName은 겹친
// 원소 가운데 앞의 것을 바꾸므로 고치지 않은 핀의 이름이 달라진다). 바꾼 것이 있으면 참이다.
Result<bool> ChoosePinElementNames(Allocator& allocator, Array<PinElementIdentity>& elements,
                                   Span<const Guid> ids, Span<const PinElementIdentity> before,
                                   StringView emptyName) noexcept {
    Array<String> taken(allocator);
    const auto take = [&](StringView name) noexcept {
        String copied(allocator);
        if (auto assigned = copied.TryAssign(name); !assigned) {
            return assigned;
        }

        return taken.TryPushBack(Move(copied));
    };
    for (usize index = 0; index < elements.Size(); ++index) {
        if (IsPinElementRenamed(elements[index], ids[index], before)) {
            continue;
        }

        if (auto added = take(elements[index].name.View()); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    bool isChanged = false;
    for (usize index = 0; index < elements.Size(); ++index) {
        PinElementIdentity& element = elements[index];
        if (!IsPinElementRenamed(element, ids[index], before)) {
            continue;
        }

        StringBuilder<> unique(allocator);
        const StringView base = element.name.IsEmpty() ? emptyName : element.name.View();
        Result<void> done = nodegraph::MakeUniqueNodeName(taken.View(), base, unique);
        if (done && !(unique.View() == element.name.View())) {
            isChanged = true;
            done = element.name.TryAssign(unique.View());
        }

        if (done) {
            done = take(element.name.View());
        }

        if (!done) {
            return Result<bool>::Failure(done.Error());
        }
    }

    return Result<bool>::Success(isChanged);
}

// 원소의 id와 이름만 바꾼 속성을 properties에 쓴다.
Result<void> WritePinElements(Allocator& allocator, const TypeSchema& schema,
                              const MaterialPinElementField& field, Span<const Guid> ids,
                              Span<const PinElementIdentity> elements,
                              Array<uint8>& properties) noexcept {
    const TypeSchema& elementSchema = field.elementSchema();
    auto reader = NodePropertyReader::Open(allocator, properties.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto list = reader.Value().OpenStructArray(field.field, elementSchema);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    const StringView replaced[] = {material::MaterialPinElementIdField, field.nameField};
    Array<Array<uint8>> items(allocator);
    for (usize index = 0; index < elements.Size(); ++index) {
        auto item = list.Value().Element(index);
        if (!item) {
            return Result<void>::Failure(item.Error());
        }

        // 빈 이름은 쓰지 않은 것과 같다.
        const StringView name = elements[index].name.View();
        NodePropertyWriter writer(allocator, elementSchema);
        Result<void> written = writer.WriteGuid(material::MaterialPinElementIdField, ids[index]);
        if (written && !name.IsEmpty()) {
            written = writer.WriteText(field.nameField, name);
        }

        if (written) {
            written = writer.CopyFieldsExcept(
                item.Value(), Span<const StringView>(replaced, field.nameField.IsEmpty() ? 1 : 2));
        }

        if (written) {
            written = AddRecordItem(writer, items);
        }

        if (!written) {
            return written;
        }
    }

    NodePropertyWriter writer(allocator, schema);
    if (auto written = writer.WriteRecordArray(field.field, elementSchema, items.View());
        !written) {
        return written;
    }

    const StringView rewritten[] = {field.field};
    if (auto copied = writer.CopyFieldsExcept(reader.Value(), rewritten); !copied) {
        return copied;
    }

    auto record = writer.Finish();
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    properties = Move(record.Value());
    return Result<void>::Success();
}

Result<void> KeepDistinct(Allocator& allocator, const TypeSchema& schema,
                          const MaterialPinElementField& field, Span<const uint8> stored,
                          nodegraph::GraphIdSource& ids, Array<uint8>& properties) noexcept {
    Array<PinElementIdentity> elements(allocator);
    if (auto read = ReadPinElements(allocator, properties.View(), schema, field, elements); !read) {
        return read;
    }

    // 옛 속성을 읽지 못하면 모든 원소를 새 원소로 본다.
    Array<PinElementIdentity> before(allocator);
    if (auto read = ReadPinElements(allocator, stored, schema, field, before); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        before.Clear();
    }

    Array<Guid> chosen(allocator);
    const auto renewed = ChoosePinElementIds(elements.View(), before.View(), ids, chosen);
    if (!renewed) {
        return Result<void>::Failure(renewed.Error());
    }

    const auto renamed = field.nameField.IsEmpty()
                             ? Result<bool>::Success(false)
                             : ChoosePinElementNames(allocator, elements, chosen.View(),
                                                     before.View(), field.emptyName);
    if (!renamed) {
        return Result<void>::Failure(renamed.Error());
    }

    return renewed.Value() || renamed.Value()
               ? WritePinElements(allocator, schema, field, chosen.View(), elements.View(),
                                  properties)
               : Result<void>::Success();
}

} // namespace

Result<void> KeepPinElementsDistinct(Allocator& allocator,
                                     const material::MaterialNodeCatalog& catalog,
                                     nodegraph::GraphIdSource& ids,
                                     GraphNodePropertyChange& change) noexcept {
    for (GraphNodePropertyEdit& edit : change.nodes) {
        const nodegraph::Graph* graph = change.view.FindGraph(edit.place.graph);
        const nodegraph::GraphNode* node =
            graph != nullptr ? change.view.FindNode(*graph, edit.place.node) : nullptr;
        const material::MaterialNodeDefinition* definition =
            node != nullptr ? catalog.Find(node->type) : nullptr;
        if (definition == nullptr) {
            continue;
        }

        for (const MaterialPinElementField& field : definition->pinElements) {
            if (auto kept = KeepDistinct(allocator, definition->propertiesSchema(), field,
                                         node->properties.bytes.View(), ids, edit.properties);
                !kept) {
                return kept;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
