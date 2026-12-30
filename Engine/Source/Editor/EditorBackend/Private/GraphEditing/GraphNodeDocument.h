#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.h>
#include <EditorBackend/GraphEditing/GraphNodePlace.h>
#include <EditorBackend/RegistryEditing.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor::detail {

// 그래프 문서에서 읽은 노드 하나의 보일 값이다(글자·바이트는 읽기 잡기 동안 빌린다).
struct GraphNodeValue {
    GraphNodePlace place;
    // 노드 종류 이름이다(진단용).
    Name nodeType;
    // 속성 struct다(속성이 없거나 등록되지 않은 종류면 0).
    TypeId type{};
    Span<const uint8> properties{};
    StringView description{};
    // 설명 행을 보이는지다. 주석 상자(place.node는 주석 id, nodeType은 빈 이름, 속성은 CommentBox
    // Record)와 속성만 보이는 노드는 거짓이다.
    bool hasDescription = true;
};

// 그래프 노드 대리 문서다(Docs/Design/MaterialEditor 7.3절 2). 자기 Registry 위에 있고 노드마다
// 대리 객체(GraphNodeObject) 하나를 갖는다. 대리 값은 그래프 문서의 사본이고 이 문서의 편집 기록은
// 되돌리기에 쓰지 않는다(MED21 — 에셋 기록이 되돌린다). 읽기 전용은 owner 문서를 따른다. 속성 값
// 통째 바꾸기는 PermissionDenied다(담긴 형은 노드 종류가 정한다). 소유 스레드 전용이다.
//
// 수명: objects·documents보다 먼저 부순다.
class GraphNodeDocument final : public EditDocument {
public:
    // 노드 하나의 대리 객체와, 마지막으로 그래프 문서와 맞춘 값이다.
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept
            : stored(allocator), canonical(allocator), description(allocator), baseline(allocator),
              identity(allocator), held(allocator) {
        }

        GraphNodePlace place;
        Name nodeType;
        TypeId type{};
        RootRef<GraphNodeObject> root;
        // 그래프 문서의 속성 바이트다(다른 쪽 변경을 알아본다).
        Array<uint8> stored;
        // 문서의 값을 대리 값으로 읽고 Record로 쓴 바이트다. 문서의 바이트와 다를 수 있다(빈 바이트
        // = 기본값, 옛 버전). 대리 값이 바뀌었는지는 이것과 견준다(held가 있으면 그것과). 속성 값이
        // 없으면 비어 있다.
        Array<uint8> canonical;
        String description;
        // 새 노드의 속성을 대리 값으로 읽고 다시 쓴 바이트다(되돌리기 기준 — MED23). 기준이 없으면
        // 비어 있다.
        Array<uint8> baseline;
        // 노드마다 따로 정하는 최상위 필드의 id다(GraphSchema::NodeIdentityFields — 새 노드의
        // 값이라는 기준이 없어 되돌리지 않는다).
        Array<Guid> identity;
        // 처리기가 문서에 다르게 쓴 뒤 다시 읽기 전까지 대리 값이 들고 있는 Record다. 그사이의
        // 편집은 이것과 견주고, 바뀐 필드만 문서 값(canonical)에 얹는다. 비어 있으면 대리 값은
        // canonical과 같다.
        Array<uint8> held;
        // baseline과 identity를 정했다(없음으로 정한 것도 참이다). 노드 종류가 바뀐 Reload가
        // 거짓으로 돌린다.
        bool baselineReady = false;
        // 문서에 쓰지 못한 값을 쥐고 있다(다음 Reload가 바이트가 같아도 다시 읽는다).
        bool stale = false;
    };

    GraphNodeDocument(Allocator& allocator, ObjectRegistry& objects, const EditDocuments& documents,
                      DocumentId owner) noexcept;
    ~GraphNodeDocument() override;

    // 편집 기록을 시작하고 문서를 시작한다.
    Result<void> Start() noexcept override;

    bool Contains(ObjectHandle object) const noexcept override;

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Archetype;
    }

    const FieldSuggestions* Suggestions() const noexcept override {
        return suggestions_;
    }

    void SetSuggestions(const FieldSuggestions* suggestions) noexcept {
        suggestions_ = suggestions;
    }

    // owner 문서가 읽기 전용이거나 닫혔다.
    bool IsReadOnly() const noexcept override;

    Result<void> CheckEdit(Span<const ObjectHandle> targets, PropertyPath path,
                           const FieldValue& value) const noexcept override;

    // 대리 객체를 values의 것으로 모두 바꾼다(편집 기록을 비우고 옛 객체를 회수한다). 오류:
    // 기록부가 쉬지 않거나 끌기가 열려 있음 Busy, 할당·객체 생성 실패. 실패하면 옛 객체가 그대로다.
    Result<void> Replace(Span<const GraphNodeValue> values) noexcept;

    // entry의 대리 값을 value로 바꾼다(기록 없음). 오류: 할당·접근 실패(entry는 그대로다).
    Result<void> Reload(Entry& entry, const GraphNodeValue& value) noexcept;

    // entry가 마지막으로 맞춘 문서 값이 value와 같은지다.
    static bool Matches(const Entry& entry, const GraphNodeValue& value) noexcept;

    // entry의 지금 대리 값을 쓴다: 속성은 Record 바이트(속성 값이 없으면 빈 바이트), 설명은 글자다.
    // 오류: 담긴 형이 노드 종류의 형이 아님 TypeMismatch, 접근·Record 쓰기 오류.
    Result<void> Save(const Entry& entry, Array<uint8>& properties,
                      String& description) const noexcept;

    // entry의 되돌리기 기준을 새 노드의 속성 바이트로 정한다. 오류: 읽지 못하는 Record의 오류,
    // 할당 실패(기준은 없음이 된다).
    Result<void> SetBaseline(Entry& entry, Span<const uint8> properties) const noexcept;

    // entry의 식별 필드를 이름으로 정한다(담긴 형에 없는 이름은 오류다). 오류: 형 조회 오류,
    // 모르는 이름 NotFound, 할당 실패.
    Result<void> SetIdentity(Entry& entry, Span<const StringView> fields) const noexcept;

    // entry의 path 값이 기준과 다른지다. 설명의 기준은 빈 글이다. 기준이 없거나 속성 전체 경로거나
    // 식별 필드면 거짓이다(노드 안 식별자까지 한꺼번에 되돌리지 않는다). 오류: 모르는 필드
    // NotFound, 그 밖은 SameGraphNodeField와 같다.
    Result<bool> Differs(const Entry& entry, PropertyPath path) const noexcept;

    // entry의 path 값만 기준으로 바꾼 속성 바이트를 out에 쓴다(path는 속성 struct의 멤버다 —
    // IsDescription이 거짓인 경로). 오류: 기준 없음 NotReady, 그 밖은 CopyGraphNodeField와 같다.
    Result<void> MakeReset(const Entry& entry, PropertyPath path, Array<uint8>& out) const noexcept;

    // 주석과 그 Record를 서로 바꾼다. out은 자기 allocator를 쓴다. 오류: 형 조회·Record 오류.
    Result<void> WriteComment(const nodegraph::CommentBox& comment,
                              Array<uint8>& out) const noexcept;
    Result<void> ReadComment(Span<const uint8> record, nodegraph::CommentBox& out) const noexcept;

    // path가 설명 필드인지다.
    static bool IsDescription(PropertyPath path) noexcept;

    // handle의 entry다(없으면 null).
    Entry* Find(ObjectHandle handle) noexcept;

    Span<Entry> Entries() noexcept {
        return entries_.View();
    }

    // 대리 객체 handle이다(값 순서). 다음 Replace까지 유효하다.
    Span<const ObjectHandle> Objects() const noexcept {
        return handles_.View();
    }

private:
    // 값 하나를 새 대리 객체로 만든다.
    Result<Entry> Make(const GraphNodeValue& value) noexcept;
    // value의 속성 Record를 out에 읽고 다시 쓴 바이트를 canonical에 둔다.
    Result<void> ReadProperties(const GraphNodeValue& value, InstancedStruct<>& out,
                                Array<uint8>& canonical) const noexcept;
    // 어느 root도 잡지 않는 객체를 회수한다(값이 쥔 struct lease를 놓는다).
    void Reclaim() noexcept;

    Allocator& allocator_;
    ObjectRegistry& objects_;
    const EditDocuments& documents_;
    DocumentId owner_;
    RegistryEditing editing_;
    Array<Entry> entries_;
    Array<ObjectHandle> handles_;
    const FieldSuggestions* suggestions_ = nullptr;
};

// 바이트가 같은지다.
bool SameGraphNodeBytes(Span<const uint8> left, Span<const uint8> right) noexcept;

} // namespace rocks::editor::detail
