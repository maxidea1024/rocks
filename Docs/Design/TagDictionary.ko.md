# 계층 태그 사전(TagDictionary)

기준일: 2026-12-24 · 개정 9 · 상태: TD1–TD3 구현(11절), TD4 설계

게임 규칙용 계층 태그다(UE GameplayTags 대응). `Character.Enemy.Boss`가 `Character.Enemy`와 `Character`의 하위 태그인지 조회하고, 태그 집합으로 상태·분류를 판정한다. [엔진 구현 계획](EngineImplementationPlan.ko.md) 20.1절(`TagId`·`TagSet`·`TagQuery`, 표시 이름과 안정 TagGuid 분리)과 [엔진 런타임](EngineRuntime/31-Tags.ko.md) 31장("계층 사전은 따로")이 남긴 항목이고, Sparks `Tag`·`TagSet`([SparksLanguage](SparksLanguage/03-Grammar/03.05-ValidatedLiterals.ko.md) 3.5절 — ScriptRuntime 17장 EI5a)의 엔진 쪽이다.

UE 근거(UE 5.8.4 release, commit f45729c0b6f0, 경로 약어 `GT/` = `Engine/Source/Runtime/GameplayTags/`):
- `GT/Classes/GameplayTagContainer.h` — `FGameplayTag`(`FName TagName` 하나, 223행), `MatchesTag`(부모 포함 일치, 91행)·`MatchesTagExact`(100행), `FGameplayTagContainer`(`GameplayTags`·캐시 `ParentTags` 620·624행, `HasTag`·`HasTagExact`·`HasAny`·`HasAll` 299–379행), `FGameplayTagQuery`(737행), `RequestGameplayTag(name, ErrorIfNotFound)`(57행).
- `GT/Classes/GameplayTagsManager.h` — 노드 표 `GameplayTagNodeMap`, `FGameplayTagNode::NetIndex`(301행), native 태그 등록 `AddNativeGameplayTag`·`DoneAddingNativeTags`(403–412행), 트리 구성 `ConstructGameplayTagTree`(543행), redirect 조회(503행).
- `GT/Classes/GameplayTagsSettings.h` — 설정 원천: `GameplayTagList`(ini 목록)·`GameplayTagRedirects`·`ImportTagsFromConfig`(Config/Tags 폴더)·`GameplayTagTableList`(데이터 테이블)·`InvalidTagCharacters`·`FastReplication`(색인 복제)·restricted 태그.
- `GT/Public/NativeGameplayTags.h` — C++ 선언 태그 `UE_DEFINE_GAMEPLAY_TAG`·`FNativeGameplayTag`(58행).

## 1. 범위

- **넣는 것:** 사전(원천 읽기·계층 구성·조회·redirect), 실행 값(`TagId`·`TagIdSet`), 저장 값(리플렉션 struct `Tag`·`TagSet`)과 변환, C++ 선언 태그, Engine 소유, 질의(`TagQuery` — TD3).
- **넣지 않는 것(TD4·다른 단계):** 편집기 태그 고르기·사전 편집 UI, restricted 태그·분류 다시 묶기, 데이터 테이블 원천, 네트워크 색인 복제(Networking 단계 — 이 문서는 색인이 결정적이라는 것만 보장한다), 컴파일러용 사전 내보내기(ScriptRuntime EI5h), Actor·Component 게임플레이 태그 필드(컴포넌트 단계 — CR5).

## 2. 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| TD1 | 모듈 `Tags`: 원천(JSON5 글자·C++ 선언) → 사전 빌드, `TagId`·`TagIdSet`, 조회·부모 판정·redirect | 이름 규칙·계층·id 유도·충돌·redirect·결정적 번호·집합 연산 양성·음성 |
| TD2a | 저장 값 `Tag`·`TagSet`(리플렉션 struct)과 변환(Tags 모듈 안) | 변환·모르는 id·이름 바꿈 뒤 옛 id·스키마 모양·할당 실패 |
| TD2b | Engine 소유(`Engine::Tags()`)·World 빌려주기·설정 폴더 읽기 | 그래프 왕복(World 시험 fixture의 TagSet 필드), Engine 수명·빌드 오류 초기화 실패 |
| TD3 | `TagQuery`(UE `FGameplayTagQuery` 대응 — 식 트리) | 식마다 양성·음성 |
| TD4 | 편집기·도구(고르기·사전 편집·restricted·분류), 사전 내보내기, 네트워크 색인 | 각 단계 |

EI5a(Sparks `Tag`·`TagSet`)는 TD1·TD2 뒤에 한다. 그래프 왕복 시험은 TagSet 필드를 가진 리플렉션 클래스가 있어야 하므로 World가 Tags에 기대는 TD2b에서 World 시험 fixture로 한다. TD3은 SL에 질의 API가 없으므로 EI5a와 무관하다.

## 3. 이름·id(TD1)

- **이름:** 점으로 나눈 마디다(`Character.Enemy.Boss`). 마디는 `[A-Za-z0-9_]`로 1자 이상이고 빈 마디·앞뒤 점은 오류다. 대소문자를 가린다(UE FName은 가리지 않지만 Rocks 이름 규칙 — 다른 표기는 다른 이름이고, 대소문자만 다른 두 이름이 한 사전에 있으면 오류로 막아 혼동을 없앤다). 전체 길이 상한 `MaxTagNameBytes`(256), 깊이 상한 `MaxTagDepth`(16). UE `InvalidTagCharacters`보다 좁은 허용 목록이다 — Sparks 식별자·경로 표기와 겹치지 않게.
- **계층:** 이름의 앞 마디들이 부모다. 선언하지 않은 부모는 사전이 자동으로 만든다(UE `ConstructGameplayTagTree`와 같다 — `A.B.C`만 선언해도 `A.B`·`A`가 있다).
- **안정 id(`Guid`):** 저장 데이터가 태그를 가리키는 값이다(이름을 바꿔도 데이터가 깨지지 않게 — 엔진 구현 계획 20.1절). 원천이 id를 적지 않으면 이름에서 유도한다: BLAKE3(`"rocks.tag\0"` + 이름)의 앞 16 byte(공용 ContentHashing — 자체 구현 금지). 그래서 평소에는 id를 쓸 일이 없고, **이름을 바꿀 때 옛 id를 새 항목에 적는다**(옛 이름의 유도 id를 도구가 적어 준다 — TD4). 자동 부모의 id도 유도 id다.
- **충돌:** 같은 이름을 id를 적어 두 번 선언했는데 id가 다르면 오류, 다른 이름이 같은 id면 오류(원천 위치를 둘 다 알린다 — 적은 id가 자동 부모의 유도 id와 겹치는 경우 포함). 같은 이름의 중복 선언(여러 파일·C++과 파일)은 하나로 합친다(UE도 여러 원천의 같은 태그를 합친다). id를 적지 않은 선언은 의견이 없는 것으로 보아, 같은 이름의 선언 중 하나라도 id를 적었으면 그 id를 쓴다(C++ 선언은 id를 적을 수 없으므로 이름을 바꾼 C++ 태그도 파일 항목 하나로 옛 id를 줄 수 있다).
- **redirect:** `{from, to}` — 옛 이름 조회(`Find`)가 새 이름 태그를 준다(UE `GameplayTagRedirects`). 대상이 없거나 사슬이 돌면 오류다. 옛 이름이 아직 태그(자동 부모 포함)면 오류다(어느 쪽이 맞는지 모호하다). 같은 옛 이름을 같은 대상으로 여러 번 적으면 합치고, 다른 대상이면 오류다. 저장 값은 id라 redirect가 필요 없다 — 이름으로 쓴 곳(설정 글자·이전 빌드 스크립트 리터럴)을 위한 것이다.
- **실행 번호 `TagId`:** `uint32`, 0은 없음이다. 빌드가 이름 순(byte 비교)으로 1부터 준다. 그래서 같은 사전이면 process·기계가 달라도 같은 번호다(네트워크 색인 복제가 쓸 수 있다 — UE `FastReplication`의 전제와 같다). 사전 내용 해시(`ContentHash`)를 사전이 갖는다(복제 때 양쪽 대조 — Networking 단계).

## 4. 사전(TD1)

- **원천:**
  - JSON5 글자(설정 파일 `Config/Tags/*.json5` — 사람이 고치는 파일, JSON5 채택 규칙). 모양:
    ```json5
    {
      tags: [
        { name: "Character.Player", comment: "The local player" },
        { name: "Damage.Fire", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596" }, // 이름을 바꾼 태그 — 옛 id
      ],
      redirects: [ { from: "Damage.Burn", to: "Damage.Fire" } ],
    }
    ```
    모르는 키는 오류다(오타를 조용히 넘기지 않는다). `comment`는 편집용이고 빌드 결과의 EditorOnly 칸에만 남는다.
  - C++ 선언(`ROCKS_DEFINE_TAG(variable, "Input.Mode.Menu")` — `.cpp` 전용, 공유는 헤더의 `ROCKS_DECLARE_TAG(ROCKS_X_API, variable)` — 다른 모듈과 나누려면 export 매크로가 필요하다). 정적 등록 목록에 들어가고, 빌드 뒤 `BindNativeTags(dictionary)`가 번호를 채운다(`variable.Id()`, `UnbindNativeTags()`가 0으로 되돌린다). UE `UE_DEFINE_GAMEPLAY_TAG`·`FNativeGameplayTag`와 같은 역할이다.
- **빌드:** `TagDictionaryBuilder`에 원천을 넣고(`TryAddText(text, origin)`·`TryAddNative(name, origin)`·정적 목록 `TryAddRegisteredNatives()`) `TryBuild(out, report)`가 불변 `TagDictionary`를 만든다. 오류는 원천 위치(`원천:줄:칸`)와 함께 모두 모아 report에 한 줄씩 돌려준다(첫 오류에서 멈추지 않는다 — 고칠 목록, 결과 `InvalidArgument`). `Try*` 실패는 할당 실패뿐이다. `TryBuild`는 builder를 바꾸지 않는다. 빌드한 사전은 읽기만 하므로 스레드 안전하다(잠금 없음).
- **조회 API:**
  - `Find(StringView name) → TagId`(redirect 따름, 없으면 0), `FindById(const Guid&) → TagId`.
  - `Name(TagId)`·`IdOf(TagId) → Guid`·`Parent(TagId)`·`Depth(TagId)`·`IsExplicit(TagId)`(자동 부모면 false)·`Count()`·`Contains(TagId)`·`Hash()`·편집 데이터 빌드의 `Comment(TagId)`.
  - `Matches(TagId tag, TagId parentOrSelf) → bool`(UE `MatchesTag` — tag가 그 태그이거나 하위, 상수 시간: '.'이 마디 글자보다 작아 하위 태그는 이름 순에서 바로 뒤에 붙으므로 node마다 하위 구간 끝을 둔다), `MatchesExact`는 같음 비교다. 0 인자는 false, 범위 밖 번호는 Fatal이다.
  - 진단: `Describe(TagId, StringBuilderBase&)`(없는 번호는 `<unknown tag #n>`).
- **늦은 등록:** 빌드 뒤에 적재된 모듈의 C++ 선언은 사전에 들어가지 않는다. 그 변수의 `Id()`는 0이고 적재 때 오류 로그(태그 이름·모듈)를 남긴다 — 조용히 0을 쓰지 않는다. 실행 중 사전 다시 빌드는 핫 리로드(ScriptRuntime EI6) 때 정한다(알려진 한계).

## 5. 실행 집합 `TagIdSet`(TD1)

- 명시 태그 정렬 배열과, 명시 태그와 그 모든 조상의 정렬 배열(닫힘)을 함께 갖는다(UE `FGameplayTagContainer`의 `ParentTags` 캐시와 같다). 사전 포인터를 쥔다(같은 사전의 번호만 — 다른 사전의 집합끼리 연산은 계약 위반 Fatal).
- `Has(tag)`(부모 포함 — 닫힘에서 이진 탐색, UE `HasTag`), `HasExact(tag)`(명시에서), `HasAny(set)`·`HasAll(set)`(상대의 명시 태그마다 `Has` — 빈 상대면 각각 false·true, UE와 같다), `HasAnyExact`·`HasAllExact`, `TryAdd`(닫힘에 없는 조상만 넣는다, `Result<bool>`)·`Remove`(닫힘은 남은 명시 태그의 조상만 남긴다 — 할당 없음), `Clear`, `Count`·`IsEmpty`·`Tags()`(명시)·`TagsWithParents()`(닫힘).
- 할당: allocator를 받는 컨테이너다. 성장 실패는 `Result`(OutOfMemory)다.
- **태그 소유 interface**(UE `IGameplayTagAssetInterface` — [AI 런타임](AiRuntime/08-StandardNodes.ko.md) 8.19절): `ITagOwner`(`Tags/ITagOwner.h`, `ROCKS_INTERFACE(NativeOnly)`)를 World 객체가 구현한다. `OwnedTags()`는 객체가 쥔 `TagIdSet` 포인터(null = 태그 없음 — 복사하지 않는다), `HasMatchingTag(TagId)`·`HasAllMatchingTags(Span<const TagId>)`·`HasAnyMatchingTags(Span<const TagId>)`는 virtual이고 기본은 그 집합의 `Has`다(빈 목록은 각각 참·거짓). 판정 방식 열거 `TagMatchType`(`Any`·`All` — UE `EGameplayContainerMatchType`)도 둔다. 쓰는 쪽은 `ObjectHandle`을 빌려 `ObjectCast`로 찾는다.

## 6. 저장 값(TD2)

- `Tag`(ROCKS_STRUCT(Atomic), 필드 `id: Guid` 하나 — 빈 Guid는 없음)와 `TagSet`(ROCKS_STRUCT, 필드 `tags: Array<Tag>`)이다(`Tags/Tag.h`, 안정 ID `Tags.rocksids.json`). 리플렉션 struct라 그래프·패키지 저장·복사·편집이 기존 경로 그대로다(Rocks 리플렉션에는 사용자 정의 직렬화가 없다 — 실행 번호를 저장하지 않는 까닭).
- 변환(`Tags/TagValues.h`): `Resolve(const TagDictionary&, const Tag&) → TagId`(모르는 id는 0 — 호출자가 경고), `TryToTagIdSet(dictionary, const TagSet&, TagIdSet& out) → Result<uint32>`(out을 비우고 채운다, 모르는 id는 건너뛰고 수를 돌려준다 — 데이터는 지우지 않는다: UE도 5.5부터 읽기 때 모르는 태그를 지우지 않는다 `ClearInvalidTags` deprecated), 반대 `FromTagId`·`TryFromTagIdSet(set, TagSet& out)`(번호 순).
- 게임 코드는 실행 값(`TagId`·`TagIdSet`)으로 판정하고 저장 값은 적재·저장 경계에서만 바꾼다. 필드에서 바로 판정하는 도우미(`HasTag(dictionary, tagSet, tag)` — 부모 포함)는 id 조회가 원소마다 들어 느리다는 주석과 함께 둔다(편집기·도구용).

## 7. Engine 소유(TD2)

- `Engine`이 사전 하나를 갖는다(`Engine::Tags()` — 이름 pool `Engine::Names()`와 같은 꼴). `Engine::Initialize`가 엔진 Registry 전에 설정 폴더(`EngineConfig::tagDirectories` — 엔진·프로젝트·플러그인 `Config/Tags`, 호스트가 채운다, 파일 시스템은 `EngineConfig::tagFiles` 또는 실제 파일 시스템)의 `*.json5`(이름 순, 하위 폴더 제외, 없는 폴더는 건너뜀 — `TagDictionaryBuilder::TryAddDirectory`)와 등록된 C++ 선언으로 빌드하고 C++ 선언 번호를 채운다. 빌드 오류는 초기화 실패다(오류 목록 로그, `InvalidArgument` — 깨진 사전으로 게임을 돌리지 않는다). Shutdown은 이름 pool 다음에 결합을 풀고 사전을 버린다(`UnbindNativeTags(dictionary)`). C++ 선언 번호는 프로세스에 하나이므로 Engine이 여럿이면 결합한 사전을 모두 기억한다(최대 `MaxBoundTagDictionaries` = 8, 넘으면 Error 뒤 결합하지 않는다). 첫 사전이 번호를 주고, 둘째부터는 같은 이름이 같은 번호인지 확인해 하나라도 다르면 태그마다 Error 뒤 결합하지 않는다(`NativeTagBindReport::bound` 거짓 — `Engine::Initialize` 실패. 같은 원천 폴더면 같다 — 다른 번호를 Engine마다 갖게 하지 않고, 실행 중에 번호를 바꾸지 않는다). 결합한 사전은 모두 같은 번호이므로 처음 사전이 먼저 풀려도 번호를 두고, 마지막 사전이 풀리면 0으로 되돌린다([엔진 런타임](EngineRuntime/06-Engine.ko.md) 6장 끝).
- 바깥 사전(2026-12-16 — RocksStrata 40.12절 SN1b): `EngineConfig::sharedTags`(빌림, Engine보다 오래 살고 C++ 선언 결합을 마친 사전)가 있으면 `Engine::Initialize`가 빌드·결합하지 않고 그것을 `Tags()`·`CreateWorld` 기본으로 쓰며 `Shutdown`이 결합을 풀지 않는다. `tagDirectories`·`tagFiles`와 함께 주거나 결합하지 않은 사전이면 Error 뒤 InvalidArgument다(원천이 둘·번호가 비었다 — 결합 여부는 `IsNativeTagsBound(dictionary)`, 개정 7). 에디터 셸이 편집 World와 Tryout Engine에 같은 사전(같은 번호)을 주려는 것이다(UE `UGameplayTagsManager`가 하나인 것과 같은 결과).
- World: `WorldCreateDesc::tags`(null이면 Engine 사전) → `WorldDesc::tags` → `World::Tags()`(없으면 nullptr — 태그 판정·스크립트 태그 리터럴을 쓸 수 없다)로 빌려준다. World는 Tags 모듈에 기대지 않는다(전방 선언·포인터만). 시험은 직접 만든 사전을 넘긴다(World보다 오래 살아야 한다).
- 스크립트(EI5a)는 ScriptSession이 World의 사전을 runtime에 넘긴다.

## 8. 질의(TD3)

"Team.Red이고 Status.Stunned는 아님" 같은 조건을 데이터로 둔다(UE `FGameplayTagQuery`). StateTree의 태그 condition([StateTree](StateTree/11-StandardNodes.ko.md) 11.10절)이 쓴다.

- **식:** `TagQueryExpressionType` — 태그를 견주는 `AnyTagsMatch`·`AllTagsMatch`·`NoTagsMatch`·`AnyTagsExactMatch`·`AllTagsExactMatch`와, 안쪽 식을 묶는 `AnyExprMatch`·`AllExprMatch`·`NoExprMatch`다. 순서와 값은 UE와 같다(0은 `None`).
- **저장:** struct 안에 자신을 담을 수 없으므로 식 트리를 앞 순서로 편다(TDD9). `TagQuery`는 `Array<TagQueryExpression> expressions`와 `Array<Tag> tags`다. `TagQueryExpression`은 `type`과 `count`다 — `count`는 Expr 식이면 바로 안쪽 식의 수, Tags 식이면 태그의 수다. 태그는 Tags 식이 나오는 순서로 이어진다.
- **모양 검사:** `IsWellFormed(query)`는 식의 종류를 알고, 수가 식·태그와 꼭 맞고, 깊이가 `MaxTagQueryDepth`(32) 이하인지다. 빈 질의는 맞는 모양이다.
- **판정:** `MatchesQuery(query, TagIdSet)`과 저장 값에 바로 쓰는 `MatchesQuery(dictionary, query, TagSet)`이다. 빈 질의는 거짓이다. 태그가 빈 Tags 식과 식이 빈 Expr 식은 Any 거짓, All·No 참이다. 사전에 없는 태그는 아무도 갖지 않은 것이다. 깨진 질의는 Error 뒤 거짓이다.
- **만들기:** `TagQueryBuilder(query).Begin(type).Add(tag).End().Finish()`와, 식 하나짜리 `TryMakeTagQuery(type, tags, query)`다. 첫 오류를 기억하고 `Finish`가 돌려준다. 오류면 질의는 비어 있다.
- **저장 값 판정:** `HasTagExact`·`HasAnyTag`·`HasAllTags`(`Tags/TagValues.h`)를 `HasTag` 옆에 둔다. `TagIdSet`의 같은 뜻 함수와 결과가 같다. 단 `other`에 사전에 없는 태그가 있으면 `HasAllTags`는 거짓이다.

### 8.1 태그 조건

"이 태그는 모두 있고, 이 태그는 하나도 없고, 이 질의에 맞는다"를 한 값으로 둔다(UE `FGameplayTagRequirements`). 능력 체계의 효과가 원본과 대상의 태그를 볼 때 쓴다([능력 체계](Abilities/03-EffectAsset.ko.md) 3.1절).

- **저장:** `TagRequirements{TagSet required, TagSet ignored, TagQuery query}`다. 하위 태그를 가져도 맞는다. 셋 다 비면 늘 맞는다. 빈 질의만 따로 판정하면 거짓이지만, 조건 안에서 빈 질의는 "질의가 없다"는 뜻이다.
- **실행:** `ResolvedTagRequirements`가 `required`와 `ignored`를 사전의 번호로 풀어 둔다. 질의는 저장 값으로 두고 견줄 때 태그를 찾는다. `Read(source)`는 사전에 없는 태그의 수를 돌려준다. 그 수가 0이 아니면 부르는 쪽이 알리거나 쓰지 않는다. 모양이 깨진 질의는 `InvalidArgument`다. `Matches(tags)`는 할당하지 않는다.

## 9. 결정

| 번호 | 결정 | 근거 |
|---|---|---|
| TDD1 | 새 Engine 모듈 `Tags`(Core 아님) | 엔진 기능 모듈은 Engine(Core는 가볍게). InputActions·World·ScriptRuntime이 쓴다 |
| TDD2 | 저장은 안정 Guid, 실행은 조밀 `TagId` | 엔진 구현 계획 20.1절(이름과 안정 id 분리). 리플렉션에 사용자 정의 직렬화가 없다 |
| TDD3 | id 생략 시 이름에서 BLAKE3 유도, 이름 바꿀 때만 옛 id를 적는다 | 평소 작성 부담 없이 이름 변경 안전. UE는 이름 저장 + redirect |
| TDD4 | 대소문자 구분, 대소문자만 다른 두 이름은 오류 | Rocks 이름 규칙(Sparks 식별자)과 혼동 방지 |
| TDD5 | `TagId`는 이름 순 1부터 — 같은 사전이면 같은 번호 | 결정성·네트워크 색인(UE FastReplication 전제) |
| TDD6 | 빌드 뒤 사전은 불변·잠금 없는 읽기, 늦은 C++ 선언은 오류 로그와 0 | 단순·스레드 안전. 실행 중 재빌드는 EI6 |
| TDD7 | 모르는 저장 id는 읽기 때 지우지 않는다 | UE 5.5+ 같은 방침(원천 적재 순서) |
| TDD8 | 원천 오류는 모두 모아 위치와 함께, Engine 초기화 실패 | 조용한 대체 금지 |
| TDD9 | 질의는 식을 앞 순서로 편 배열이다. 손으로 고치지 않고 builder로 만든다 | 리플렉션 struct는 자신을 담지 못한다. UE도 token 배열로 펴서 저장한다(`QueryTokenStream`) |

## 10. 개정 기록

- 개정 1(2026-12-11): 첫 설계(TD1–TD4, UE 5.8 GameplayTags 대조).
- 개정 5(2026-12-12): 7절 여러 Engine의 사전 결합(결합 목록·번호 일치 확인·남은 사전으로 다시 결합).
- 개정 6(2026-12-14): 5절 태그 소유 interface `ITagOwner`·`TagMatchType`(AI 런타임 AI4c1).
- 개정 8(2026-12-22): TD3 질의 설계와 구현(8절, TDD9, 11.4절), 저장 값 판정 `HasTagExact`·`HasAnyTag`·`HasAllTags`.
- 개정 9(2026-12-24): 태그 조건 `TagRequirements`·`ResolvedTagRequirements`(8.1절, 11.5절. 능력 체계 AB2a).
- 개정 7(2026-12-16): 7절 바깥 사전 `EngineConfig::sharedTags`(RocksStrata 40.12절 SN1b)와 결합 여부 조회 `IsNativeTagsBound(dictionary)`.
- 개정 4(2026-12-11): TD2b 구현(11.3절) — 폴더 읽기 `TryAddDirectory`, `UnbindNativeTags(dictionary)`, Engine·World 연결.
- 개정 3(2026-12-11): TD2를 TD2a(저장 값·변환)·TD2b(Engine·World)로 나누고 TD2a 구현(11.2절).
- 개정 2(2026-12-11): TD1 구현(11절). 같은 이름 선언의 id 합치기 규칙(적은 id 우선), redirect 옛 이름이 태그면 오류, API 이름(`Try*`·`BindNativeTags`·`ROCKS_DECLARE_TAG(api, variable)`)을 확정했다.

## 11. 구현 기록

### 11.1 TD1(엔진 `Tags` 모듈)

- 모듈 `Engine/Source/Runtime/Tags`(Public Core, Private ContentHashing, unity on). 파일: `TagId.h`(번호·상한·`IsValidTagName`·`DeriveTagGuid`), `TagDictionary.h`, `TagDictionaryBuilder.h`, `TagIdSet.h`, `NativeTag.h`(매크로·결합), 구현 `TagNameRules.cpp`·`TagDictionary.cpp`·`TagDictionaryBuilder.cpp`·`TagIdSet.cpp`·`NativeTag.cpp`.
- 저장: node 배열(이름 순, 부모·깊이·하위 구간 끝·명시 여부·안정 id), 안정 id 순 색인, redirect 배열(옛 이름 순, 사슬을 푼 최종 대상), 이름·comment 글자 한 덩어리. 조회는 이진 탐색이다.
- 내용 해시: `"rocks.tagdictionary.1\0"` 뒤에 node 수, node마다 이름(길이 앞붙임)·id·명시 여부, redirect 수, redirect마다 옛 이름·대상 번호를 ContentHasher에 넣는다.
- C++ 선언 목록: process 전역 이중 연결 목록(함수 안 정적 객체 + mutex). 결합 상태에서 새로 등록되면 오류 로그(0 유지), 결합 때 사전에 없으면 오류 로그와 그 수를 돌려준다.
- 시험(`Tags/Tests`, 13개): `Tags_NameRules`(허용 글자·빈 마디·길이 256/257·깊이 16/17), `Tags_DerivedGuidGolden`(유도 id golden 둘), `Tags_BuildHierarchyAndNumbering`(번호 순·자동 부모·Matches 양성·음성 — `CharacterX`·`Character0` 접두 함정, comment, Describe), `Tags_ExplicitIdsMergeAcrossSources`(36·32자 id, id 없는 선언·C++ 선언 합치기, 빈 원천), `Tags_SourceErrorsAreCollected`(오류 14개 한 번에·위치, JSON 문법·모양 오류, C++ 이름 오류), `Tags_ConflictsFailTheBuild`(id 충돌 둘·자동 부모 유도 id 충돌·대소문자), `Tags_Redirects`(사슬·합치기·대상 없음·순환·옛 이름이 태그·다른 대상), `Tags_DeterministicAcrossSourceOrder`(원천 순서와 무관한 번호·id·해시, 내용이 바뀌면 해시가 바뀜), `Tags_BuildAllocationFailures`(할당 실패 위치마다 OutOfMemory·out 불변), `Tags_SetAddHasRemove`·`Tags_SetAnyAll`·`Tags_SetAllocationFailureLeavesSetUnchanged`(집합), `Tags_NativeTagsBind`(등록·결합·늦은 등록·없는 선언 수·해제).

### 11.2 TD2a(저장 값)

- `Tags/Tag.h`(`Tag` Atomic·`TagSet`, 필드 Category `Tag`·`Tags` — 엔진 모듈 노출 필드 규칙 RMC3403), `Tags/TagValues.h`·`TagValues.cpp`(변환 다섯). Build: Public에 ObjectRuntime을 더했다.
- 시험(`TagValuesTests.cpp`, 4개): `Tags_ValuesResolveAndConvert`(모르는 id·빈 값 수, 중복 합침, 저장 값 보존, HasTag, 번호 순 쓰기), `Tags_ValuesSurviveRenameWithOldId`(옛 이름의 유도 id를 새 항목에 적으면 저장 값이 새 이름 태그로 풀린다), `Tags_ValuesAllocationFailure`, `Tags_ReflectionSchemaShape`(필드 하나씩·Atomic·모듈 등록).

### 11.3 TD2b(Engine·World)

- Tags: `TryAddDirectory(files, directory, filesAdded)`(`TagSourceFiles.cpp` — `MaxTagSourceFileBytes` 16 MiB, 공용 `ReadWholeFile`, 경로는 `directory/name`, 확인·열거·읽기 실패는 원천 오류).
- Engine: `EngineConfig::tagDirectories`·`tagFiles`, `WorldCreateDesc::tags`, `Engine::Tags()`, 멤버 `tags_`(ObjectRegistry 단계 맨 앞에 빌드 — 단계를 새로 두지 않았다), 초기화 실패 정리와 Shutdown 둘 다 결합 해제. Build: Public에 Tags.
- World: `WorldDesc::tags`·`World::Tags()`·`tags_`.
- 시험: `Tags_DirectorySourcesInNameOrder`(`*.json5`만·대소문자 다른 확장자 제외·하위 폴더 제외·끝 '/' 경로·이름 순 comment), `Tags_DirectoryMissingAndBrokenSources`(없는 폴더 0개 성공, 파일 경로가 오류 위치), `WorldTagDictionary_BorrowedDictionary`, `WorldTagDictionary_TagFieldsSaveRoundTrip`(fixture `world_fixture::TaggedActor`의 `Tag team`·`TagSet traits` — Level 그래프 저장·로드 뒤 같은 번호, 모르는 id 보존), `Engine_TagDictionaryFromFoldersLentToWorlds`(없는 폴더 건너뜀, CreateWorld 기본·지정 사전), `Engine_TagDictionaryErrorsFailInitialize`(원천 오류 → InvalidArgument, 고치면 다시 초기화). `Tags_NativeTagsBind`는 다른 사전으로 푸는 것이 아무것도 하지 않음을 더 본다.

### 11.4 TD3(질의)

- `Tags/TagQueryExpressionType.h`·`TagQueryExpression.h`(Atomic)·`TagQuery.h`·`TagQueryBuilder.h`, 구현 `TagQuery.cpp`·`TagQueryBuilder.cpp`, 식 종류 판정 `TagQueryRules.h`(비공개).
- 시험(`TagQueryTests.cpp`, 10개 `TagQuery_*`): 식마다 양성·음성, 겹친 식, 빈 질의와 빈 식, 모르는 태그, 두 판정(`TagIdSet`·`TagSet`)의 일치, 저장 값 판정, builder의 잘못 쓴 순서와 깊이 상한, 깨진 모양, 할당 실패, 스키마 모양.

### 11.5 태그 조건

- `Tags/TagRequirements.h`(저장), `Tags/ResolvedTagRequirements.h`(실행), 구현 `ResolvedTagRequirements.cpp`.
- 시험(`TagRequirementsTests.cpp`, `TagRequirements_*`): 빈 조건, 셋을 따로와 함께, 하위 태그, 모르는 태그의 수, 깨진 질의, 다시 읽기, 할당 실패.
