#pragma once

#include "InspectorNode.h"
#include "InspectorPlatformValue.h"

#include <Core/Containers/HashSet.h>
#include <Core/Optional.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks::editor {

class InspectorLayoutBuilder;
enum class InspectorCategoryPriority : uint8;
struct InspectorCustomRow;

// 컨테이너 원소 질의 결과다(29장 ST6b3b 세부 3·4): 원소 수와, Set·Map이면 삽입 순서의 키(wire —
// 모든 대상이 byte까지 같다).
struct InspectorElements {
    explicit InspectorElements(Allocator& allocator) noexcept : wires(allocator) {
    }

    uint32 count = 0;
    Array<Array<uint8>> wires;
};

// 컨테이너 원소 질의다(원본이 대상마다 PathCount·PathReadKeys로 답한다 — keyed면 키도): 모든 대상의
// 원소 수(와 키 목록)가 같으면 out을 채우고 참, 다르거나 읽지 못하면 거짓(원소 행을 만들지
// 않는다)이다.
using InspectorCountFunction = bool (*)(void* user, uint32 group, PropertyPath path, bool keyed,
                                        InspectorElements& out) noexcept;

// 모양 질의다(29장 ST6b3c 세부 3·4 — 원본이 대상마다 읽는다): path 값(kind는 Optional·
// InstancedStruct, structInner는 Optional 안쪽이 값 struct인지)의 모양을 out에 둔다.
// InstancedStruct가 모든 대상에서 같은 형이면 lease는 그 struct다(멤버 행 — 표가 쥔다).
using InspectorShapeFunction = void (*)(void* user, uint32 group, PropertyPath path, ValueKind kind,
                                        bool structInner, InspectorShape& out,
                                        TypeLease& lease) noexcept;

// 보임 질의다(29장 ST6c1 세부 3 — 원본이 편집 위치·ShowIf를 대상마다 본다): 노출 규칙을 지난
// field(ownerPath는 그 필드를 가진 struct 값까지의 경로 — 최상위는 빈 경로)를 보이면 참이다.
using InspectorShownFunction = bool (*)(void* user, uint32 group, const FieldSchema& field,
                                        PropertyPath ownerPath) noexcept;

// 배열 하나의 대상별 원소 수 요약이다(29장 ST6d7): least는 가장 적은 수(읽지 못한 대상이 있으면 0),
// hash는 대상 순서의 원소 수 해시다(읽기 실패도 섞는다).
struct InspectorArrayCounts {
    uint32 least = 0;
    uint64 hash = 0;
};

// 배열 원소 수 질의다(필드 경로 행 — 대상마다 원소 수가 달라도 답한다).
using InspectorArrayFunction = void (*)(void* user, uint32 group, PropertyPath path,
                                        InspectorArrayCounts& out) noexcept;

// 플랫폼별 값의 덮어쓰기 이름 질의다(29장 ST6d8 — mapPath는 덮어쓰기 Map 필드까지): 대상마다 읽어
// 합집합과 해시를 out에 두고 참이다. 읽지 못한 대상이 있으면 거짓이다(덮어쓰기 행이 없다).
using InspectorPlatformFunction = bool (*)(void* user, uint32 group, PropertyPath mapPath,
                                           InspectorPlatformNames& out) noexcept;

// 짓는 쪽이 원본에 묻는 질의다(원소 수·키와 모양 — 없으면 원소 행·모양 자식을 만들지 않는다,
// 보임 — 없으면 노출 규칙만 본다, 배열 — 없으면 배열을 지나는 필드 경로 행이 없다, 플랫폼 — 없으면
// 플랫폼별 값이 보통 struct 행이다). group은 묻는 마디의 대상 묶음이다(0은 원본 대상, 경로는 그
// 묶음 객체 기준 — 29장 ST6d 세부 3).
struct InspectorQueries {
    InspectorCountFunction count = nullptr;
    InspectorShapeFunction shape = nullptr;
    InspectorShownFunction shown = nullptr;
    InspectorArrayFunction array = nullptr;
    InspectorPlatformFunction platforms = nullptr;
    void* user = nullptr;
};

// 원본이 확인한 객체 구획 행이다: 구획 struct의 멤버 번호와 행 이름(원문 name — 정적 저장소,
// 표시 text — 레이아웃 Loc의 Text), 비율 행(29장 ST6d2c2).
struct InspectorBuildSectionRow {
    uint32 member = 0;
    StringView name{};
    Text text{};
    bool keepsRatio = false;
};

// 원본이 확인한 객체 구획이다(29장 ST6d 세부 3): group은 묶음 번호(1부터), field는 묶음 공통
// 타입의 struct 필드(fieldStruct는 그 struct), topSetter는 그 필드의 setter 여부, rows는 표시
// 순서다. 스키마는 원본의 묶음 lease가 지킨다.
struct InspectorBuildSection {
    StringView category{};
    // 기록한 작성기다(0은 보기 대상, 그다음은 InspectorBuildObject 번호 + 1).
    uint32 source = 0;
    uint32 group = 0;
    const FieldSchema* field = nullptr;
    StructView fieldStruct{};
    bool topSetter = false;
    Span<const InspectorBuildSectionRow> rows{};
};

// 짓는 쪽이 보는 사용자 정의 행·묶음이다(29장 ST6d4 — 원본 저장소 기록의 뷰, 기록 순서). parent는
// 묶음 자식이면 묶음 기록 번호(아니면 InspectorNoCustom), shown은 보임 delegate 결과다(숨긴 행은
// 마디가 없다). field는 필드 경로 행의 경로 글이다(아니면 빈 글자). type은 제 대상을 가진 경로 행의
// 공통 타입이고 targets는 그 대상 묶음 번호다(없으면 기록한 작성기의 것 — type은 짓는 동안 산다).
struct InspectorBuildCustom {
    StringView category{};
    // 기록한 작성기다(InspectorBuildSection::source와 같다).
    uint32 source = 0;
    StringView tag{};
    StringView field{};
    // 하위 묶음까지의 범주 경로다(InspectorCustomRow::fieldGroup이 있는 행 — 아니면 빈 글자).
    StringView groupPath{};
    uint32 parent = InspectorNoCustom;
    bool group = false;
    bool initiallyCollapsed = false;
    // 행 없이 field의 보통 행을 꾸미는 기록이다(29장 ST6d25).
    bool inPlace = false;
    // 그 행을 만들지 않는다(inPlace만).
    bool hidden = false;
    bool shown = true;
    const InspectorCustomRow* row = nullptr;
    uint32 targets = 0;
    const TypeLease* type = nullptr;
    // 필드 경로 행의 자식 행 이름이다.
    Span<const Text> childNames{};
};

// 원본이 확인한 객체 필드 묶음이다(47장 CT2 — Actor 속성에 넣는 컴포넌트 하나): group은 대상 묶음
// 번호, field는 그 객체를 담은 기준 타입 필드 번호(도구 이름이 instance 이름), type은 묶음 공통
// 타입, layout은 그 묶음의 배치 기록이다. 모두 Build가 끝날 때까지 살아 있어야 한다.
struct InspectorBuildObject {
    uint32 group = 0;
    usize field = 0;
    const TypeLease* type = nullptr;
    const InspectorLayoutBuilder* layout = nullptr;
};

// 기준 타입 → 마디 표다(Docs/Design/RocksStrata 29장 STD111, 29.3절 InspectorBuilder — UE
// DetailLayoutHelpers::UpdateSinglePropertyMapRecursive). 노출(Edit·DisplayOnly) 필드만 마디가 되고
// Event·노출 없음·숨김 범주는 빠진다. 루트는 범주(첫 범주 마디)이고 범주 경로의 나머지 마디는
// 묶음이다. 범주 순서는 타입의 PrioritizeCategories 목록 순서 다음 처음 나온 순서, 범주 안은 표시
// 순서(기반부터 각 타입의 선언 순서 — TypeEditorMeta::fieldOrder, EditorMetadata 2.2절)와
// DisplayAfter다. struct 필드는 펼침 마디(멤버가 자식)이고 FlattenStruct면 바깥 마디 없이 멤버를 그
// 자리에 둔다(최상위에서는 멤버가 자기 범주에, 범주가 없거나 struct 표시 이름이면 바깥 필드 범주에
// — EditorMetadata 2.2절). 범주가 없는 필드는 선언한 타입의 표시 이름 범주다(UE와 같다 — 범주
// 없는 속성은 소유 클래스 이름 범주). 배열·정적 배열·Set·Map은 머리 마디(Container) 아래 원소
// 마디이고(배열은 번호 이름, Map은 키 글자 이름, Set은 번호 이름의 Key 마디 — struct 원소·값은
// 멤버가 자식), 원소 수·키는 queries가 답한다(ST6b3b2·ST6b3b3). Optional 필드는 Optional 마디이고
// 모든 대상이 set이면 안쪽 값 struct 멤버가 자식이다(모양은 queries가 답한다 — ST6b3c2).
// InstancedStruct 값(필드·배열 원소·Map 값)은 Instanced 마디이고 모든 대상이 같은 형으로 차 있으면
// 담긴 struct 멤버가 자식이다(표가 그 lease를 쥔다 — ST6b3c3). 고급(Advanced)은 범주에 놓이는
// 필드만 본다(struct 멤버 행은 고급이어도 보인다 — UE와 같다, ST6c1 세부 9). InlineToggle bool은
// 행이 없고 짝 필드 행이 토글 행이다(마디 toggle — ST6c1 세부 5), 편집 위치·ShowIf는 queries가
// 답한다(세부 3). 플랫폼별 값 struct(필드·배열 원소·Map 값·Optional 안)는 기본값을 값으로 갖는
// Value(Optional은 Optional) 마디이고 덮어쓰기 이름마다 Value 자식이 있다(ST6d8).
class InspectorBuilder {
public:
    InspectorBuilder(Allocator& allocator, TypeRegistry& types, InspectorTable& table,
                     InspectorQueries queries = {}) noexcept
        : allocator_(allocator), types_(types), table_(table), queries_(queries),
          sources_(allocator), pathRows_(allocator), pathSlots_(allocator), fieldEdits_(allocator),
          editSteps_(allocator) {
    }

    // base(클래스 lease)로 표를 다시 짓는다. 마디가 InspectorMaxNodes에 이르면 그 뒤 마디를 만들지
    // 않고 Truncated()가 참이다. 오류(표는 비워진다): 조상 타입 조회 오류, 행 이름·도움말 Text 오류
    // (메타데이터 Text·CategoryText), 할당 실패(OutOfMemory).
    Result<void> Build(const TypeLease& base) noexcept;

    bool Truncated() const noexcept {
        return truncated_;
    }

    // 클래스 배치 기록(29장 ST6d 세부 2 — 범주 우선순위·숨긴 범주·필드)이다. null이면 배치가 없다.
    // 다음 Build까지 살아 있어야 한다.
    void SetLayout(const InspectorLayoutBuilder* layout) noexcept {
        layout_ = layout;
    }

    // 객체 구획이다(29장 ST6d 세부 3 — 범주 맨 위 행, 숨긴 범주면 없다). 다음 Build까지 살아
    // 있어야 한다.
    void SetSections(Span<const InspectorBuildSection> sections) noexcept {
        sections_ = sections;
    }

    // 사용자 정의 행·묶음이다(29장 ST6d4 — 범주 안 구획 뒤, 필드 앞. 숨긴 범주면 없다). 다음
    // Build까지 살아 있어야 한다.
    void SetCustoms(Span<const InspectorBuildCustom> customs) noexcept {
        customs_ = customs;
    }

    // 객체 필드 묶음이다(47장 CT2 — 필드가 각자의 범주에 놓이고 대상 필드보다 먼저다). 다음
    // Build까지 살아 있어야 한다.
    void SetObjects(Span<const InspectorBuildObject> objects) noexcept {
        objects_ = objects;
    }

    // 알린 Warning 기억이다(표시 이름 없는 새 범주 — 범주 이름 해시, 다시 짓기마다 되풀이하지
    // 않는다). null이면 매번 알린다. 다음 Build까지 살아 있어야 한다.
    void SetWarned(HashSet<uint64>* warned) noexcept {
        warned_ = warned;
    }

    // 필드를 내려가는 동안의 경로·상태다: 경로 단계와 그 도구 이름·원소 번호(선택자 있는 단계 —
    // 배열은 index, Set·Map은 삽입 순번), 경로 키(Key 단계의 index가 가리킨다 — 표 keyWires를
    // 빌린다), 범주 경로, 바깥 마디에서 이어지는 DisplayOnly·ReadOnly flag, 최상위 필드의 setter
    // 여부(있으면 ReadOnly가 편집을 막지 않는다 — 명령 6단계와 같다, PathFieldChain::topSetter).
    struct Frame {
        PathStep steps[MaxPropertyPathSteps];
        StringView tools[MaxPropertyPathSteps];
        uint32 elements[MaxPropertyPathSteps] = {};
        PathKey keys[MaxPropertyPathSteps];
        uint32 keyCount = 0;
        uint32 depth = 0;
        StringView category{};
        // 대상 묶음 번호다(0은 원본 대상 — 29장 ST6d 세부 3).
        uint32 group = 0;
        bool displayOnly = false;
        bool flagReadOnly = false;
        bool topSetter = false;
        // InstancedStruct 안인지다(경로 단계에는 표시가 없다). 배치의 후보는 그 안에 닿지 않는다.
        bool insideInstanced = false;
        // 배치가 이 최상위 필드의 ClassReference 후보를 좁힌 클래스다(RestrictFieldClass — 없으면
        // 빈 TypeId, 아래 마디가 물려받는다). fieldAsset은 에셋 참조의 것이다(RestrictFieldAsset).
        TypeId fieldClass{};
        TypeId fieldAsset{};
        // 같은 후보에 배치가 더한 조건이다(FilterFieldClasses — 없으면 null).
        SharedPtr<Delegate<bool(const TypeLease&)>> classFilter{};
        // 필드 경로 행(29장 ST6d7)과 그 아래다: 그 행 필드까지의 단계 수(0이면 보통 필드 행), 마디
        // 키 씨앗, 그 행의 persistId(짓는 동안 산다).
        uint32 rowDepth = 0;
        uint64 rowSeed = 0;
        StringView rowPersist{};
    };

private:
    struct Entry;
    class PathContents;
    class EditContents;

    // 푼 제자리 기록 하나다: 대상 묶음과 editSteps_ 안 경로 범위다.
    struct FieldEdit {
        uint32 custom = 0;
        uint32 group = 0;
        uint32 stepStart = 0;
        uint32 stepCount = 0;
    };

    // 스키마로 푼 필드 경로 행이다: frame은 끝 필드 앞까지의 경로·상태, counts는 지나는 배열들의
    // 원소 수 해시다.
    struct PathRow {
        const FieldSchema* field = nullptr;
        const TypeSchema* owner = nullptr;
        StructView fieldStruct{};
        Frame frame{};
        uint64 counts = 0;
        bool insideAtomic = false;
    };

    // pathSlots_의 "푼 경로가 없음"이다.
    static constexpr uint32 NoPathRow = NumericLimits<uint32>::Max();

    // 행을 내는 쪽 하나다: 0은 보기 대상, 그다음은 객체 필드 묶음이다(instance는 그 필드 이름 —
    // 보기 대상이면 비어 있다).
    struct Source {
        explicit Source(Allocator& allocator) noexcept : ancestors(allocator) {
        }

        const TypeLease* type = nullptr;
        const InspectorLayoutBuilder* layout = nullptr;
        const FieldSchema* field = nullptr;
        uint32 group = 0;
        StringView instance{};
        // type부터 조상으로 올라가는 lease다(표시 순서·범주 없는 필드의 선언 타입 판정).
        Array<TypeLease> ancestors;
    };

    Result<void> BuildTable(const TypeLease& base) noexcept;
    Result<void> AddSource(const TypeLease& type, const InspectorLayoutBuilder* layout,
                           uint32 group, const FieldSchema* field) noexcept;
    // position번째로 보이는 source 번호다(객체 필드 묶음이 먼저, 보기 대상이 끝 — 47.5.1절 4).
    uint32 ShownSource(usize position) const noexcept {
        return static_cast<uint32>((position + 1) % sources_.Size());
    }

    // 지금 source(currentSource_)의 최상위 필드를 entries 끝에 더한다.
    Result<void> CollectFields(Array<Entry>& entries) noexcept;
    Result<void> CollectTops(Span<const Entry> entries, Array<StringView>& tops) noexcept;
    Result<void> SortTops(Array<StringView>& tops) noexcept;
    Result<void> ClassOrder(const TypeLease& base, Array<uint32>& order) const noexcept;
    // field(노출 규칙과 보임 질의 — 29장 ST6c1 세부 3)를 frame 자리에 보이는지다.
    bool Shown(const FieldSchema& field, const Frame& frame) const noexcept;
    // categoryType은 category가 선언 타입 표시 이름 범주(범주 없는 필드)일 때 그 타입이고(그때 범주
    // 행 Text가 TypeDisplayName이다) 아니면 null이다.
    Result<void> CollectEntry(const FieldSchema& field, const TypeSchema& owner,
                              StructView fieldStruct, Frame frame, StringView category,
                              const TypeSchema* categoryType, Array<Entry>& entries) noexcept;
    // path의 InstancedStruct에 담긴 struct다. 자기 마디가 없는 자리(FlattenStruct 필드·경로 행이
    // 지나는 필드)에 쓴다: 지을 때 모양을 표에 남겨 다시 읽기가 형 바뀜을 보고, 담긴 struct의
    // lease를 표가 쥔다(leases의 맨 뒤). 비었거나 대상마다 다르거나 읽지 못하면 빈 view다. 오류는
    // 할당 실패다.
    Result<StructView> FlatContent(uint32 group, PropertyPath path) noexcept;
    // field의 범주 경로를 out에 둔다. 범주가 없으면 선언 타입 표시 이름이고 그 타입을 돌려준다
    // (있으면 null).
    Result<const TypeSchema*> CategoryOf(const FieldSchema& field, String& out) noexcept;
    // field를 가진 가장 먼 조상(owner가 기준 클래스 사슬이면 조상 lease, struct면 기반 struct
    // 사슬)의 표시 이름·도움말 Text를 node에 둔다(수집기와 같은 선언 타입 id).
    Result<void> FillFieldTexts(InspectorNode& node, const FieldSchema& field,
                                const TypeSchema& owner) noexcept;
    // 조상 lease ancestors[from]부터 위로 field를 가진 가장 먼 조상 스키마다(from은 field를
    // 가진다).
    const TypeSchema& DeclaringAncestor(const FieldSchema& field, usize from) const noexcept;
    // source가 category를 숨기는지다(보기 대상의 배치가 숨긴 범주는 모든 source에서 숨는다).
    bool CategoryHidden(uint32 source, StringView category) const noexcept;
    InspectorCategoryPriority PriorityOf(StringView top) const noexcept;
    const Text* CategoryNameOf(StringView top) const noexcept;
    // 범주의 고급 펼침이다(보기 대상 배치가 먼저 — 없으면 값 없음).
    Optional<bool> ShowAdvancedOf(StringView top) const noexcept;
    bool IsInitiallyCollapsed(StringView top) const noexcept;
    // source가 top 범주에 낼 행이 있는지다(있어도 짓지 못한 구획이면 빈 묶음이 될 수 있다).
    bool HasRows(uint32 source, StringView top, Span<const Entry> entries) const noexcept;
    // 그 가운데 객체 구획이나 사용자 정의 행이 있는지다(숨긴 범주의 것은 세지 않는다).
    bool HasLayoutRows(uint32 source, StringView top) const noexcept;
    Result<void> AddCategoryFields(StringView top, Span<const Entry> entries) noexcept;
    Result<void> FillCategory(uint32 category, StringView top, Span<const Entry> entries) noexcept;
    // 지금 source의 top 범주 행을 짓는다: 구획, 사용자 정의 행, 필드 순이다. grouped면 자기 묶음
    // 행을 만들고 그 아래에 둔다.
    Result<void> AddSourceRows(StringView top, uint32 category, bool grouped,
                               Span<const Entry> entries) noexcept;
    // 지금 source의 묶음 행을 범주 마디 아래에 짓는다(advanced면 고급 필드를 모은 묶음이다).
    Result<uint32> AddInstanceGroup(StringView top, uint32 category, bool advanced) noexcept;
    // 마디 parent 맨 위에 지금 source의 top 범주 객체 구획 행을 짓는다.
    Result<void> AddSections(StringView top, uint32 parent) noexcept;
    // 마디 parent에 지금 source의 top 범주 사용자 정의 행·묶음을 짓는다(기록 순서).
    Result<void> AddCustoms(StringView top, uint32 parent, bool afterFields) noexcept;
    // 지금 source의 top 범주에서 하위 묶음에 드는 행을 그 묶음의 맨 앞에 짓는다(필드 행을 다 지은
    // 뒤에 부른다 — 묶음의 차례는 필드가 정하고, 없는 묶음은 끝에 만든다).
    Result<void> AddGroupedCustoms(StringView top, uint32 parent) noexcept;
    // 행이 드는 범주의 경로다(하위 묶음에 들면 그 묶음까지).
    StringView CustomCategory(uint32 custom) const noexcept;
    // top 범주에 배치가 행으로 준 표시 이름이다(InspectorCustomRow::categoryName — 없으면 null).
    const Text* CustomCategoryName(StringView top) const noexcept;
    // 지금 source의 범주 자리 이름 "{기준 타입}/{범주}[/{instance}]"를 out에 둔다.
    Result<void> AssignCategoryPath(String& out, StringView category) const noexcept;
    // 사용자 정의 기록 하나와 그 자식을 짓는다. 마디 상한에 닿았으면 거짓이다(그만 짓는다).
    Result<bool> AddCustomTree(uint32 custom, uint32 parent, StringView top,
                               StringView groupTag) noexcept;
    // 사용자 정의 마디 하나를 짓는다(묶음 자식이면 groupTag가 persistId·키에 섞인다).
    Result<uint32> AddCustomNode(uint32 custom, uint32 parent, StringView top,
                                 StringView groupTag) noexcept;
    // 보일 필드 경로 행의 경로를 모두 푼다(범주를 정하기 전 — 풀지 못한 행은 범주도 만들지 않는다).
    Result<void> ResolvePathRows() noexcept;
    // 경로 행 하나를 푼다(맞지 않는 경로는 Warning, ShowIf 거짓은 조용히 — 둘 다 행 없음). 오류는
    // 할당 실패다.
    Result<void> ResolvePathRow(uint32 custom) noexcept;
    // 경로 행이 지나는 배열 field의 번호 index를 확인하고 원소 수를 표에 기억한다(index가 모든
    // 대상에 있으면 참).
    Result<bool> CheckPathIndex(const FieldSchema& field, uint32 index, uint32 custom,
                                PathRow& row) noexcept;
    // 경로 행을 만들지 못한 까닭을 행마다 한 번 알린다.
    void WarnPathRow(uint32 custom, StringView reason) noexcept;
    // 제자리 기록(29장 ST6d25)의 경로를 모두 푼다(필드를 모으기 전 — 틀린 경로는 Warning, 값이
    // 없어 못 푼 것은 조용히 뺀다). 오류는 할당 실패다.
    Result<void> ResolveFieldEdits() noexcept;
    Result<void> ResolveFieldEdit(uint32 custom) noexcept;
    // group 대상의 경로 path에 맞는 제자리 기록의 사용자 정의 기록 번호다(없으면
    // InspectorNoCustom).
    uint32 FindFieldEdit(uint32 group, Span<const PathStep> path) const noexcept;
    // 필드·원소 마디 index에 맞는 제자리 기록이 있으면 단다(이름 Text가 정해진 뒤에 부른다).
    void ApplyFieldEdit(uint32 index) noexcept;
    // frame 자리의 field를 보통 행으로 만드는지다: Shown이고 제자리 기록이 숨기지 않았다.
    bool HasRow(const FieldSchema& field, const Frame& frame) const noexcept;
    // 제자리 기록을 쓰지 못한 까닭을 기록마다 한 번 알린다.
    void WarnFieldEdit(uint32 custom, StringView reason) noexcept;
    // 필드 경로 행의 필드 마디(와 자식)를 짓는다.
    Result<uint32> AddPathNode(uint32 custom, uint32 parent, StringView top,
                               StringView groupTag) noexcept;
    // 사용자 정의 기록의 마디를 짓는지다(보임이고, 필드 경로 행이면 경로를 풀었다).
    bool CustomVisible(uint32 custom) const noexcept;
    uint64 CustomSeed(uint64 keyTag, uint32 custom, StringView top,
                      StringView groupTag) const noexcept;
    // "{범주 자리}/{tag}"(묶음 자식은 "{범주 자리}/{묶음 tag}/{tag}")다(AssignCategoryPath).
    Result<void> CustomPersistId(uint32 custom, StringView top, StringView groupTag,
                                 String& out) const noexcept;
    // parent(범주 마디나 instance 묶음 행) 아래에서 범주 경로 path의 묶음 마디를 찾거나 짓는다.
    Result<uint32> FindOrAddGroups(uint32 parent, StringView path) noexcept;
    // owner는 field를 가진 타입(클래스·struct — 인라인 토글 bool을 찾는다)이다.
    Result<void> AddField(const FieldSchema& field, const TypeSchema& owner, StructView fieldStruct,
                          uint32 parent, Frame& frame, bool topLevel) noexcept;
    Result<void> FillFieldNode(uint32 index, const FieldSchema& field, const TypeSchema& owner,
                               const Frame& frame, bool topLevel) noexcept;
    Result<void> AddMembers(StructView view, uint32 parent, Frame& frame) noexcept;
    // Instanced 마디 index의 모양을 묻고, 모든 대상이 같은 형으로 차 있으면 담긴 struct 멤버를
    // 짓는다.
    Result<void> AddInstanced(uint32 index, Frame& frame) noexcept;
    // Optional 마디 index의 모양을 묻고, 모든 대상이 set이고 안쪽이 값 struct면 멤버를
    // 짓는다(seed는 그 마디 키 씨앗).
    Result<void> AddOptional(const FieldSchema& field, StructView innerStruct, uint32 index,
                             uint64 seed, Frame& frame) noexcept;
    // 채운 마디 index(플랫폼별 값 struct 자리 — frame은 그 값까지)를 머리 행으로 바꾸고 덮어쓰기
    // 행을 짓는다(29장 ST6d8 — seed는 머리 키 씨앗).
    Result<void> AddPlatforms(uint32 index, const InspectorPlatformFields& fields, uint64 seed,
                              Frame& frame) noexcept;
    // 머리 head 아래 덮어쓰기 행 하나다(frame은 그 이름의 Map 키 단계까지, name은 그 이름). 마디
    // 상한이면 거짓이다.
    Result<bool> AddPlatformOverride(uint32 head, const FieldSchema& map, StringView name,
                                     bool partial, uint64 seed, const Frame& frame) noexcept;
    // 컨테이너 머리 container 아래 원소 마디를 짓는다(seed는 머리 키 씨앗).
    Result<void> AddElements(const FieldSchema& field, StructView elementStruct, uint32 container,
                             uint64 seed, Frame& frame) noexcept;
    Result<void> FillElementNode(uint32 index, uint32 container, uint32 element,
                                 const Frame& frame) noexcept;
    // 배치가 frame의 필드에 준 후보다(SetFieldOptions — 없거나 원소·InstancedStruct 안이면 null).
    SharedPtr<InspectorFieldOptions> LayoutOptionsOf(const Frame& frame) const noexcept;
    // 경로 단계·키를 테이블에 옮겨 node 경로로 둔다.
    Result<void> StorePath(InspectorNode& node, const Frame& frame) noexcept;
    // Set·Map 키(keyType 형식의 경로 키)의 표시 글자다(29장 ST6b3b 세부 4 — Map 원소 이름·Set 원소
    // 값 칸).
    Result<void> KeyText(ValueType keyType, const PathKey& key, String& out) noexcept;
    Result<uint32> AddNode(InspectorNodeKind kind, uint32 parent, uint64 seed) noexcept;
    uint64 UniqueKey(uint64 seed) const noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    InspectorTable& table_;
    InspectorQueries queries_;
    Array<Source> sources_;
    // 지금 필드를 모으거나 짓는 source다.
    uint32 currentSource_ = 0;
    // 푼 필드 경로 행과, 사용자 정의 기록 번호마다 그 자리다(없으면 NoPathRow).
    Array<PathRow> pathRows_;
    Array<uint32> pathSlots_;
    // 푼 제자리 기록과 그 경로 단계다(ResolveFieldEdits).
    Array<FieldEdit> fieldEdits_;
    Array<PathStep> editSteps_;
    const InspectorLayoutBuilder* layout_ = nullptr;
    Span<const InspectorBuildObject> objects_{};
    Span<const InspectorBuildSection> sections_{};
    Span<const InspectorBuildCustom> customs_{};
    HashSet<uint64>* warned_ = nullptr;
    // 지금 짓는 마디의 대상 묶음 번호다(AddNode가 마디에 두고 키 씨앗에 섞는다).
    uint32 currentGroup_ = 0;
    uint64 typeHash_ = 0;
    StringView typeTool_{};
    bool truncated_ = false;
};

} // namespace rocks::editor
