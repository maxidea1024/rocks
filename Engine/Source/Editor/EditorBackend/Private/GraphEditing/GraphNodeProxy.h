#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorBackend/Documents/DocumentId.h>

namespace rocks {

class Allocator;
class ObjectRegistry;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocuments;

} // namespace rocks::editor

namespace rocks::editor::detail {

class GraphNodeDocument;

// 대리 객체를 편집하는 데 필요한 넷을 함께 만들고 함께 없앤다: Registry, 문서, 문서 목록, 명령.
// 가진 쪽(GraphNodeEditing·AssetStructEditing)의 멤버를 가리키기만 한다.
//
//   const GraphNodeProxy proxy{objects_, document_, documents_, commands_};
//   if (auto opened = proxy.Open(allocator, assets, documents, owner); !opened) { proxy.Close(); }
struct GraphNodeProxy {
    // assets는 원래 에셋의 Registry다. Name pool을 함께 써야 대리 값과 에셋이 같은 이름을 쓴다.
    // owner는 documents에 있는 원래 문서다. 실패하면 만든 것이 남으므로 Close를 부른다. 오류:
    // assets에 Name pool이 없음 InvalidArgument, 할당·시작 실패.
    Result<void> Open(Allocator& allocator, ObjectRegistry& assets, const EditDocuments& owners,
                      DocumentId owner) const noexcept;
    // 명령(열린 끌기를 되돌린다), 문서, Registry 순으로 없앤다. 일부만 만들었어도 된다.
    void Close() const noexcept;

    UniquePtr<ObjectRegistry>& objects;
    UniquePtr<GraphNodeDocument>& document;
    UniquePtr<EditDocuments>& documents;
    UniquePtr<EditCommands>& commands;
};

} // namespace rocks::editor::detail
