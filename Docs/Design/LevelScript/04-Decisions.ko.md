# 레벨 스크립트 — 결정 항목

[목차](README.ko.md)

## 5. 결정 항목

2026-11-20 사용자 확정: 모든 항목을 권장안으로 정한다. 표마다 굵은 줄이 확정안이다. 부수 효과는 그 선택지를 고르면 다른 설계·문서·작업이 어떻게 달라지는지를 적었다.

**LD1. Blueprint를 어떻게 할까**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 제외 유지 + LevelScript 추가 — 확정** | 실행 체계(언어·VM·디버거·핫 리로드·복제·AOT)가 하나로 유지된다. 비프로그래머가 들어올 수 있느냐는 Sparks 품질(언어 서버·진단·템플릿·4.8절 편집기 진입)에 달린다. UE 사용자는 노드 대신 코드로 옮겨 가는 비용을 치른다. EIP 20.4·23절에 Level Blueprint 대응을 기록한다 |
| (나) BP를 먼저 지원하고 나중에 제거 | 그래프 편집기·컴파일러·VM·디버거·핫 리로드·복제·쿡·AOT를 BP용으로 한 벌 더 만든다. 엔진 API 바인딩과 리플렉션 메타데이터가 두 언어를 섬겨야 한다. BP로 만든 사용자 에셋은 제거할 때 Sparks로 옮겨야 한다. UI 툴킷·에디터가 먼저 있어야 해서 Sparks L0보다 늦게 나오므로 임시 수단 역할도 못 한다. EIP·RCM·UT·PF의 "BP 제외" 문장 수십 곳을 고쳐야 한다 |

확정 이유: UE 자신이 BP에서 Verse로 옮겨 가는 중이고, 넣었다 빼는 비용이 처음부터 안 넣는 비용보다 크다.

**LD2. 노드 기반 시각 편집이 필요해지면**

| 선택지 | 부수 효과 |
|---|---|
| **(가) Sparks 시각 편집기를 보류 선택지로만 기록 — 확정** | 지금 할 일은 없다. Sparks L1–L2와 UI 툴킷 Designer 뒤에 필요한지 판단한다. 만들게 되면 그래프를 Sparks 코드로 내보내고 실행은 Sparks가 맡으므로 런타임은 하나로 유지된다. 나중에 접어도 생성된 코드가 남는다 |
| (나) 지금 스펙 착수 | 언어가 확정되기 전에 그래프와 코드의 왕복 규칙이 문법을 묶는다. 계획 순서에 없는 작업이다 |
| (다) 영구 제외 | 비프로그래머용 다른 경로가 영원히 없다. 판단 근거(실사용 경험)가 생기기 전에 문을 닫는다 |

**LD3. 레벨 스크립트를 무엇으로 띄울까**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 레벨마다 숨은 Actor 하나 — 확정** | tick·`@net`·RPC·`let` component·hook·저장·핫 리로드 R3를 Actor 경로 그대로 쓴다. 배치 불가는 UT 7.3절 (e) CLASS 지정자 `NotPlaceable`을 재사용하고(UD15 중 이 지정자만 이 결정으로 확정), Outliner 숨김은 새 지정자 없이 편집기 규칙으로 둔다(4.1절). 레벨마다 Actor가 하나 늘지만 무시할 수준이다 |
| (나) Level이 소유하는 Actor 아닌 Object(WorldService식) | tick 등록·복제·저장·hook 호스트를 새로 만들어야 한다. Transform이 없는 점은 깔끔하지만 component를 붙일 수 없어 로직을 나눌 방법이 줄어든다 |
| (다) 새 타입 없이 관례만(빈 Actor + ScriptableComponent, Unity식) | 엔진·언어 변경이 없다. 대신 레벨 로직이 어디 있는지 정해진 곳이 없고, 여러 개로 흩어지며, 다른 Actor보다 늦게 활성화된다는 순서 보장도 없다 |

**LD4. Level과 어떻게 이어 저장할까**

| 선택지 | 부수 효과 |
|---|---|
| **(가) `actors`에 일반 Actor로 저장하고 `Level.levelScript`가 가리킴 — 확정** | `@edit` 값·참조·override·undo가 Actor Record 경로를 그대로 쓴다. ER 4.6절 Level 필드 표에 `levelScript`(ReadOnly PROPERTY, World API `SetLevelScript`로만 설정)를 더하고 레벨 저장 검증에 "`actors` 원소인지, 하나뿐인지"를 넣는다(UE `Level.h:488-490`과 같은 모양) |
| (나) Level에 클래스 참조와 값 표만 두고 로드 때 생성 | 값을 저장하는 형식·override·undo 경로를 따로 만들어야 한다. Actor Record와 두 갈래가 된다 |
| (다) 레벨 에셋 안에 스크립트 소스를 내장(UE LevelScriptBlueprint식) | "파일 경로 = import 경로" 규칙과 패키지 경계가 깨진다. 언어 서버가 다루기 어렵고 VCS diff가 레벨 바이너리에 섞인다. 쿡에서 소스를 빼는 처리도 필요하다 |

**LD5. 레벨당 몇 개까지**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 0 또는 1 — 확정** | 찾기 쉽고 순서가 결정적이다. 로직이 커지면 LevelScript의 `let` ScriptableComponent로 나눈다. 저장과 cooked 로드 모두 검증한다(SL SD7, 4.2절). UE는 감지·오류 로그·편집기 복구뿐이고 저장을 막지 않으므로(2.2절) Rocks가 더 엄격하다. 실행 중 spawn으로 둘째가 생기지 않게 World가 LevelScript 파생 클래스의 spawn을 거부한다 |
| (나) 여러 개 목록 | 스크립트끼리의 시작 순서와 서로 참조하는 규칙을 따로 정해야 한다. 협업 때 파일이 나뉘는 장점은 (가)의 component 분할로도 얻는다 |

**LD6. 무엇을 참조할 수 있나**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 같은 Level의 배치 Actor와 그 component만, 다른 Level은 저장 거부 — 확정** | UE 편집기 규칙(같은 레벨 Actor만 — `BlueprintEditor.cpp:4081-4092`)과 같다. 레벨 사이 연락은 World 이벤트(LD10)로 한다. 저장 검증에 "대상 Level 확인"(`CrossLevelReference`)이 들어간다. WP 셀 Actor 참조는 영속 Entity 참조가 생기기 전까지 셀 사이 참조 저장 거부라는 일반 규칙(SL 4.3절, PF D12)을 그대로 따른다 — 6절 선행 조건 |
| (나) 다른 Level의 Actor도 `SoftEntityId`로 허용 | 대상 레벨이 안 올라와 있으면 늘 null이라 "왜 비어 있지" 같은 혼란이 생긴다. 동작이 레벨 로드 순서에 의존하게 된다 |

**LD7. 필수 참조(`?` 없는 `@edit`)를 허용할까**

| 선택지 | 부수 효과 |
|---|---|
| **(가) `T?`만 허용 — 확정** | `if (let)` 검사 코드가 늘어난다. 대신 대상이 파괴돼도 레벨 로직은 계속 돈다. SL 3.2절 "`?` 없는 객체 필드" 허용 목록은 바꾸지 않고, "그 밖" 목록에 LevelScript를 명시한다(허용 목록 (b)에 해당하지 않음). 위반은 S0413 |
| (나) 같은 Level 대상에 한해 허용, 대상이 없어지면 격리 | 코드는 짧아진다. 하지만 참조한 Actor 하나만 파괴돼도 LevelScript 전체가 격리되어(SL 8.3절) 진행 불가 버그가 된다. prefab 안 참조는 같은 파괴 묶음이라 안전하지만 레벨 Actor는 그렇지 않다 |

**LD8. 다른 Actor와의 수명 순서**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 그 Level의 배치 Actor 뒤(4.3절) — 확정** | 편입에서 LevelScript의 `FinishSpawning`은 모든 배치 Actor의 `FinishSpawning` 뒤라서 Enable에서 참조 대상이 활성이라는 것이 결정적으로 보장된다(저장 때 꺼진 Actor 제외). Start는 같은 프레임에 준비된 활성 배치 Actor 뒤에 시작하고 `startDeferred`·준비 안 된 Actor는 기다리지 않는다. 언로드는 LevelScript의 Disable·Destroy가 먼저다. ER 4.6절 편입 6항·7.2절과 SL 5.1절에 순서 규정을 더한다. UE는 순서를 보장하지 않으므로(2.3절) Rocks 고유 규칙이다 |
| (나) 일반 Actor와 같은 배열 순서 | Level `actors_` 순서 자체가 보장되지 않는다(ER 7.2절 — 파괴가 끝 원소와 바꿔 떼기). 저장·파괴 이력에 따라 동작이 바뀌고, 레벨을 다시 저장했을 뿐인데 버그가 생길 수 있다 |
| (다) 맨 먼저 | 대상들이 아직 Enable 전이라 Enable에서 상태를 반영할 수 없다. 대상 쪽 설정을 덮어쓸 위험도 있다 |

**LD9. 다른 Actor의 트리거·충돌을 어떻게 받나**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 엔진 Actor가 `TriggerEntered(other: Actor, trigger: PrimitiveComponent)`·`TriggerExited`·`CollisionEntered(other: Actor, hit: HitResult)`·`CollisionExited` 이벤트를 노출 — 확정** | LevelScript와 다른 component가 `on X.TriggerEntered(other)`로 바로 받는다(UE `OnActorBeginOverlap` 대응). 같은 물리 batch에서 hook 다음에 발행한다. Actor마다 delegate 필드를 두지 않고 SL 5.5절 지연 이벤트 slot 표를 써서 구독이 있을 때만 비용이 든다(1M Actor 기준). SL 5.2절 경로 표와 EIP 20.2절("자기 Entity의 모든 collider") 문구를 고친다. hook과 이름이 겹치지 않게 과거형으로 쓴다 |
| (나) 이벤트 없이 트리거에 중계 component를 붙임 | 엔진 변경이 없다. 대신 트리거마다 스크립트를 하나씩 붙여야 해서 연결을 레벨 스크립트 한 곳에 모은다는 의미가 절반으로 줄어든다 |

**LD10. 다른 레벨과 어떻게 연락하나**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 기존 World 이벤트 `event World.X` — 확정** | 새 기능이 필요 없다. 이름과 인자를 컴파일 때 검사하고, 받는 레벨이 없으면 아무도 받지 않을 뿐이다(정상 동작). 이름 문자열 호출(UE `RemoteEvent`)은 두지 않는다 |
| (나) UE `RemoteEvent`처럼 이름 문자열로 호출 | 오타가 조용히 실패한다(UE는 bool만 돌려줌 — `LevelScriptActor.cpp:64-89`). Sparks의 방어적 원칙(검증 리터럴, 경고 없는 오류)과 맞지 않는다 |

**LD11. 서브 레벨·World Partition·Level Instance**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 영구 레벨과 스트리밍 서브 레벨은 각자 0 또는 1, WP 셀·Level Instance·prefab은 불가 — 확정** | 서브 레벨 단위 연출이 가능하다. 서브 레벨 unload는 셀 unload와 같은 정상 종료 경로이며 SL SD20 종료 경로 표와 EIP 20.2절 목록에 행을 더한다. WP는 UE도 메인 레벨에만 남긴다. Level Instance는 UE가 허용하고 break만 막으므로(2.2절) Rocks가 더 엄격하며, Level Instance 도입 때(PF D1 (c)) 재검토한다 |
| (나) 영구 레벨만 | 규칙이 더 단순하다. 서브 레벨 단위 로직은 다시 Unity식 관례(LD3 (다))로 돌아간다 |

**LD12. 네트워크에서 어디에 있나**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 모든 process에 존재, 항상 관련 — 확정** | 컷씬·UI 같은 로컬 연출도 레벨 스크립트에서 할 수 있다. UE LSA도 복제되고 항상 관련이다(`LevelScriptActor.cpp:32-33`). 배치 Actor의 네트워크 정체성은 네트워크 단계에서 정하는 배치 Actor 규칙을 따른다(선행 조건 — EIP 17.1절 NetObjectId는 실행 중 발급뿐, 영속 Entity Guid 없음). 서버만 할 일은 `HasAuthority` 분기·`@authorityOnly`로 한다. 전용 서버에서도 같은 경로로 돈다 |
| (나) 서버 전용 | 권한 실수가 없어 단순하다. 대신 클라이언트 연출이 다른 곳으로 흩어지고, 단독 실행과 접속 실행의 동작이 달라진다 |

**LD13. core 프로필에 넣을까**

| 선택지 | 부수 효과 |
|---|---|
| **(가) core에 포함 — 확정** | 비프로그래머가 레벨 연출을 바로 쓴다. 언어 버전 1에 고정된 핵심 엔진 타입 목록(SL 3.7절 부록 A)에 `LevelScript`를 더하므로 L0 착수 전에 문서에 넣는다(이번 개정) |
| (나) full 전용 | core 고정 목록을 건드리지 않는다. 대신 레벨 연출이 가장 필요한 사용자층이 쓸 수 없다 |

**LD14. 편집기 진입을 얼마나 도와줄까**

| 선택지 | 부수 효과 |
|---|---|
| **(가) "레벨 스크립트 열기"·"참조 추가"·"이벤트 추가" 명령(4.8절) — 확정** | UE의 레벨 BP 사용 흐름에 가장 가깝다. 생성 경로 `<패키지>/Levels/<레벨 경로 이름>.spark`와 이름 변환·충돌 규칙을 4.8절에 정했다. 에디터와 언어 서버 사이의 명령 채널(VS Code 확장을 거친다)을 SL 13절에 더하고, 템플릿을 EIP 22.3절 기본 카탈로그에 등록한다 |
| (나) 수동 작성·지정만 | 추가 작업이 없다. 대신 비프로그래머에게 파일 만들기·클래스 이름·필드 선언이 진입 장벽이 된다 |

**LD15. 배치된 Actor에 편집기에서 ScriptableComponent를 바로 붙일 수 있나**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 직접 배치 Actor와 prefab 배치 모두 허용 — 확정** | UE "인스턴스에 컴포넌트 추가"와 같은 흐름이다. 직접 배치 Actor는 `components`에 추가해 레벨에 저장하고, prefab 배치는 override "노드 추가"(PF4 선행)로 저장한다. 지금 스펙에 암묵적인 부분을 SL 4.5절과 EIP 20.2절에 명시하고, 실행 중 추가가 full 전용인 점과 구분해 적는다 |
| (나) prefab·클래스 정의에서만 | 규칙이 하나로 줄어든다. 대신 한 번만 쓰는 로직도 prefab을 만들어야 해서 레벨 작업이 번거로워진다 |

**LD16. `levelScript` 간선과 파괴**

| 선택지 | 부수 효과 |
|---|---|
| **(가) `RequestDestroy`·`DestroyActor`로 파괴할 수 없음(오류), `DestroyLevel`과 편집 World `SetLevelScript`만 파괴하며 그 전에 간선을 끊음 — 확정** | 강한 간선 `levelScript` 때문에 파괴 요청된 Actor가 회수되지 않는 문제(ER 7.4절)가 생기지 않는다. 레벨 로직이 실수로 사라지지 않는다. fault 격리는 파괴가 아니므로 간선을 유지한다. 엔진 내부 예외(OnAwake 실패·우회 파괴 복구·R3 재생성)도 간선을 먼저 끊는다(4.4절) |
| (나) 일반 Actor처럼 파괴 허용, 파괴 정리가 간선을 끊음 | 파괴 정리에 "이 Actor를 가리키는 Level 필드" 처리를 더해야 하고, 파괴 뒤 그 레벨은 연결 로직을 잃는다. 레벨 스크립트가 있다는 가정으로 만든 콘텐츠가 실행 중에 조용히 멈출 수 있다 |

**LD17. prefab으로 배치한 Actor(펼친 노드)를 참조할 때**

| 선택지 | 부수 효과 |
|---|---|
| **(가) (배치 정체 + 노드 경로)로 저장하고 펼친 뒤 PF D6 파생 ID 규칙으로 해석 — 확정** | 펼친 Actor가 Transient `spawnedActors`(PF D15)에 있어 직접 저장할 수 없는 문제를 푼다. LevelScript만의 규칙이 아니라 레벨 저장 참조 일반 규칙이므로 PF D22와 ER 4.6절 저장 검증에 둔다. 배치 override로 노드가 지워지거나 원형이 바뀌어 대상이 없으면 null과 진단(`PrefabPlacementReferenceOrphaned`)이다. 영속 Entity Guid가 생기면 그 표현으로 바꾼다 |
| (나) 펼친 노드 참조 금지(prefab 배치는 Unpack 뒤에만 참조) | 규칙이 단순하다. 대신 문·트리거처럼 prefab으로 만든 물체를 레벨 스크립트에서 쓰려면 매번 Unpack해야 해서 prefab 전파가 끊긴다 |

**LD18. LevelScript의 물리**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 물리 hook 선언과 PrimitiveComponent 금지 — 확정** | 트리거는 배치한 트리거 Actor의 이벤트로 받는다(LD9). Sparks는 S0801·S0802 컴파일 오류, C++ 파생은 `final` hook·타입 등록·`AddComponent`·저장 검증(`LevelScriptCollider`)으로 막는다. UE LSA의 `KismetHideOverrides`·Collision 범주 숨김과 같은 방향이다(`LevelScriptActor.h:24`) |
| (나) 일반 Actor처럼 허용 | Transform 의미가 없는 Actor에 위치 있는 충돌체가 붙어 "어디서 겹치는지" 혼란이 생긴다. 레벨 연결을 트리거 Actor에 두는 쪽과 LevelScript에 두는 쪽이 섞인다 |

**LD19. 한 LevelScript 클래스를 여러 레벨이 쓸 수 있나**

| 선택지 | 부수 효과 |
|---|---|
| **(가) 허용, 레벨마다 값은 `@edit` — 확정** | 같은 규칙의 여러 스테이지(도전 맵 등)가 클래스 하나를 공유한다. "레벨 스크립트 열기"는 이미 있는 클래스를 고를 수 있다. 레벨 사이 공유 상태는 여전히 WorldService다 |
| (나) 레벨과 클래스 1:1 강제 | 같은 로직을 파일마다 복사하게 된다. 강제를 위한 검사(클래스 → 레벨 역색인)가 따로 필요하다 |

**LD20. 프로젝트 공통 기반 클래스**

| 선택지 | 부수 효과 |
|---|---|
| **(가) C++ LevelScript 파생을 공통 기반으로 둘 수 있고(core에서 Sparks 상속은 막혀 있으므로 — SL SD27), Sparks끼리 상속은 full, 템플릿 기반은 프로젝트 설정 `DefaultLevelScriptClass`(`ClassRef<LevelScript>`, 기본값 `LevelScript`) — 확정** | UE `LevelScriptActorClass`(`Engine.h:875`)와 같은 자리다. 프로젝트 공통 기능(컷씬 시작 도우미 등)을 C++ 기반에 둘 수 있다. 설정이 Sparks 클래스이고 대상 패키지가 core면 명령이 멈추고 이유를 보인다(4.8절) |
| (나) 기반은 늘 엔진 `LevelScript` | 설정이 없어 단순하다. 대신 공통 기능을 레벨마다 복사하거나 WorldService로 돌려야 한다 |
