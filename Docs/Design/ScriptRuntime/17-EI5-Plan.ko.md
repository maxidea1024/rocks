# ScriptRuntime 설계 — EI5 게임 시스템

## 21. 계획(EI5 — 개정 128)

[연동 목록](../SparksEngineIntegration.ko.md) 3절의 EI5는 게임 시스템을 스크립트에 잇는 묶음이다: 입력·Tag·`Loc`·CVar·물리·UI·오디오·게임 프레임(SE-G1–G7·G11–G13, SE-R6, SE-W6). 시스템마다 따로 더한다. 앞 단계가 EI5로 넘긴 것도 여기서 맡는다:

- EI2f2의 Name·`Class<T>`(06장 — 이름 번호 ↔ 엔진 Name 표, `AppendName`).
- 검증 리터럴 묶기(02장 표 — Bind `Literal`, `MakeLiteral`).
- 비 Optional `Soft<T>` 필드와 그 기본값 `Asset(...)` 리터럴(07장 f8a — 사전은 EI4 SE-A5).
- 수학 Optional 멤버 `vec3?`(07장 f8e3e2).
- Tag·Row·InputAction·Clock·Text 컨테이너 원소·키(07장 f8d).
- 문맥 `Session`·`Input`·`Time`(15장 f1 — 지금은 링크가 "EI5"로 거부).

### 21.1 지금 상태(2026-12-11 코드 확인)

- **컴파일러:** 검증 리터럴(SL 3.5절 — `Tag`·`Action`·`Asset`·`Row`·`Loc`·`CVar`)은 `NEWLIT`으로 내린다. 리터럴 참조의 이름은 결과 타입(`Tag`·`Soft<DataAsset>`·`CVarRef<float>` 등), 글자는 이름 문자열, `Loc`의 이름 지정 인자는 창에 둔다(`이름=bank 글자;…`). 사전과 대조하지 않는다(어떤 이름이든 통과).
- **VM 배치:** `Tag`·`Row`·`Class`는 Scalar 이름 번호 1 slot(0은 없음), `InputAction`·`CVarRef`·`LoadRequest`는 Ref 1 slot, `Text`·`TagSet`은 Buf 1 slot이다. VM 버퍼 종류에 `TagSet`은 있고 `Text`는 없다. 이름 번호의 표기는 host `AppendName`이 붙인다.
- **host:** Bind `Literal`은 묶지 않아 링크가 실패하고 `MakeLiteral`은 계약 위반이다. 문맥은 `World` 하나다.
- **엔진:**
  - 입력 InputActions IA1–IA8(액션은 객체 — `id` Guid, phase 이벤트 다섯 `ActionEvent`). 이름 → 액션 사전은 없다.
  - 지역화 `Localization/Text.h`·`Catalog.h`. 컴파일러용 catalog 사전 내보내기는 없다.
  - CVar CVR1–CVR7(Config). 스크립트 읽기 API는 없다(CVR8 치트 집합은 읽기와 무관).
  - 이름 pool·Actor·Component Name 태그(ER 31장). 계층 태그 사전(UE GameplayTags)은 없다(ER 31장 "따로", 엔진 구현 계획 20.1절 `TagId`·`TagSet`·`TagQuery` 계획만).
  - 시계 `Core/Time/GameClock.h`(pause·배율 무관 `UnscaledTimeSeconds`). ScriptWorld는 이미 `Advance(delta, unscaledDelta, paused)`로 VM UI 시계를 민다.
  - 오디오 AU3b(`World.Audio.Play2D` 스키마)가 EI5를 기다린다.
  - `Character`·`WorldPosition`·`PlaySession`은 없다. UI `WidgetController`는 설계만이다.

### 21.2 하위 단계(EI5-D1)

| 하위 단계 | 내용 | 엔진 쪽 선행 |
|---|---|---|
| EI5a | 리터럴 묶기 틀과 Tag: host 리터럴 공급자 표, 이름 번호 표(Name·Tag), `Tag(...)`·`Tag.Find`·`TagSet`(VM ↔ 엔진), Tag 필드·인자·컨테이너 원소 | 계층 태그 사전(새 엔진 설계 — EngineRuntime 장) |
| EI5b | `Loc`·`Text`: VM Text 버퍼, `Loc(...)` 이름 지정 인자, `Text.Find`, Text 필드·인자, 표시 문자열 | 없음(Localization 있음) |
| EI5c | 입력: 문맥 `Input`, `Action(...)`·`Input.FindAction`, `InputAction.Value`, phase 이벤트(`on Input.Jump.Started` 등 — SL 10.4절), 입력 context 유지 자원 | 액션 이름 사전(InputActions 쪽 — 이름 → 액션 id) |
| EI5d | CVar: `CVar(...)`·`CVars.Find<T>`·`CVarRef<T>.Value`(읽기), 바뀜 통지는 SL이 정한 범위만 | CVar 이름 조회(공개 API 없음 — 21장 d-D1이 더한다) |
| EI5e | 시간 문맥 `Time`(`Delta`·`FixedDelta`·`UiDelta`·`GameSeconds`·`Frame`)과 UI 시계 정리(SE-W6) | 없음 |
| EI5f | 오디오: AU3b 스키마(`World.Audio.Play2D`)·`LoopHandle` 유지 자원을 스크립트에서 쓴다(오디오 세션과 맞춘다) | AU3b(오디오 세션), EI4 하드 참조(`SoundAsset` 값 — 23장 27.1절, EI4 뒤로 미룸) |
| EI5g | 나머지 형식 빈자리: `vec3?` 멤버, `Name`, `Clock`, `Class<T>`, `InputAction` 필드 노출(하위 단계는 23장 27.2절). 비 Optional `Soft<T>`·`Asset(...)` 기본값·Row는 EI4로 | 단계마다(23장) |
| EI5h | 컴파일 시 사전 대조: 엔진이 사전(Tag·액션·catalog·CVar·에셋)을 내보내고 컴파일러·언어 서버가 리터럴을 대조한다(SparksTools 13절) | 각 사전 |
| EI5i | 물리 질의: `World.Physics.Raycast`·`OverlapSphere`(SE-G5 질의 — EI5-D4에서 미룬 것, 27장 31절) | World 장면 질의(`WorldCollision.h` — 있음) |

- **순서 근거:** EI5a가 리터럴 공급자 틀을 만들고 뒤 단계(Loc·Action·CVar)가 그 틀에 공급자를 하나씩 더한다. Tag를 첫 소비자로 고른 까닭은 VM이 이미 이름 번호·`TagSet` 버퍼를 갖고 있어 VM 변경 없이 틀을 시험할 수 있고, 게임 규칙에서 가장 넓게 쓰이기 때문이다. 다만 엔진 계층 태그 사전이 먼저다 — EI5a는 엔진 설계(EngineRuntime 새 장)부터 한다.
- **런타임 먼저(EI5-D3):** 사전 대조의 첫 관문은 링크다(host가 모르는 이름이면 원인과 함께 링크 실패 — 조용히 0 값을 만들지 않는다). 컴파일 시 대조(EI5h)는 사전 내보내기 형식이 모든 리터럴 종류에서 정해진 뒤 한 번에 한다.
- **미룸(EI5-D4):** 엔진 기반이 없거나 다른 세션 소관인 것은 그 기반이 생길 때 더한다(연동 목록 운영 규칙 — "있음"이 된 항목부터):
  - SE-G5 물리 질의·`HitResult` 반환(물리 세션 공개 API 대기 — 접촉 이벤트는 EI3f f3에서 끝).
  - SE-G6 UI `WidgetController`(UiToolkit 설계만).
  - SE-G11 `PlaySession`·`Session` 문맥·`Session.Travel`(없음 — EI7 네트워크와 함께).
  - SE-G12 `Character`(없음), SE-G13 `WorldPosition`(없음).
  - SE-R6 편집 메타 범위·단위·조건(UiToolkit CU1 — 편집기 소관).

### 21.3 리터럴 공급자 틀(EI5-D2)

- **공급자:** host는 리터럴 종류마다 공급자 하나를 둔다. 종류는 리터럴 참조 이름(결과 타입)의 머리다(`Tag`, `Text`, `InputAction`, `CVarRef`, `Soft`, 하드 참조 에셋 타입). 공급자는 함수 둘이다.
  - **bind:** 링크 때 글자(이름)와 이름 지정 인자 표를 받아 값 번호를 정한다. 모르는 이름·맞지 않는 인자는 원인 문구와 함께 실패한다(링크 실패 — 그 모듈을 적재하지 않는다). 성공한 값 번호가 묶음 id다.
  - **make:** `MakeLiteral`에서 묶음 id로 값을 결과 창 0번에 만든다. 부작용 없는 결정적 생성이다(VmHost 계약 — 초기값 캡처가 부른다).
- **등록:** 공급자는 모듈 적재 전에 runtime에 등록한다(host 정의 이벤트 `DefineHostEvent`와 같은 시점 규칙 — f3e). 시스템 bridge는 11장 방침대로 `Script<기능>` 모듈(의존을 더하는 경우) 또는 ScriptWorld(World만 쓰는 경우)가 등록한다. 같은 종류를 두 번 등록하면 AlreadyExists다.
- **공급자 없는 종류:** 링크가 "no literal provider for '<종류>' (registered by <단계>)" 원인으로 거부한다(지금처럼 실패하되 원인이 구체적이다).
- **세부는 EI5a 설계에서 정한다(18장 22절에서 정함):** 공급자 함수 모양·수명(runtime마다 또는 공유 — g2 공유 등록과의 관계), 이름 번호 표(Tag·Name 값과 `AppendName`), 초기값 캡처에서의 make.
