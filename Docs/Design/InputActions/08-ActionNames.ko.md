# 입력 액션 계층 — 8. 액션 이름 사전

[목차로](README.ko.md)

## 8. 액션 이름 사전(IA10 — IAD18, [ScriptRuntime](../ScriptRuntime/20-EI5c.ko.md) 24절 EI5c1)

스크립트는 액션을 이름 글자로 가리킨다(`Action("Gameplay.Jump")`·`InputAction.Find(s)` — SL 3.5절). 액션의 정체는 실효 id(2.8절)이므로 이름 → 실효 id 사전을 둔다. UE에는 대응이 없다(Blueprint·C++은 `UInputAction` 에셋 참조로 가리킨다). 스크립트의 글자 참조를 위한 Rocks 추가이고, 평가·바인딩·저장은 지금처럼 실효 id만 쓴다.

### 8.1 이름

- 태그 이름과 같은 문법이다([TagDictionary](../TagDictionary.ko.md) 3절 — `tags::IsValidTagName`을 그대로 쓴다): `.`로 나눈 마디, 마디는 `[A-Za-z0-9_]` 1자 이상, 전체 256 byte·16마디 이하, 대소문자 구분.
- 계층 뜻은 없다. 마디는 묶음 표기일 뿐이고 부모 이름이 자동으로 생기지 않는다(`Gameplay.Jump`가 있어도 `Gameplay`는 액션이 아니다).
- 대소문자만 다른 두 이름은 오류다(태그와 같은 까닭 — 혼동 방지).

### 8.2 원천

- **설정 파일 `Config/InputActions/*.json5`**(사람이 고치는 파일 — JSON5 채택 규칙):
  ```json5
  {
    actions: [
      { name: "Gameplay.Jump", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596", comment: "Jump button" },
    ],
  }
  ```
  - `actions`는 생략할 수 있다. 모르는 키는 오류다(오타를 조용히 넘기지 않는다).
  - `id`는 필수다(Guid 글자 — 36자 또는 32자 16진수, 0 Guid는 오류). 액션 에셋의 실효 id다(`id` 필드, 0이면 대표 에셋 AssetId — 2.8절). 이름에서 유도하지 않는다 — 에셋의 실효 id와 맞아야 하기 때문이다. 편집기(IA6c)가 액션을 고를 때 적어 준다.
  - `comment`는 편집용 문자열이다(사전에 남기지 않는다).
- **코드 원천** `TryAdd(name, id, origin)`(시험·C++ — origin은 오류 줄 앞에 그대로 붙는다).
- **폴더** `TryAddDirectory(files, directory, filesAdded)`: 태그 원천 폴더와 같은 규칙이다 — 바로 아래 `*.json5`만 이름 byte 순, 하위 폴더 제외, 없는 폴더는 건너뛴다, 파일 상한 `MaxActionNameSourceFileBytes`(16 MiB). 폴더 목록 읽기는 Core 공용 `ListDirectoryFiles`(`Core/FileRead.h` — 태그 원천과 함께 쓴다)다.

### 8.3 빌드

- `ActionNameDictionaryBuilder`가 원천을 모으고 `TryBuild(out, report)`가 불변 `ActionNameDictionary`를 만든다.
- 충돌: 같은 이름의 여러 선언은 id가 같으면 하나로 합치고 다르면 오류(두 위치를 함께 알린다). 다른 이름이 같은 id면 오류다(액션 하나에 이름 하나 — 역조회 `FindById`가 이름 하나를 돌려준다). 대소문자만 다른 두 이름도 오류다.
- 오류는 첫 오류에서 멈추지 않고 모두 모은다. 줄마다 `원천:줄:칸: 내용`이고(코드 원천은 `origin: 내용`), 하나라도 있으면 `TryBuild`가 `InvalidArgument`와 report다. `Try*`의 실패는 할당 실패뿐이다. `TryBuild`는 builder를 바꾸지 않고, 실패하면 out은 그대로다.

### 8.4 사전

- 번호 `ActionNameIndex`(uint32 — 0은 없음)는 이름 byte 순으로 1부터다(같은 원천이면 같은 번호 — 결정적).
- 조회: `Find(name) → index`(없으면 0), `FindById(id) → index`, `Name(index)`·`IdOf(index)`, `Count()`, `Contains(index)`. 범위 밖 번호의 `Name`·`IdOf`는 계약 위반 Fatal이다(태그 사전과 같다).
- 빌드 뒤 읽기만 하므로 잠금 없이 여러 스레드가 읽는다.

### 8.5 소유

- `GameInstance`가 사전 하나를 갖는다(`GameInstance::ActionNames()`). 입력은 Gameplay 소관이고 Engine·World는 InputActions에 기대지 않는다.
- `GameInstanceConfig::actionNameDirectories`(호스트가 엔진·프로젝트·플러그인 `Config/InputActions`를 채운다)와 `actionNameFiles`(읽는 파일 시스템 — 없으면 실제 파일 시스템)로 `GameInstance` 초기화 때 빌드한다. 원천 오류는 초기화 실패다(오류 목록을 Error 로그로 남기고 `InvalidArgument` — 깨진 사전으로 게임을 돌리지 않는다, TagDictionary TDD8과 같다).
- 폴더가 없으면 빈 사전이다(스크립트의 `Action(...)`은 모르는 이름으로 링크가 거부한다).
