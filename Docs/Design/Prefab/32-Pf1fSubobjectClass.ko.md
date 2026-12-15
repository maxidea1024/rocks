# prefab 설계 — 선언 subobject 형 교체(PF1f)

[목차](README.ko.md)

### 16.40 PF1f 상세(개정 168, 설계 리뷰 반영 개정 169 — 16.40.7절)

파생 클래스가 상속한 선언 subobject의 생성 형을 그 형의 파생으로 바꾼다. UE에서는 `SetDefaultSubobjectClass`가 하는 일이다. [10장](07-Pf1ClassSubobjects.ko.md) 10.1·10.8절에서 "후속"으로 남겼던 항목이다.

요청: Engine Components 세션, 2026-12-15. CM16b3 crowd AI 컨트롤러가 이 기능을 기다린다([엔진 런타임](../EngineRuntime/42-AiNavComponents.ko.md) 42.5절 ERD145). 그 컨트롤러는 `AiController.pathFollowing`을 `CrowdFollowingComponent`로 바꾼다. 요청 세션이 답한 조건은 넷이다.

1. 바꾼 형은 선언 형의 파생이다. 기반 코드는 선언 형으로 `With<>`를 빌린다.
2. 파생 소유 클래스의 `InitSubobjectDefaults` hook이 바꾼 형의 파생 필드에 쓴다.
3. 저장·로드·재생성 remap이 바꾼 형으로 왕복한다.
4. subobject Tick 간선 등록은 형과 무관하다.

#### 16.40.1 UE 5.8 대조(로컬 클론 `release` f45729c0b)

- `FObjectInitializer::SetDefaultSubobjectClass(Name, Class)`(`CUO/Public/UObject/UObjectGlobals.h:1459–1474`)는 파생 생성자의 초기화 목록에서만 부를 수 있다. 생성자 본문에서 부르면 Fatal이다(`AssertIfSubobjectSetupIsNotAllowed`, `CUO/Private/UObject/UObjectGlobals.cpp:4746–4750`).
- `FOverrides::Add`(`UObjectGlobals.cpp:4581–4643`): 가장 파생된 생성자가 먼저 적으므로 가장 파생된 교체가 이긴다. base가 나중에 다른 교체를 적으면, 이미 적힌 교체가 그 형의 파생이어야 한다. 아니면 Error 로그를 남기고 base의 형을 쓴다.
- `FOverrides::Get`(`:4685–4736`, `IsLegalOverride` `:4738–4744`): 교체 형이 `CreateDefaultSubobject`의 ReturnType(필드 형)의 파생이 아니면 Error 로그를 남기고 기본 형으로 만든다(`:5853`에서 호출).
- 쓰는 예: `ADetourCrowdAIController`(`AIModule/Private/DetourCrowdAIController.cpp:8–10`)가 `PathFollowingComponent`를 `UCrowdFollowingComponent`로 바꾼다. 원래 선언은 `AIController.cpp:44`의 `CreateOptionalDefaultSubobject<UPathFollowingComponent>`다.
- 추상 교체 형: UE는 null을 돌려주고 Warning을 남긴다(`UObjectGlobals.cpp:5857–5864`). Rocks는 컴파일 오류다(SC2).
- 같은 형: UE `IsLegalOverride`는 `IsChildOf`가 자기 자신을 포함하므로 같은 형도 받는다. Rocks는 의미 없는 교체라 오류로 본다(SC3).
- 저장된 DSO 로드(`LinkerLoad.cpp:6217–6305`): 메모리 객체 형이 저장 형과 정확히 같으면 그 객체를 쓴다. 메모리 형이 저장 형의 파생이 아니면(교체를 뺀 경우) "Object changed type on load" Log를 남기고 그 객체 위에 로드한다. 교체를 **더한** 경우(메모리 객체가 저장 형의 파생)는 두 분기 어디에도 들지 않고 저장 LoadClass로 생성 경로에 들어간다(`StaticConstructObject_Internal`의 같은 이름 대체, `UObjectGlobals.cpp:3517–3540`). 최종 형이 무엇인지는 확인하지 않았다(미확인). Rocks 규칙(16.40.5 — 표 형이 이김)은 UE 대조가 아니라 Rocks 결정이다.

#### 16.40.2 결정

| ID | 결정 | 근거 |
|---|---|---|
| SC1 | 교체는 **파생 클래스 선언**이다. `ROCKS_CLASS(SubobjectClass(<상속 subobject 필드 도구 이름> = "<형 C++ 철자>", …))` | 펼친 subobject 표는 스키마 데이터다. graph 복원·기본값 레코드·모듈 descriptor가 이 표를 실행 없이 읽는다. UE는 생성자를 실행해서 형을 알지만 Rocks 표는 컴파일 때 정한다(10.2절) |
| SC2 | 잘못된 교체는 MetaCompiler 오류와 등록 `TypeMismatch`(교체 형이 등록돼 있지 않으면 `NotFound`)다. UE처럼 로그를 남기고 기본 형으로 되돌리지 않는다 | 조용한 대체 금지 원칙. 그리고 컴파일 때 알 수 있는 오류다 |
| SC3 | 교체 형은 그 항목의 **실효 형**(base 사슬이 이미 바꾼 형 포함)의 엄격한 파생이다 | UE `Add`의 단조 규칙과 같다(UE는 같은 형도 받지만 Rocks는 의미 없는 교체를 거부한다). 실효 형의 파생이면 필드 `T`의 파생도 성립한다(조건 1) |
| SC7 | subobject 기본값 레코드 지문은 항목 형을 이미 담는다 — 따로 넣지 않는다(개정 172 정정) | 지문은 본문 쿠킹 유도 키와 PrefabRevision의 입력이다. 레코드 byte의 envelope header(`Record.h` — magic·schema Guid·schemaVersion)가 그 레코드를 만든 형의 TypeId(= 표 항목 형)를 싣는다. 그래서 저장 필드가 새로 없는 교체를 더하거나 빼도 지문·키가 바뀐다 |
| SC4 | 표의 모양(순서·id·attachParent·flags)은 바뀌지 않는다. 형 칸만 바뀐다 | 표 앞부분이 같아야 한다는 상속 규칙(10.2절)을 지킨다. graph 종류 1 노드(`{owner, subobjectId}`)에는 형 칸이 없으므로 형식이 바뀌지 않는다 |
| SC5 | 파생 형으로 쓰는 hook 접근은 `With<U>(field, fn)`이다. 기존 `With(field, fn)`은 선언 형 `T`로 그대로 쓴다 | 조건 1·2 |
| SC6 | 제거(UE `DoNotCreateDefaultSubobject`)는 계속 두지 않는다 | 3.2절 결정 그대로다(비활성화는 `enabled` 덮기) |

#### 16.40.3 선언과 MetaCompiler

```cpp
// Gameplay/Public/Gameplay/Ai/CrowdAiController.h(예 — CM16b3)
#include <Gameplay/Ai/CrowdFollowingComponent.h>

ROCKS_CLASS(SubobjectClass(pathFollowing = "::rocks::CrowdFollowingComponent"))
class ROCKS_GAMEPLAY_API CrowdAiController : public AiController {
    ...
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;
};
```

- 지정자 문법은 기존 묶음 값(`Settings(Branch="…", …)`)과 같다. 키는 필드 도구 이름(ASCII 식별자)이고 값은 문자열이다. 지금 `Specifiers.Class`(`Specifiers.cs:236–247`)는 묶음 값을 받지 않는다(STRUCT `Settings`만 받음) — `SubobjectClass` 묶음 처리를 더한다. 키 중복은 `Parse`의 일반 오류("duplicate specifier", `Specifiers.cs:915–918`)가 먼저 막는다. 키 첫 글자는 ASCII 문자여야 한다(`:865`) — `_`로 시작하는 필드 도구 이름은 키로 쓸 수 없다(한계).
- 형 철자 규칙은 `Within`과 같다(리플렉션 B9h2, `CompilerDriver.cs:752–800`). 전역 범위에서 쓴 완전한 이름이어야 하고, 그 헤더를 클래스보다 먼저 include해야 한다. clang 앞단은 별칭 탐침으로 정규 이름을 얻고, header 앞단은 `Within`처럼 글자만 다듬는다(`HeaderFrontEnd.Normalize`). 그래서 철자는 리플렉션 클래스의 완전한 이름이어야 하고 C++ 별칭(`using X = FancyPart;`의 `::ns::X`)·namespace 별칭은 쓸 수 없다 — header 앞단은 리플렉션 클래스가 아니라며 RMC3002로 거부한다(개정 171). clang 앞단도 별칭 탐침의 정규 이름이 다듬은 철자와 다르면 RMC3002로 거부해 두 앞단이 같은 결과를 낸다(PF1f1 리뷰 반영, 개정 173 — Within은 아직 clang 앞단이 별칭을 푼다). 두 앞단의 결과는 shadow 비교로 같아야 하므로 교체 철자와 정규 이름을 앞단 모델 덤프(`HeaderParsing/FrontEndModelDump.cs:69–70` 옆)에 더한다.
- 모듈 안 등록 순서(`SchemaValidator.cs:1517–1526`): 지금은 자기 `Subobject` 필드의 참조 형만 소유 클래스보다 먼저 등록한다. 교체 형은 파생 클래스의 필드가 아니므로 이 순서 방문에 `SubobjectClass`의 교체 형(같은 모듈 클래스)을 더한다. 안 하면 교체 형을 소유 클래스보다 뒤에 선언한 모듈에서 등록이 `NotFound`로 실패한다(CM16b3는 둘 다 Gameplay다).
- 검사(진단 번호는 구현 때 다음 빈 RMC 번호로 정한다):
  - 키가 base 사슬의 펼친 표에 없다. 자기 클래스가 선언한 항목이다(그때는 필드 형을 바로 쓴다).
  - 형이 리플렉션 클래스가 아니다(리플렉션 struct·enum 포함 — 일반 해석 오류 RMC2003보다 먼저 RMC3002, 개정 173). 추상이다. EditorOnly다. 실효 형과 같거나 실효 형의 파생이 아니다(SC3).
  - 한 클래스가 같은 항목을 두 번 바꾼다(묶음 키 중복 — 지정자 `Parse`의 일반 오류 RMC2000 "duplicate specifier").
- 펼친 표(MetaCompiler `ClassModel.Subobjects`): base 표를 복사한 뒤 교체 항목의 형만 바꾸고, 그 뒤에 자기 항목을 둔다. 모듈 descriptor는 이미 펼친 표의 항목마다 형을 싣는다(`ModuleDescriptor.cs` `WriteSubobjects`). 그래서 다른 모듈의 파생 클래스도 실효 형을 그대로 읽는다. descriptor 형식은 바뀌지 않는다.
- 부착: 항목의 `attachParent`는 선언한 클래스가 정한 값 그대로다. 교체 형이 부착 필드(`SubobjectAttach`)를 새로 가지더라도, 생략 규칙으로 정한 −1을 다시 계산하지 않는다(표 모양 불변 — SC4). 교체 형은 실효 형의 파생이므로, 부착 부모 형·자식 부착 필드 형 규칙(RMC3002)은 저절로 성립한다. 파생 클래스가 **새로 선언한** 항목의 생략 부착(Root에 붙는지)은 교체를 적용한 뒤의 실효 Root 형으로 정한다(교체 표를 먼저 만들고 자기 항목을 더하므로 — 개정 171).
- 생성 코드: 교체마다 `static_assert(IsBaseOfV<선언 T, 교체 형>)`를 둔다. 본 C++ 컴파일이 철자 해석을 다시 확인하는 것이다. 표 상수의 `type`은 교체 형의 TypeId다. `RuntimeSubobjectOps`(필드 thunk)는 필드를 선언한 클래스의 것이라 바뀌지 않는다.

#### 16.40.4 등록(ObjectRuntime)

- base 상속 비교(`TypeRegistryRegister.cpp:948`)는 형만 완화한 새 함수로 바꾼다. 형이 같거나, 파생 항목 형이 base 항목 형의 파생이면 통과다. 형 사슬은 잠금 안에서 Registry 타입 기록으로 본다.
- 오류 순서: 지금 상속 비교는 항목 형 찾기(`FindLocked` — `:972–975`, 없으면 `NotFound`)보다 앞에 있다. 완화 비교가 교체 형을 찾지 못하면 `TypeMismatch`가 아니라 `NotFound`를 돌려준다(항목 형 찾기를 상속 비교 앞으로 옮긴다). 파생이 아니면 `TypeMismatch`다.
- 잠금 밖 표 모양 검사 `ValidateSubobjectList`의 "표 형 = 소유 필드 T 그 자체" 조건은 base 표를 모르므로 잠금 안으로 옮긴다(`OwnSubobjectTypesMatchFields` — 구현 때 찾은 지점, 개정 170). 자기 항목(base 표 뒤)은 여전히 T 그 자체여야 하고(`InvalidArgument`), 상속 항목은 위 사슬 비교가 본다. 상속 항목은 base 항목이 귀납적으로 T 그 자체이거나 그 파생이므로 T의 파생이다.
- `InheritsSubobjects`(`TypeRegistrySubobjects.cpp:171`)는 정확히 같음 비교로 남긴다. 잠금 밖에서 두 lease만 보는 배치 비교 `HasSameObjectLayout`(`TypeLease.cpp:815–824`)이 쓰고, 그 함수는 Sparks 재적재 판정(`ScriptReloadClasses.cpp:749·752`)과 `ObjectRegistryRevision.cpp:67`이 쓴다. 배치가 같은 두 revision 사이에서 subobject 형이 바뀌면 다른 배치다.
- 교체 형 레코드는 소유 클래스의 의존이 된다. 지금도 표의 모든 형을 의존으로 잡으므로 바뀌는 것이 없다.

#### 16.40.5 런타임

바뀌는 코드가 거의 없다. 생성 경로가 모두 펼친 표의 `type`을 읽기 때문이다. 아래 항목은 시험으로 확인한다.

- 생성: `CreateDeclaredSubobjects`(SpawnActor·graph 복원 2a·prefab spawn 공통 — 10.3절)는 교체 형으로 만든다. 소유 필드 `ObjectRef<T>`에 파생 객체 handle이 들어간다.
- hook: base 사슬 hook이 먼저 돌고 파생 hook이 나중에 돈다(지금 순서). 그래서 base의 `With(field, fn(T&))`가 쓴 값 위에 파생의 `With<U>`가 쓴다.
- `SubobjectDefaultsContext::With(field, fn)`: `static_cast<T&>`는 교체 형이 `T`의 파생이므로 안전하다. 주석의 "표의 생성 타입은 필드의 T 그 자체다"를 "T 또는 그 파생(PF1f)"으로 고친다.
- 새 `With<U>(field, fn)`:

  ```cpp
  // field가 가리키는 subobject를 U&로 넘겨 fn을 부른다. U는 필드 T의 파생이어야 한다(static_assert).
  // 실제 생성 형(펼친 표 항목 형)이 U의 파생이 아니면 InvalidArgument이고 fn을 부르지 않는다.
  // 소유 객체가 Owner가 아님·선언 subobject 필드가 아님 — InvalidArgument(With와 같다).
  template <class U, class Owner, class T, class F>
  Result<void> With(ObjectRef<T> Owner::* field, F&& fn) noexcept;

  Result<void> CrowdAiController::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
      return context.With<CrowdFollowingComponent>(
          &CrowdAiController::pathFollowing, [](CrowdFollowingComponent& crowd) noexcept {
              crowd.SetCrowdSeparation(true, false);
              return Result<void>::Success();
          });
  }
  ```

  형 판정은 새 공개 API `bool TypeLease::SubobjectIsNativeA(usize index, NativeTypeKey key) const noexcept`로 한다. 소유 타입 기록의 항목별 형 기록(`Record::subobjectTypes` — `TypeRegistryInternal.h:91`)의 native 사슬을 본다. instancing 모드에서는 문맥의 `subobjectTypes_`가 비어 있으므로(`DeclaredSubobjects.cpp:168–170`) 문맥 칸이 아니라 소유 lease를 쓴다. 그래서 두 모드가 같은 판정을 쓴다. index가 범위 밖이면 false다.
- subobject 기본값 레코드(10.6절): 키 (소유 TypeId, SubobjectGuid)마다 표 항목 형의 임시 인스턴스로 만든다. 그래서 교체 형의 기본값(생성자 + hook 사슬)이 된다.
- 레코드 지문(SC7): 지문(`ClassDefaults.cpp:353` `ContentHash`)은 지금 쓰인다. `WorldTypeFingerprints`(`WorldBody.cpp:395–416`)가 모아 본문 쿠킹 유도 키(`WorldBodyCookKey.cpp:85–90`)와 `PrefabRevision.cpp:341·383`에 넣는다. 유도 키 입력은 형마다 `schemaVersion`, 클래스 레코드 digest, subobject 레코드 digest다. subobject 레코드는 표 항목 형의 임시 인스턴스를 `RecordBuilder(schema.id, …)`로 인코딩하므로 레코드 header에 항목 형 TypeId가 있다(`ClassDefaults.cpp` `EncodeDefaults`). 그래서 교체를 더하거나 빼면 digest가 바뀌어 레벨·prefab이 다시 쿠킹되고 prefab revision이 바뀐다. 처음 설계(개정 168·169)는 지문 입력에 TypeId를 따로 더한다고 했으나, 구현 때 header가 이미 담는 것을 확인해 더하지 않는다(개정 172) — 기존 지문·golden은 바뀌지 않는다.
  - 영향: 없다(지문 계산이 그대로다 — golden·TestContent 재쿠킹 불필요). 시험(`SubobjectClass_FingerprintIncludesEntryType`)이 저장 필드를 더하지 않는 교체의 레코드 header 형과 지문·등록 지문 차이를 고정한다.
  - 10.6절의 "지금 쓰는 곳은 없다"·"SHA-256" 서술을 함께 고친다.
- graph 저장·복원(10.4절): 종류 1 노드에는 형 칸이 없고 형은 소유 클래스 표가 정한다. Record의 차이 기준은 교체 형의 subobject 기본값 레코드다. 왕복 결과는 교체 형이고 파생 필드 값도 같다(조건 3).
- 교체를 바꾼 뒤 옛 데이터(Rocks 결정 — 표 형이 이긴다): 선언 subobject 노드는 Record header의 형(저장 형)이 지금 표 형과 다를 수 있다. 처음 설계는 로더가 바뀌지 않는다고 보았으나, Record를 여는 일(`RecordReader::Open`)이 header 형과 기대 형이 같기를 요구해 옛 데이터가 `CorruptData`로 거부됐다. 그래서 graph 로드(`GraphLoad.cpp` `DecodeNode`)에 이 규칙을 더한다(개정 173):
  - 선언 subobject 노드의 header 형이 표 형과 다르면 저장 형을 대상 TypeRegistry에서 클래스로 찾는다. 클래스가 아닌 형(struct·enum·interface — `Acquire`의 `TypeMismatch`)이면 `CorruptData`다(객체 Record header가 클래스 아닌 형을 담을 수 없다 — 읽은 byte 손상). 저장 형이 소유 필드 선언 형 `T`의 파생인지는 보지 않는다(개정 174). 필드를 ID로 읽는 규칙은 두 형의 관계와 무관하게 안전하고, 소유 클래스가 필드 선언 형 `T`를 바꾸는 일은 정상적인 스키마 변경이라 손상이 아니다. 객체 노드(종류 0)는 지금처럼 header 형이 노드 형과 같아야 한다.
  - 저장 형이 등록되지 않았으면(교체 형 클래스를 지웠다) `NotFound`다. 단 모르는 노드 타입 건너뛰기(`skipUnknownNodeTypes` — LevelPackage 2.5절 LP9)를 켠 로드는 그 노드를 건너뛸 수 없으므로(소유자가 만든다) Record를 적용하지 않고 지금 표 형의 subobject 기본값으로 둔 채 진단 `SubobjectRecordSkipped`(objectType = 표 형, valueType = 저장 형)를 낸다(개정 174). 저장 형 스키마가 없으면 버전을 판정할 수 없으므로 필드를 ID로 읽지 않는다.
  - Record 열기·버전 판정·migrate는 저장 형 기준이다(그 형이 쓴 Record이기 때문이다 — 더 높은 버전 정책·migrate override·자기 migrate 순서도 같다). 그 뒤 필드를 ID로 표 형에 읽는다.
  - 진단 `SubobjectTypeChanged`(objectType = 표 형, valueType = 저장 형)를 노드마다 한 번 낸다. UE가 교체를 뺀 경우 남기는 "Object changed type on load" Log(16.40.1)의 자리다. 로드는 실패하지 않는다.
  - 교체를 더한 경우(base 형으로 저장한 Record를 교체 형에 적용)는 표 형이 저장 형의 필드를 모두 가지므로 그대로 열린다. 교체를 빼거나 다른 형으로 바꾼 경우, Record에 표 형에 없는 필드가 있으면 클래스에서 필드를 지운 경우와 같은 규칙을 따른다(UnknownField — 기본 정책 `SkipAndReport`, `FieldCodecPolicy.h:94`). 모르는 필드 정책이 `Reject`인 엄격 로드는 그런 옛 저장본에서 실패한다(개정 174). 차이 저장 Record에 없는 필드는 지금 표 형의 subobject 기본값(생성자 + hook 사슬)이다. 하위호환을 따로 다루지 않는다.
  - 에디터 데이터 없는 빌드에서 컴파일에서 빠진 EditorOnly 필드 판정(`IsEditorOnlyFieldId`)은 표 형과 저장 형 두 스키마를 본다(개정 174). 저장 형에만 있던 EditorOnly 필드도 모르는 필드가 아니다.
  - 진단을 받는 패키지 로드 hook(`PackageLoad.cpp` `PackageLoadHooks::Report`)은 이 진단을 세거나 로그로 남기지 않는다. 큰 레벨에서 교체가 바뀌어도 노드마다 로그가 쌓이지 않는다.
- prefab override(개정 174): `typeVersions`는 타입마다 행 하나라 노드마다 기록 형을 모른다(13.6절 P4-D4). 그래서 교체가 바뀌면 원형 선언 subobject 노드의 지금 표 형에 행이 없어 그 노드의 항목이 모두 검토(`PrefabOverrideNeedsReview`)가 됐다. 표 형이 이긴다는 graph 규칙에 맞게 다음을 더한다.
  - 원형 선언 subobject 노드의 지금 표 형에 행이 없으면 등록된 행 형 가운데 소유 필드 선언 형 `T`의 파생인 것(표 형이 아닌 것)이 그 노드의 행 후보다. 후보가 하나면 그 행이 그 노드의 행이다. 둘 이상이거나 없으면 지금처럼 검토다(어느 형으로 기록했는지 가를 수 없다).
  - 옮김(migrate — 16.36절 M1)은 그 주소를 그 행의 형에 묶어 그 형의 migrate로 올린다. 적용은 그 행 버전이 그 형의 지금 버전과 같으면 항목을 지금 객체에 필드 ID로 적용한다. 지금 표 형에 없는 경로(교체 형에만 있던 필드)는 경로 해석이 고아로 본다. 잘못 적용되지 않는다.
  - 표 형에 행이 있으면 지금처럼 그 행이 정한다. 같은 표 형의 다른 노드가 있으면 그 행 버전으로 판정한다(타입별 행의 한계 — 형식은 바꾸지 않는다).
  - 추가 선언 subobject 노드(13.6.3절)는 Record가 통째로 형에 묶인다(`ApplyPartialRecord`는 header 형·버전이 객체 형과 같기를 요구한다). Record header 형이 지금 표 형과 다르면 버전이 다른 경우처럼 검토 노드다(소유 추가 Object도 — 13.6.3절). 옮김은 그 Record를 올리지 않는다. 전에는 적용이 그 spawn 전체를 `PrefabOverridePathInvalid`로 거부했다.
- Sparks 재생성 remap: 재생성은 subobject 짝을 SubobjectGuid와 **같은 형**으로 찾고(`ScriptReloadRegenerate.cpp:355–369`, c5-D4), 짝이 없으면 값을 버리고 Error를 남긴다(c6a-D6). C++ 소유자의 교체는 Sparks revision 사이에 바뀌지 않으므로 교체한 C++ 소유자를 상속한 Sparks 클래스는 짝을 찾는다(형·파생 필드 값 유지). 교체가 revision 사이에 바뀌는 경우(Sparks L2의 `let` 형 교체)는 graph 로드 규칙(base 필드는 이어 옴)과 달리 값이 버려진다 — 그 규칙을 바꾸는 일은 Sparks L2 몫이다.
- prefab: 원형 노드 형(`PrefabArchetype::NodeType`)·override migrate·쿠킹 평탄화는 모두 실제 객체 형이나 표 형을 읽는다. 그래서 교체 형으로 맞는다. 클래스의 교체가 바뀌면 원형의 타입 판(유도 키)이 바뀌어 재쿠킹된다. subobject 레코드 header가 항목 형 TypeId를 담아 지문이 바뀌기 때문이다(SC7 — 위).
- World: Component 장부·Tick 등록(PrimaryTick)·`CheckComponentRules`·파괴 시 Subobject 필드 비우기는 형을 보지 않거나 실제 객체 형을 본다(조건 4).
- 손 함수표 타입(Sparks 클래스): 스키마를 손으로 만드는 등록도 같은 등록 검사를 받는다. Sparks 문법(`let` component 형 교체)은 Sparks L2 몫이다.

#### 16.40.6 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| PF1f1 | MetaCompiler: `SubobjectClass` 묶음 지정자(두 앞단·덤프), 철자 해석, 검사, 펼친 표 형 교체, 모듈 안 등록 순서에 교체 형, 생성 `static_assert`. ObjectRuntime: 상속 비교 완화 함수(항목 형 찾기 먼저 — `NotFound`), `InheritsSubobjects`는 정확히 같음으로 유지 | meta 양성(같은 모듈 — 교체 형을 소유 클래스 **뒤에** 선언한 경우 포함, 다른 모듈 base, 세 모듈 사슬 A→B 교체→C 재교체(descriptor 경유), 두 층 단조 교체, Root 항목 교체, 하위 모듈 직접 import에 없는 교체 형을 descriptor로 찾기, descriptor 왕복)·음성(없는 키·자기 항목·파생 아님·같은 형·추상·EditorOnly·철자 해석 실패·키 중복(일반 오류)·두 층 비단조), shadow 앞단 일치, 등록 `TypeMismatch`(파생 아닌 형을 손 스키마로)·`NotFound`(등록 안 된 교체 형을 손 스키마로)·재등록 배치 다름 |
| PF1f2 | `TypeLease::SubobjectIsNativeA`·`With<U>`, 레코드 지문이 항목 형을 담음을 시험으로 고정(개정 172 — 계산 변경 없음), 10.6절 서술 고침, 시험 fixture(파생 Component·교체 Actor — World `SubobjectFixture.h`) | spawn이 교체 형으로 만듦, base `With`와 파생 `With<U>` 순서, `With<U>`를 기록 모드·instancing 모드 각각, 교체 안 한 클래스에서 `With<U>` `InvalidArgument`, 기록 모드 레코드(파생 필드 기본값·차이 저장에서 생략), 저장 필드가 새로 없는 교체를 더하거나 빼면 쿠킹 유도 키·PrefabRevision이 바뀜, 레벨 graph 저장·로드 왕복(형·파생 필드 값), 교체 추가 전 데이터 열기·교체를 뺀 뒤 데이터 열기(`SubobjectTypeChanged`·UnknownField 진단)·저장 형 미등록 `NotFound`(건너뛰기 로드는 `SubobjectRecordSkipped`)·클래스 아닌 저장 형 `CorruptData`·필드 `T`의 파생 아닌 저장 형도 ID로 읽음·저장 형 옛 버전 migrate(override 먼저, 저장 형 TypeId)·저장 형 더 높은 버전 정책(개정 174), 교체가 바뀐 뒤 prefab override(대신 행 적용·옮김·검토, 추가 선언 subobject Record 검토 — 개정 174), prefab spawn·Apply 왕복, Root 항목 교체의 Spawn Transform·부착 실행 상태, Tick 등록·파괴 시 필드 비우기, 교체한 C++ 소유자를 상속한 Sparks 클래스 재생성(형·파생 필드 값 유지 — `WorldActorRegeneration.cpp:197` 경로 포함) |

스펙 push 때와 PF1f2 뒤에 Components 세션에 알린다(CM16b3).

#### 16.40.7 설계 리뷰 반영(개정 169)

- 필수 1: 모듈 안 등록 순서에 교체 형을 더한다(16.40.3). 교체 형을 소유 클래스 뒤에 선언한 같은 모듈 시험을 넣는다.
- 필수 2: subobject 레코드 지문은 쿠킹 유도 키·PrefabRevision이 이미 쓴다. 교체가 그 지문을 바꿔야 재쿠킹된다(SC7). 구현 때 레코드 header가 항목 형 TypeId를 이미 담는 것을 확인해 계산은 그대로 두고 시험으로 고정했다(개정 172).
- 권장: Sparks 재생성 remap 동작 명시와 시험, `With<U>` 판정 API(`TypeLease::SubobjectIsNativeA`), 등록 오류 순서(`NotFound` 먼저)와 `InheritsSubobjects` 유지, UE 로드 서술을 근거 줄로 고치고 Rocks 규칙은 Rocks 결정으로 적음.
- 사소: 묶음 지정자 처리 새로 넣음·키 중복은 일반 오류·`_` 키 한계, 앞단 덤프, UE 차이 둘(추상·같은 형), prefab override 고아, 시험 넷 더함.

#### 16.40.8 PF1f1 구현 리뷰 반영(개정 173)

- 권장 1(먼저 있던 meta 시험 둘 — bac8bde08의 `Meta.PrivateOnlyModuleRegistersImportedModules`·`Meta.VerifySourcesCompilesTheModuleGeneratedSource`)은 PF1f와 무관하므로 따로 고친다.
- 권장 2(clang 실행 한 번 더)는 그대로 둔다. 빌드 기본 앞단은 header이고 clang 앞단은 shadow·검증 때만 돈다.
- 사소: header 앞단 철자 규칙(개정 171)에 더해 clang 앞단도 별칭을 거부한다(16.40.3). 자기 항목 생략 부착은 실효 Root 형으로 정한다(개정 171). 시험을 더했다 — 런타임 두 층 손 스키마(`DefaultSubobject_RegistrationReplacementIsMonotonic` — 이어받기는 받고 필드 T로 되돌리면 `TypeMismatch`), meta 음성(교체하는 클래스 자신·리플렉션 struct·enum·C++ 별칭, 키 중복 RMC2000).
- "Upper가 Middle만 import" 경우는 생기지 않는다. 빌드는 import 범위를 링크 닫힘(직접·간접 의존 전부)으로 넘긴다(`MetadataRunner.cs:170–198` `LinkClosure.Of`). 그래서 생성 코드가 항목 선언 클래스를 `schema.Find(entry.Owner)`로 찾는 일은 늘 성공한다. 시험 harness도 include 경로를 전이하지 않아(Middle 헤더가 Lower 헤더를 include) 그 경우를 만들 수 없다.

#### 16.40.9 PF1f2 구현 리뷰 반영(개정 174)

필수는 없었다. 로더 예외의 안전성(버전·migrate를 저장 형으로, 필드를 표 형에 ID로)과, graph 로드 밖 경로(`GraphApply`·`PartialRecord`·참조 걷기·prefab 본문)에는 같은 예외가 필요 없다는 점이 확인됐다.

- 권장 1(prefab override): 교체가 바뀌면 원형 선언 subobject 노드의 항목이 모두 검토로 가서 "표 형이 이긴다" 규칙과 어긋났다. 행 후보 규칙(16.40.5 prefab override)으로 옮김·적용을 잇는다. 추가 선언 subobject Record의 header 형이 바뀐 경우는 spawn 거부 대신 검토 노드로 바꾼다.
- 권장 2(`skipUnknownNodeTypes`에서 미등록 저장 형): 레벨 전체를 실패시키지 않는다. Record를 적용하지 않고 `SubobjectRecordSkipped`를 낸다. 옵션이 없으면 지금처럼 `NotFound`다.
- 권장 3("필드 T의 파생 아님" `CorruptData`): 조건을 없앤다. `CorruptData`는 읽은 byte 손상에만 쓴다. 클래스 아닌 형만 손상으로 남긴다.
- 권장 4(시험): 저장 형 Record가 옛 버전이고 저장 형이 migrate를 등록한 경우(migrate가 저장 형 TypeId로 불림, 로드 옵션 override가 먼저, 필드가 표 형에 읽힘)와 저장 형 버전이 더 높은 경우(기본 `Unsupported`, `LoadNewerSkippingUnknown`이면 `NewerVersion` 진단)를 더한다.
- 사소: `Reject` 정책 서술·EditorOnly 두 스키마 판정·패키지 로드 hook의 진단 처리(16.40.5), ObjectFoundations 5.7절의 낡은 `InvalidArgument` 서술, 16.40.5 prefab 항목의 옛 근거(SC7로), 별칭 거부가 header 앞단과 같은 다듬기 함수(`HeaderFrontEnd.NormalizeSpelling`)를 씀.
