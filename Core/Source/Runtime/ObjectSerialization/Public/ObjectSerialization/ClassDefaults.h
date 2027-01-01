#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Object/ClassDefaults.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <ObjectSerialization/ObjectGraph.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditObjects.h>
#endif

// 클래스 기본값 레코드를 만들고 읽는다(Docs/Design/RuntimeClassMetadata.ko.md '클래스 기본값 구현
// 명세 — A5a 레코드'). 레코드 자료와 등록 레코드 슬롯은 ObjectRuntime Object/ClassDefaults.h에
// 있고, 인코딩 본문(그래프 저장과 같은 필드 루프·thunk)이 이 모듈에 있어 만드는 쪽이 여기다.
namespace rocks {

class TypeRegistry;

// 지문이 넣는 레코드 형식 버전이다. 레코드 형식을 바꾸면 올린다(모든 지문이 바뀐다). 기본값
// 레코드에는 묶음 배열이 없으므로 그래프 버전 4와 무관하다(Docs/Design/PackedStructArray.ko.md
// 3.3절).
inline constexpr uint32 ClassDefaultsFormatVersion = 3;

// 레코드 경로 조회 결과다: 그 값의 wire와 payload(레코드 byte 안 — 레코드를 지키는 lease 수명 동안
// 유효).
struct DefaultPayload {
    uint32 wire = 0;
    Span<const uint8> bytes{};
};

// lease 클래스의 기본값 레코드를 얻는다. 처음이면 만든다: 생성자를 Registry 밖 임시 인스턴스 둘에
// 실행해(scratch 저장소 — 동시에 산 채로) 그래프 저장과 같은 필드 루프·thunk로 인코딩하고(원본 모드
// — FieldEncodeContext::RawSource), 두 editor 인코딩이 같은지 본 뒤 첫 인스턴스를 cooked 정책으로
// 한 번 더 인코딩하고 지문을 계산해 게시한다(TypeLease::ResolveClassDefaults — 생성 잠금 안 한 번,
// TypeRegistry allocator로 복사). ObjectRegistry를 받지 않으므로 어느 스레드에서나 부를 수 있다.
// 지문 = SHA-256("RocksClassDefaults" ‖ 구성 byte ‖ ClassDefaultsFormatVersion(u32 LE) ‖ 레코드
// byte). 레코드의 강한·weak 참조는 null만이고(아니면 NonNullReference), non-null Soft 참조는
// ClassDefaults::SoftReferences 목록에 담는다. Name은 None만, ClassRef는 TypeRegistry::Acquire로
// 판정한다.
//
// 반환: 레코드(lease가 살아 있는 동안 유효). 오류(diagnostic에 이유·경로): 클래스가 아닌 lease
// InvalidArgument, 추상·completeFieldLayout 거짓·생성 코덱 표지 없음 Unsupported, 비결정 생성자·
// non-null 기본 참조 InvalidArgument, 그 밖의 codec 오류(EncodeFailed — 원본 오류), 할당 실패
// OutOfMemory. 결정적 실패는 등록 세대 동안 기억한다(IsRememberedClassDefaultsFailure).
//
// 사용 예(저장 비교 기준):
//   ClassDefaultsDiagnostic why;
//   auto defaults = AcquireClassDefaults(lease, allocator, &why);
//   if (!defaults) { /* why.reason: 레코드 없음이면 전부 저장 */ }
//   Span<const uint8> base = defaults.Value()->Record(ClassDefaultsConfiguration::Editor);
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<const ClassDefaults*>
AcquireClassDefaults(const TypeLease& lease, Allocator& scratch,
                     ClassDefaultsDiagnostic* diagnostic = nullptr) noexcept;

// 레코드에서 path(lease 스키마로 해석한 경로 — ParsePropertyPath)의 값 wire·payload를 찾는다. 필드
// → 비Atomic struct 멤버 사슬까지 내려간다(Atomic struct는 그 struct 경로까지 — 멤버 경로는
// InvalidArgument). 원소·key 단계(배열·정적 배열·Map·Set·Optional 안쪽)는 기준 위치가 없어
// Unsupported다(되돌리기는 그 필드 통째 — RuntimeClassMetadata 'A5a 레코드'). 레코드에 없는 경로
// (cooked 구성의 EditorOnly 경로 포함)는 NotFound, struct가 아닌 값 뒤의 단계는 TypeMismatch, 빈
// 경로는 InvalidArgument다. scratch는 Record 색인에 쓴다.
//
// 사용 예(A5d 계약 설정 판정 — 필드 payload를 기준과 비교):
//   auto base = FindDefaultPayload(lease, *defaults, path, ClassDefaultsConfiguration::Editor,
//                                  allocator);
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<DefaultPayload>
FindDefaultPayload(const TypeLease& lease, const ClassDefaults& defaults,
                   const PropertyPathBuffer& path, ClassDefaultsConfiguration configuration,
                   Allocator& scratch) noexcept;

// 레코드 유무 분류다(RuntimeClassMetadata 'A5c 지문 연결'): 있음(지문 있음), 레코드 없는
// 타입(IsClassWithoutDefaults — 정상), 실패(그 밖의 기억되는 이유 — 타입 계약 위반).
enum class ClassDefaultsAvailability : uint8 {
    Present,
    WithoutRecord,
    Failed
};

struct ClassDefaultsStatus {
    ClassDefaultsAvailability availability = ClassDefaultsAvailability::Failed;
    // Present일 때 레코드다(lease 수명 동안 유효).
    const ClassDefaults* defaults = nullptr;
    // WithoutRecord·Failed일 때 이유다.
    ClassDefaultsDiagnostic diagnostic{};
};

// 소유 클래스 lease의 선언 subobject 기본값 레코드다(펼친 subobject 표와 같은 수·순서 —
// Docs/Design/Prefab 10.6절). 항목 k = subobject 타입의 생성자 값 위에 소유 클래스 base 사슬의
// InitSubobjectDefaults를 기록 모드로 적용한 값의 Record다(두 벌을 만들어 대조 — 결정성). 그 값의
// non-null Soft 참조는 항목의 SoftReferences에 있다(클래스 레코드와 같다). 타입
// 레코드에 게시·기억한다(ResolveClassDefaults와 같은 규칙). 표가 없으면 빈 span이다. 소유 클래스가
// 추상이거나 subobject 타입이 추상·불완전 배치·손 함수표면 diagnostic의 이유와 Unsupported다(그
// 노드는 전부 저장한다).
//
// 사용 예:
//   auto entries = AcquireSubobjectDefaults(ownerLease, allocator, &why);
//   if (entries) {
//       Span<const uint8> base = entries.Value()[k].Record(ClassDefaultsConfiguration::Editor);
//   }
ROCKS_OBJECTSERIALIZATION_API Result<Span<const ClassDefaults>>
AcquireSubobjectDefaults(const TypeLease& lease, Allocator& scratch,
                         ClassDefaultsDiagnostic* diagnostic = nullptr) noexcept;

// 그래프 노드 하나의 차이 쓰기 기준 Record다(AcquireNodeBaseline). present가 거짓이면 기준이 없는
// 타입(레코드 없는 타입 — 그래프 저장은 그 노드를 전부 쓴다)이고 record는 비어 있다.
struct NodeBaseline {
    bool present = false;
    // 레코드 byte다(기준 레코드를 지키는 lease가 사는 동안 유효).
    Span<const uint8> record{};
};

// 그래프 저장이 노드 하나를 차이로 쓸 때의 기준 Record를 고른다(Docs/Design/Prefab 10.6절 — 노드별
// 기준): owner가 있고 subobject가 0이 아니면(선언 subobject 노드 — NodeTable 종류 1) 소유 클래스
// owner의 subobject 기본값 레코드 중 SubobjectGuid가 subobject인 항목, 그 밖은 node 구체 클래스의
// 레코드다. 레코드 없는 타입(불완전 배치·손 함수표 — 소유 클래스·subobject 타입 포함)은 present
// 거짓이다. 그래프 저장과 프리팹 override 수집·되돌리기가 같은 함수를 써서(Docs/Design/Prefab
// 13.4절) 본문 Record가 이 기준 대비 차이라는 전제가 맞는다. 어느 스레드에서나 부른다.
//
// 사용 예(선언 subobject 노드):
//   auto baseline = AcquireNodeBaseline(nodeLease, &ownerLease, subobjectId,
//                                       ClassDefaultsConfiguration::Editor, allocator);
//   if (baseline && baseline.Value().present) { /* baseline.Value().record와 비교 */ }
//
// 오류: owner가 있는데 subobject 0이거나 owner 표에 subobject가 없음 InvalidArgument, 레코드
// 만들기의 기억되는 실패(레코드 없는 타입 말고 — AcquireClassDefaults·AcquireSubobjectDefaults의
// 오류), 할당 실패.
ROCKS_OBJECTSERIALIZATION_API Result<NodeBaseline>
AcquireNodeBaseline(const TypeLease& node, const TypeLease* owner, Guid subobject,
                    ClassDefaultsConfiguration configuration, Allocator& scratch) noexcept;

// lease 클래스를 AcquireClassDefaults로 분류한다. 패키지 writer(Summary ClassDefaults 행)·
// reader(지문 판정)·쿠커(cookKey 상태)·class-defaults-dump가 같은 분류를 쓴다.
//
// 반환: 분류. 오류: 기억하지 않는 일시 실패(OutOfMemory·Busy·ShuttingDown·NotFound 등 —
// IsRememberedClassDefaultsFailure가 거짓)는 그 오류다(다시 부르면 만들 수 있다).
//
// 사용 예:
//   auto status = ClassifyClassDefaults(lease, allocator);
//   if (!status) { return status.Error(); }
//   if (status.Value().availability == ClassDefaultsAvailability::Present) {
//       const ContentHash digest =
//           status.Value().defaults->Fingerprint(ClassDefaultsConfiguration::Cooked);
//   }
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<ClassDefaultsStatus>
ClassifyClassDefaults(const TypeLease& lease, Allocator& scratch) noexcept;

// object의 값이 클래스 기본값(editor 레코드)과 다른 위치를 out에 모은다(AssetSystem 12.8절 계약
// 판정 — 차이 저장과 같은 같음: wire byte, NaN payload까지). 그래프 저장과 같은 필드 루프로
// 인코딩하되 노드 Record·외부 참조 표를 만들지 않는다: 객체 참조(강한·weak)는 null이 아니면 언제나
// 다름이다(그래프 밖 대상도). 위치는 최상위 필드, 비Atomic 단일 struct는 다른 잎 멤버 경로(A5b
// override 단위와 같은 펼침), 그 밖(Atomic struct·배열·Map·Set·Optional·InstancedStruct)은 그 필드
// 경로이고 스키마 순서다.
//
// 오류(out은 빈다): AcquireType의 오류, 레코드 없는 타입 Unsupported(호출자는 값 판정만 한다),
// 레코드 실패는 그 진단 오류, 인코딩·Record 오류, 할당 실패 OutOfMemory.
//
// 사용 예:
//   Array<PropertyPathBuffer> changed(allocator);
//   if (auto found = FindChangedFields(registry, access, texture, allocator, changed); !found)
//   {...}
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<void>
FindChangedFields(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
                  Allocator& scratch, Array<PropertyPathBuffer>& out) noexcept;

// 살아 있는 객체 하나의 노드 기준이다(AcquireObjectBaseline). baseline.record는 이 값(lease)이 사는
// 동안 유효하다. 이동만 된다.
struct ObjectBaseline {
    // 객체 구체 클래스 lease다.
    TypeLease node;
    // 선언 subobject면 소유(Outer) 클래스 lease, 아니면 빈 lease다.
    TypeLease owner;
    NodeBaseline baseline;
};

// 살아 있는 객체 하나의 노드 기준을 그래프 밖에서 고른다(Docs/Design/RocksStrata 29장 ST6c2 세부 2
// — 그래프 저장 노드 기준 Prefab 10.6절과 같은 규칙): 생성 출처가 ClassSubobject이고 Outer 타입에
// 선언 subobject 표가 있으면 이름 = 소유 필드 도구 이름인 항목의 subobject 기본값 레코드, 그
// 밖(이름이 맞지 않음 포함)은 구체 클래스 레코드다(AcquireNodeBaseline). 레코드 없는 타입은
// baseline.present 거짓이다. Inspector "다름"·되돌리기가 저장 차이와 같은 기준을 쓴다.
//
// 사용 예:
//   auto baseline = AcquireObjectBaseline(registry, access, component,
//                                         ClassDefaultsConfiguration::Editor, allocator);
//   if (baseline && baseline.Value().baseline.present) { /* baseline.Value().baseline.record */ }
//
// 오류: AcquireType·GetOrigin·GetOuter·GetName의 오류, AcquireNodeBaseline의 오류, 할당 실패.
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<ObjectBaseline>
AcquireObjectBaseline(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object, ClassDefaultsConfiguration configuration,
                      Allocator& scratch) noexcept;

// object 값이 baseline(그 객체의 노드 기준 — AcquireObjectBaseline, editor 구성)과 다른 위치를
// out에 모은다. 판정·위치·오류는 위 FindChangedFields(클래스 기본값 기준)와 같고,
// baseline.present가 거짓이면 Unsupported다(위 함수는 이 함수에 클래스 editor 레코드를 넘긴다).
//
// 사용 예:
//   auto baseline = AcquireObjectBaseline(registry, access, part,
//   ClassDefaultsConfiguration::Editor,
//                                         allocator);
//   Array<PropertyPathBuffer> changed(allocator);
//   auto found = FindChangedFields(registry, access, part, baseline.Value().baseline, allocator,
//                                  changed);
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<void>
FindChangedFields(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
                  const NodeBaseline& baseline, Allocator& scratch,
                  Array<PropertyPathBuffer>& out) noexcept;

// FindChangedFields의 바뀐 위치 중 하나가 path에 닿는지다: 바뀐 위치가 path의 앞부분이거나(그
// 위치가 path를 덮는다 — 컨테이너·Atomic struct의 원소·멤버) path가 바뀐 위치의 앞부분이다(path
// 아래 멤버가 바뀌었다). 단계는 필드 ID로만 맞춘다(선택자는 보지 않는다 — 바뀐 위치는 필드
// 단계뿐이다). 빈 path는 거짓이다.
//
// 사용 예:
//   const bool differs = ChangedFieldsTouch(changed.View(), PropertyPath{steps});
ROCKS_OBJECTSERIALIZATION_API bool ChangedFieldsTouch(Span<const PropertyPathBuffer> changed,
                                                      PropertyPath path) noexcept;

// ForEachClassDefaults가 구체 클래스마다 부르는 함수다. 성공이면 defaults(호출 동안만 유효)가 있고
// diagnostic.reason이 None, 실패면 defaults가 null이고 diagnostic에 이유가 있다. 실패를 돌려주면
// 순회를 그 오류로 멈춘다.
using ClassDefaultsVisitor = Result<void> (*)(void* user, TypeId type,
                                              const ClassDefaults* defaults,
                                              const ClassDefaultsDiagnostic& diagnostic) noexcept;

// 등록된 구체 클래스(추상은 뺀다)마다 레코드를 만들어 visitor에 넘긴다(쿠킹 시작·CI 시험 — 실패를
// 미리 드러낸다). 등록 목록을 TypeRegistry 잠금 아래에서 복사한 뒤 하나씩 Acquire해 lease를 쥐므로
// 어느 스레드에서나 부를 수 있다(순회 사이에 해제된 타입은 건너뛴다). 순서는 목록 순서(TypeId
// 순)다. 오류: 목록 복사·Acquire의 오류(NotFound 말고), visitor의 오류.
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<void>
ForEachClassDefaults(TypeRegistry& types, Allocator& scratch, ClassDefaultsVisitor visitor,
                     void* user) noexcept;

// 컨테이너 통째 연산(DecodeValue)이 계획할 때 푼 참조 하나다(payload 안에서 나오는 순서).
struct RevertReference {
    // 저장된 참조 번호다(0은 null이라 적지 않는다).
    uint32 wire = 0;
    bool weak = false;
    // 푼 대상이다(지운 대상이면 null). GC root가 아니다 — 적용할 때 죽은 weak 대상은 null이 된다.
    ObjectHandle target{};
};

// 되돌리기 계획의 연산 하나다(RuntimeClassMetadata 'A5b2 decode 명세', key는 Docs/Design/Prefab
// 13.8.2절, 컨테이너 통째는 Docs/Design/WholeValueRevert.ko.md). kind에 따라 재생한다: Write =
// PathWrite(value — 마지막 단계가 Key면 단일 값 Map 항목 넣기·쓰기), ResetOptional =
// PathResetOptional, EmplaceOptional = PathEmplaceOptional(이어지는 멤버 연산이 값을 채운다),
// DecodeValue = 컨테이너 값(배열·정적 배열·Map·Set·InstancedStruct·PropertyBag)을 저장 payload로
// 통째로 바꾸기, InsertKey = PathInsertKey(마지막 단계 Key — Set 원소), EraseKey =
// PathEraseKey(마지막 단계 Key — 이미 없으면 성공). key 단계의 key는 연산이 소유한다(keyWire —
// PathKey 정규형 byte). 이동 전용이다.
struct RevertOperation {
    enum class Kind : uint8 {
        Write,
        ResetOptional,
        EmplaceOptional,
        DecodeValue,
        InsertKey,
        EraseKey
    };

    explicit RevertOperation(Allocator& allocator) noexcept
        : value(allocator), keyWire(allocator), payload(allocator), references(allocator) {
    }

    RevertOperation(RevertOperation&&) noexcept = default;
    RevertOperation& operator=(RevertOperation&&) noexcept = default;

    // 연산의 경로 view다(이 연산이 사는 동안, 다음 Path() 호출까지 유효 — key 단계면 keys가 이
    // 연산의 key를 가리킨다).
    PropertyPath Path() const noexcept {
        if (!keyed) {
            return PropertyPath{Span<const PathStep>(steps, stepCount)};
        }

        keyView_ = PathKey{keyKind, keyWire.View()};
        return PropertyPath{Span<const PathStep>(steps, stepCount),
                            Span<const PathKey>(&keyView_, 1)};
    }

    Kind kind = Kind::Write;
    PathStep steps[MaxPropertyPathSteps]{};
    usize stepCount = 0;
    // 상자에 담을 자리까지의 단계 수다(없으면 0): 검증 hook(Validate)이 있는 가장 바깥 struct나
    // Optional<struct>, 객체 밖 필드와 setter 없는 getter 필드는 최상위 필드(1). 그 자리의 이어진
    // 연산은 상자 하나에 재생하고 한 번 검증해 게시한다(리플렉션 B9n6).
    usize boxSteps = 0;
    // Write의 값이다(그 밖의 kind는 비어 있다).
    FieldValue value;
    // 마지막 단계가 Key인지와 그 key(종류·정규형 byte)다.
    bool keyed = false;
    ValueKind keyKind = ValueKind::Opaque;
    Array<uint8> keyWire;
    // DecodeValue가 읽을 저장 값(wire 종류와 payload 사본)과 그 안의 참조를 푼 결과다(그 밖의
    // kind는 비어 있다). 적용은 이것을 바꾸지 않으므로 계획 하나를 여러 객체에 쓸 수 있다.
    uint32 wire = 0;
    Array<uint8> payload;
    Array<RevertReference> references;

private:
    // Path()가 내는 key view다(keyWire를 가리킨다 — 이동해도 버퍼가 따라가므로 Path()마다 다시
    // 만든다).
    mutable PathKey keyView_{};
};

// 되돌리기 계획이다: 대상 객체와 순서대로 재생할 연산들. PlanRevert가 채우고 ApplyRevert가 쓴다.
struct RevertPlan {
    explicit RevertPlan(Allocator& allocator) noexcept : operations(allocator) {
    }

    ObjectHandle object{};
    Array<RevertOperation> operations;
    // 경로의 최상위 필드에 생성 setter가 있는지다(Docs/Design/ChangeNotification.ko.md CN-D14 —
    // CN2b2). 있으면 ApplyRevert가 연산 전부를 최상위 필드 상자 하나에 적용한 뒤 setter를 한 번
    // 부르고(멤버마다 Apply하지 않는다), 계획은 ReadOnly를 막지 않는다.
    bool throughSetter = false;
};

// object의 path(필드 → struct 멤버 단계만 — ParsePropertyPath로 해석)를 클래스 기본값(Editor
// 레코드)으로 되돌리는 계획을 만든다. 대상 값은 바꾸지 않는다: 레코드의 그 경로 payload를 binary로
// 해석해(텍스트 왕복 없음) 연산으로 펼친다 — 단일 값·bitfield·Optional 단일 값은 Write,
// 비Atomic·Atomic struct는 멤버마다(Transient 제외), Optional<struct>는 unset이면 ResetOptional,
// set이면 EmplaceOptional + 멤버, 컨테이너(배열·정적 배열·Map·Set·InstancedStruct·PropertyBag)는
// 비어 있어도 DecodeValue 하나다. 참조 기준은 null, Name은 대상 Registry 풀로 intern, ClassRef는
// 지금 TypeRegistry에서 Base 파생을 다시 본다.
//
// 컨테이너는 쓰기 전에 payload 전체를 검증한다. 통째로 바꾸는 값 안쪽의 ReadOnly 멤버는 막지
// 않는다(원소를 새로 만든다). 원소가 옛 버전 struct면 등록된 마이그레이션을 거친다.
//
// 오류(실패하면 out.operations는 비어 있다): 빈 경로·단계 수 초과 InvalidArgument, 원소·key 단계
// Unsupported, 경로 위 어디든 ReadOnly 유효 플래그 Unsupported(되돌리기 전체 거부), 강한 참조·
// Registry 컨테이너·복사할 수 없는 NATIVE 멤버를 담은 컨테이너 값 Unsupported(분리된 값에 담지
// 못한다), 어느 컨테이너든 MaxElements 초과 CapacityExceeded, AcquireType·
// AcquireClassDefaults(diagnostic에 이유)·FindDefaultPayload의 오류, Name intern 실패, ClassRef
// 재판정 실패(NotFound·InvalidArgument), 할당 실패 OutOfMemory. scratch는 레코드 색인·연산 목록·값
// 복사에 쓴다(out도 그 allocator여야 한다).
//
// 사용 예(asset-set --reset=: 모든 경로를 먼저 계획한 뒤 적용):
//   RevertPlan plan(allocator);
//   if (auto planned = PlanRevert(registry, access, asset, path, allocator, plan); !planned) {
//       return planned;
//   }
//
//   auto applied = ApplyRevert(registry, access, plan);
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<void>
PlanRevert(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
           const PropertyPathBuffer& path, Allocator& scratch, RevertPlan& out,
           ClassDefaultsDiagnostic* diagnostic = nullptr) noexcept;

// 계획의 연산을 순서대로 재생한다(EraseKey는 key가 이미 없으면 성공). 최상위 setter 필드 계획은 그
// 필드를 상자 하나에 재생한 뒤 setter를 한 번 불러 원자적이다. setter 없는 계획은 다음 묶음마다 그
// 자리만 상자에 재생한 뒤 한 번 게시해 원자적이다(상자 위 실패면 그 값은 그대로 — 둘레 struct의
// 다른 멤버는 복사하지 않는다):
//   - 검증 hook이 있는 가장 바깥 struct나 Optional<struct> 안의 이어진 연산(boxSteps가 같은 자리 —
//     중간 값이 아니라 다 쓴 값을 한 번 검증한다). 객체 밖 필드와 setter 없는 getter 필드는 최상위
//     값째가 그 자리다. 강한 참조를 담은 Optional<struct>는 상자에 담지 못해 연산마다 쓴다.
//   - 컨테이너 통째(DecodeValue). 위 자리 안에 있으면 함께 담는다.
//   - key 지우기와 그 뒤 같은 컨테이너에 key 넣기(Name key 대소문자 변형).
// 최상위 필드 통지는 묶음마다 한 번이다. 그 밖은 연산마다 원자적이고 통지하며, 계획 전체는
// 원자적이지 않다(중간 실패면 앞 묶음·연산은 이미 적용됐다).
//
// DecodeValue는 기준에 없는 멤버(Transient, 기준을 저장한 뒤 더해진 멤버)를 기본값으로 둔다. 계획
// 뒤 죽었거나 파괴가 요청된 weak 대상은 null이 된다.
//
// 남는 실패: 경로 API의 수명·고정·할당 오류, struct 검증 hook 거부(InvalidArgument — failure에
// StructValidation), 분리 뒤 대상이 바뀜(Busy), 단일 값·key 연산의 쓰기 검증(CapacityExceeded·
// InvalidArgument), 계획 뒤 담긴 형식이 사라짐(Unsupported). failure가 있으면 실패한 연산의 사유를
// 채운다.
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<void>
ApplyRevert(ObjectRegistry& registry, const ObjectAccessContext& access, const RevertPlan& plan,
            PropertyPathFailure* failure = nullptr) noexcept;

// plan을 object에 재생한다(계획의 object 대신 — 계획 값은 타입 레코드에서만 나오므로 같은 타입
// 객체마다 계획 하나를 다시 쓴다, Docs/Design/ChangeNotification.ko.md CN-D29). object는 계획을
// 만든 객체와 같은 타입이어야 한다(아니면 경로 API의 오류). 그 밖은 위 ApplyRevert와 같다.
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<void>
ApplyRevert(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
            const RevertPlan& plan, PropertyPathFailure* failure = nullptr) noexcept;

// 구현·시험 전용이다(편집 진입점 EditRevertToClassDefault가 쓴다).
namespace detail {

// PlanRevert의 본체다(객체 대신 타입 lease — 클래스 기본값 레코드에서 path의 기본값 연산을 만든다).
// inspect는 검사 모드다(편집 기본값 검사 CheckEditDefaults — 되돌리기는 거짓): ReadOnly
// 위치도 읽고, 컨테이너 값(DecodeValue를 낼 자리)과 스키마를 모르는 struct 멤버는 연산 없이
// 건너뛴다.
// out.object는 건드리지 않는다. 오류는 PlanRevert와 같다.
ROCKS_OBJECTSERIALIZATION_API Result<void>
PlanDefaultValues(TypeRegistry& types, NamePool* names, const TypeLease& type,
                  const PropertyPathBuffer& path, Allocator& scratch, RevertPlan& out,
                  ClassDefaultsDiagnostic* diagnostic, bool inspect) noexcept;

// ApplyRevert(object)이고 applied에 적용한 연산 수를 둔다(편집 결과의 Partial 판정 — throughSetter
// 계획은 setter가 넣을 때 전부라 0 또는 전부다).
ROCKS_OBJECTSERIALIZATION_API Result<void>
ApplyRevertCounted(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
                   const RevertPlan& plan, PropertyPathFailure* failure, usize& applied) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// plan을 object에 재생하면 값이 바뀌는지다(계획 연산과 지금 값 비교 — Write는
// EditValueDiffers(getter 필드는 getter 값과 메모리 값 둘 다), ResetOptional은 지금 set,
// EmplaceOptional은 지금 unset, DecodeValue는 FindChangedFields(클래스 기본값 — 계획마다 한 번)가
// 그 자리를 다르다고 함). getter 필드의 DecodeValue, 읽기 실패, key 연산(InsertKey·EraseKey —
// 클래스 기본값 계획은 만들지 않는다)은 참이다(판정할 수 없으면 바뀐다고 본다). 클래스 기본값
// 계획에만 쓴다.
ROCKS_OBJECTSERIALIZATION_API bool RevertWouldChange(ObjectRegistry& registry,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle object,
                                                     const RevertPlan& plan) noexcept;
#endif

} // namespace detail

// 기준 값의 참조 번호(0 아님)를 handle로 바꾼다(PlanRevertTo가 계획 동안 부른다). null handle을
// 돌려주면 null로 쓴다(지운 대상). 실패를 돌려주면 계획이 그 오류로 멈춘다.
using RevertReferenceResolver = Result<ObjectHandle> (*)(void* user, uint32 local) noexcept;

// PlanRevertTo의 기준 값이다: 경로 위치(마지막 단계가 Key면 그 컨테이너 필드)의 저장 wire와
// payload(EncodeObjectRecord·그래프 Record 안 그 필드 값 — 호출자가 기준 Record를 고른다, 수명은
// 계획 동안). 참조 번호는 resolve로 푼다(null이면 0 아닌 번호는 InvalidArgument — 클래스 기본값
// 레코드처럼 참조가 늘 null인 기준).
struct RevertBaseline {
    uint32 wire = 0;
    Span<const uint8> payload{};
    RevertReferenceResolver resolve = nullptr;
    void* user = nullptr;
};

// object의 path를 baseline 값으로 되돌리는 계획을 만든다(Docs/Design/Prefab 13.8.2절 — PlanRevert의
// 기준 일반화, Prefab 인스턴스를 원형 값으로 되돌리기). path는 필드 단계이고 마지막 단계만 Key일
// 수 있다(그 필드가 Map·Set이고 path.keys 하나). 필드 단위의 연산은 PlanRevert와 같다(컨테이너는
// DecodeValue 하나). key 단계는 기준 컨테이너에 그 key가 있으면(컨테이너 동등 규칙 SamePathKey —
// Name은 대소문자 무시) 기준 key byte로 InsertKey(Set)·Write(Map), 없으면 EraseKey다. Name key는
// 대소문자 변형 항목이 남지 않게 EraseKey 뒤 넣는다(그 항목은 컨테이너 끝으로 간다). struct 값
// Map은 key 단위가 아니라 필드 통째가 되돌리기 단위다.
// ReadOnly·setter 규칙은 PlanRevert와 같다(최상위 setter 필드면 throughSetter). object 값은 바꾸지
// 않는다. 단일 값은 지금 스키마로 검증하지 않는다(값 규칙은 쓰기 때 경로 API가 본다 — 클래스
// 기본값과 달리 기준이 지금 스키마를 통과한다는 보장이 없다). 컨테이너 통째는 계획할 때 전부
// 검증한다.
//
// 오류(실패하면 out.operations는 비어 있다): 빈 경로·단계 수 초과·Key가 마지막이 아님·Map·Set이
// 아닌 필드의 Key·keys 수 불일치 InvalidArgument, 없는 필드 NotFound, struct가 아닌 값 뒤의 단계
// TypeMismatch, ReadOnly 위치와 분리된 값에 담지 못하는 컨테이너(강한 참조·Registry 컨테이너·
// 복사할 수 없는 NATIVE 멤버를 담음), 담긴 struct나 PropertyBag 서술의 형식이 등록되지 않음, 생성
// 스레드 밖의 새 PropertyBag 배치, 단일 값이 아닌 key 단위 Unsupported, 어느 컨테이너든
// MaxElements 초과 CapacityExceeded, resolver 없는 0 아닌 참조 번호 InvalidArgument, resolver의
// 오류, 기준 wire 불일치 TypeMismatch·payload 손상 CorruptData, Name intern·ClassRef 재판정 실패,
// 할당 실패. scratch는 연산 목록·값 복사에 쓴다(out도 그 allocator여야 한다).
//
// 사용 예(원형 노드 Record의 값으로 되돌리기):
//   RevertBaseline baseline{unit.wireType, unit.payload, &ResolveNode, &nodes};
//   RevertPlan plan(allocator);
//   if (auto planned = PlanRevertTo(registry, access, node, path, baseline, allocator, plan);
//       !planned) {
//       return planned;
//   }
//
//   auto applied = ApplyRevert(registry, access, plan);
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<void>
PlanRevertTo(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
             PropertyPath path, const RevertBaseline& baseline, Allocator& scratch,
             RevertPlan& out) noexcept;

// PlanRevert 뒤 ApplyRevert다(경로 하나를 바로 되돌릴 때).
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<void>
RevertToDefault(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
                const PropertyPathBuffer& path, Allocator& scratch,
                PropertyPathFailure* failure = nullptr,
                ClassDefaultsDiagnostic* diagnostic = nullptr) noexcept;

#if ROCKS_WITH_EDITOR_DATA

// 다중 선택 객체의 path를 클래스 기본값(Editor 레코드)으로 되돌리는 편집이다(Inspector "클래스
// 기본값으로" — Docs/Design/ChangeNotification.ko.md CN-D29, UE
// FPropertyValueImpl::ResetToDefault와 달리 기준은 archetype이 아니라 클래스 기본값이다 — Prefab
// 인스턴스 되돌리기는 Prefab 경로). 사전 단계로 서로 다른 타입마다 PlanRevert를 한 번 하고(실패하면
// hook·관찰자 없이 그 오류 — diagnostic에 이유), EditObjects(항목 하나 — path, Committed |
// ResetToDefault, origin)로 쓴다: 되돌려도 값이 같은 객체는 뺀다(RevertWouldChange — UE도 기본값과
// 다른 객체만 쓴다), 쓰기는 그 타입 계획의 ApplyRevert(object)이고 연산 일부만 적용된 실패는
// Partial이다. 오류: 빈 objects·빈 path InvalidArgument, 객체 타입 조회 오류, PlanRevert의 오류,
// 할당 실패, 그 밖은 EditObjects와 같다. scratch는 계획에 쓴다(호출 동안).
//
// 사용 예(선택한 컴포넌트들의 mobility를 기본값으로):
//   auto reverted = EditRevertToClassDefault(registry, access, selected, mobilityPath, allocator,
//                                            EditOrigin::User);
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<EditOutcome>
EditRevertToClassDefault(ObjectRegistry& registry, const ObjectAccessContext& access,
                         Span<const ObjectHandle> objects, const PropertyPathBuffer& path,
                         Allocator& scratch, EditOrigin origin,
                         ClassDefaultsDiagnostic* diagnostic = nullptr) noexcept;

// 다중 선택 객체의 path를 객체마다 노드 기준(AcquireObjectBaseline — 선언 subobject는 소유 클래스의
// subobject 기본값) 값으로 되돌리는 편집이다(Docs/Design/RocksStrata 29장 ST6c2 세부 2 — Inspector
// "Reset to Default", UE FPropertyHandleBase::ResetToDefault). path는 선택자 없는 필드 단계(최상위
// 필드·struct 멤버)다. 사전 단계로 객체마다 기준을 얻고 FindChangedFields + ChangedFieldsTouch로
// 다름을 정한 뒤, 다른 객체만 기준 레코드의 path 단위(FindRecordUnit)로 PlanRevertTo를 계획한다
// (resolver 없음 — 기준의 참조는 null이어야 한다). 실패하면 hook·관찰자 없이 그 오류다.
// EditObjects(항목 하나 — path, Committed | ResetToDefault, origin)의 다름 콜백은 사전 단계 결과,
// 쓰기는 그 객체 계획의 재생이다(일부 연산만 적용이면 Partial). 다른 객체가 없으면 아무것도 쓰지
// 않는다(EditObjects 결과의 unchanged). scratch는 기준·계획에 쓴다(호출 동안).
//
// 사용 예(선택한 컴포넌트들의 limit를 기준으로):
//   auto reverted = EditRevertToNodeBaseline(registry, access, selected, limitPath, allocator,
//                                            EditOrigin::User);
//
// 오류: 빈 objects·빈 path·선택자 있는 단계 InvalidArgument, 레코드 없는 타입 Unsupported, 기준에
// path 단위가 없음 NotFound, AcquireObjectBaseline·FindChangedFields·FindRecordUnit·PlanRevertTo의
// 오류, 할당 실패, 그 밖은 EditObjects와 같다.
[[nodiscard]] ROCKS_OBJECTSERIALIZATION_API Result<EditOutcome>
EditRevertToNodeBaseline(ObjectRegistry& registry, const ObjectAccessContext& access,
                         Span<const ObjectHandle> objects, PropertyPath path, Allocator& scratch,
                         EditOrigin origin) noexcept;

#endif

} // namespace rocks
