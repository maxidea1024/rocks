## 36. 루트 객체 타입 `Object`(개정 411)

[목차](README.ko.md) · 언어 타입: [SL 4장](../SparksLanguage/04-TypesAndReferences.ko.md) · 엔진 binding: [SparksBinding B4·B14·B23](../SparksBinding.ko.md) · 요청: [UiToolkit 53.7절 11항](../UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md)

Sparks에는 "모든 엔진 객체"를 받는 타입이 없다. UE Blueprint의 `UObject*`에 해당하는 타입이다. 그래서 대상이 `rocks::Object`인 엔진 인자(`ObjectHandle`·`WeakObjectRef<Object>`)는 Sparks에 보일 수 없다(RMC2602). 대표 사례가 UI 목록 엔트리의 `IUserObjectListEntry.OnListItemObjectSet(ObjectHandle item)`이다. 목록은 어떤 객체든 항목으로 받기 때문에, Sparks 엔트리는 항목을 받을 수 없었다. 이 장은 언어에 루트 객체 타입 `Object`를 더한다.

### 36.1 지금 코드(2026-12-19 확인)

- 컴파일러의 참조 타입은 엔진 타입(schema `kind: object`·`asset`·`interface`), Sparks class, Sparks interface다(`TypeFacts::IsReference`). 파생 판정(`SymbolDerives`)은 symbol의 기반 사슬과 구현 interface를 따라간다. 엔진 타입의 사슬은 schema `base`에서 끝난다. MetaCompiler는 `rocks::Object`를 schema에 쓰지 않는다(`SparksBinding.cs` `ObjectRoot`).
- 객체 값은 VM Ref bank 한 칸(handle)이다. 서술자 글자는 타입과 상관없이 `x`(`?<x>`)다(SparksVm 6a절). 그래서 서명 대조는 객체 타입을 구별하지 않는다.
- `as?`는 대상 타입 참조(`TypeRef` — 엔진 타입은 schema id, Sparks class는 manifest TypeId)로 host `IsA`에 묻는다(ScriptRuntime 10절).
- 에셋 값(`kind: asset` 사슬)은 객체 handle이 아니라 host 값(에셋 slot — 25장 29.7절 a2-D2)이다.
- 엔진 리플렉션에서 `ObjectHandle` 인자는 대상 TypeId가 없는 약한 참조(`WeakObjectReference`, `TypeId{}`)에 `ParameterFlags::ObjectHandle`이 붙은 것이다. `rocks::Object` 자체에는 TypeId가 없다.
- Sparks class 필드의 객체 대상은 `BytecodeTypeField::targetId`다. host는 대상 TypeId가 0인 Ref 필드를 객체 필드로 보지 않는다. 컨테이너 원소의 대상이 0이면 "manifest 발급 대기"로 거부한다(`ScriptClasses.cpp`).

### 36.2 결정

- **ob-D1 언어 타입.** `Object`는 타입 인자가 없는 prelude 타입이다. Sparks 쪽 이름으로 모든 엔진 객체의 루트(UE `UObject`)다. 참조 타입이고, 값은 엔진 객체 handle이다.
  - **올림 변환은 암묵이다.** 객체 참조 타입이면 모두 `Object`(`Object?`)에 대입·인자 전달·반환할 수 있다. 여기서 객체 참조 타입은 엔진 `kind: object`·`interface` 타입, 에셋 사슬이 아닌 Sparks class, Sparks interface다. nullable 규칙(SL 4.3)은 그대로다: `T?`는 `Object`에 넣을 수 없다.
  - **제네릭은 무공변이다(지금 규칙 그대로).** `Array<Actor>`는 `Array<Object>`가 아니다.
  - **에셋 타입은 `Object`가 아니다.** `kind: asset` 사슬의 값은 객체 handle이 아니라 host 에셋 값이라 표현이 다르다. `Soft<T>`·`Class<T>`·struct·enum·언어 값도 아니다. 넣으면 지금의 타입 불일치 진단이 난다. UE와 다른 점(UE 에셋은 `UObject`다)은 36.4절에 적는다.
  - **멤버가 없다.** 필드·메서드·이벤트가 없다. 쓰려면 `as?`로 내린다. UE `GetName`·`GetClass` 같은 멤버는 필요해지면 따로 정한다.
  - **`as?`.** 피연산자가 `Object`면 대상은 어떤 class·interface든 된다("관계없음" 진단이 나지 않는다).
    - 에셋 타입은 대상이 될 수 없다(S0420 — "Asset values are not objects").
    - 대상이 `Object`면 올림 변환이라 S0420이다(지금 규칙 그대로).
    - 피연산자가 에셋 값이고 대상이 `Object`면 에셋 문구가 먼저다(같은 S0420).
  - **같음 비교.** `Object`는 같음 비교 타입이다(`IsEquatable`). `==`·`!=`는 지금 참조 규칙을 따른다(한쪽이 다른 쪽으로 올림 변환되면 비교한다). 그래서 `Object`와 모든 객체 참조 타입을 비교할 수 있다. `Array<Object>`의 `Contains`·`IndexOf`·`Remove`도 쓸 수 있다.
  - **기본값이 없다.** null 금지 `Object` 필드는 다른 객체 참조처럼 기본값이 없다(`HasDefault` 거짓). 그래서 초기값·소유 생성 인자가 필요하다(S0404·S0428 판정이 Actor와 같다).
  - **쓸 수 없는 자리.**
    - class의 기반: 지금의 기반 진단이 난다(첫 기반은 엔진 타입이나 Sparks class).
    - `Class<Object>`·`Soft<Object>`: 지금 규칙대로 거부된다(`Class<T>`는 엔진 class·Sparks class, `Soft<T>`는 에셋 타입).
    - 생성: 생성 식이 없다.
    - `@save`·`@net` 필드: 저장·복제 타입이 아니다(S1001·S1002 — 지금 표 그대로). 유지 자원 객체를 `Object`로 올려 저장 판정을 피하는 길을 막는다.
    - 소유 component 필드(`let C: Object = ScriptableComponent()`): S0428이다. host가 선언 타입으로 component를 만들기 때문이다.
  - **이름.** `Object`는 언어 이름이라, 같은 이름의 Sparks 선언은 지금의 언어 이름 충돌 진단을 받는다. 엔진 schema는 `rocks::Object`를 쓰지 않으므로 겹치지 않는다.
- **ob-D2 엔진 binding(MetaCompiler).** 대상이 `rocks::Object`인 약한 참조를 `Object`로 보인다(RMC2602를 내지 않는다).
  - `ObjectHandle`(함수 매개변수·이벤트 인자)과 `WeakObjectRef<Object>`(필드·매개변수·반환·이벤트 인자)는 최상위에서 `Object?`다.
  - 컨테이너 원소·키는 `Object`다(`Array<WeakObjectRef<Object>>` → `Array<Object>`).
  - 강한 참조 `ObjectRef<Object>`는 지금 강한 참조 규칙을 따른다.
  - `SoftObjectRef<Object>`·`ClassRef<Object>`는 지금처럼 RMC2602다(generic 첫 자리 `ClassRef<Object>`의 제약은 RMC2601). Soft는 에셋 타입이 필요하고, 클래스 참조의 Base는 노출 object 타입이어야 하기 때문이다.
  - 이로써 `ObjectHandle` 인자가 있는 interface도 Sparks가 구현할 수 있다(RMC2610 조건이 풀린다).
- **ob-D3 bytecode·VM.** 형식은 바뀌지 않는다.
  - 서술자는 `x`·`?<x>`다.
  - `as?`가 `Object`를 대상으로 하는 일은 없다(ob-D1). 그래서 host가 `Object` 타입 참조를 묶을 일도 없다.
  - 필드와 컨테이너 원소의 대상 TypeId는 0이다. 타입 표기(`Object`·`Object?`·`Array<Object>`)로 구별한다.
- **ob-D4 host(ScriptRuntime).**
  - 표기가 `Object`·`Object?`인 Ref 필드는 대상 TypeId가 없는 약한 참조(`ValueType{WeakObjectReference, TypeId{}}`)다. 엔진의 `WeakObjectRef<Object>` 칸과 같다.
  - 컨테이너 원소·Map 값 표기가 `Object`면 같은 약한 참조다. 대상 0이라는 이유로 거부하지 않는다.
  - Sparks struct 멤버 `Object`·`Object?`도 같은 약한 참조다.
  - Set 원소·Map 키 `Object`는 타입 있는 객체 키처럼 거부한다("object set elements and map keys wait for destruction notifications"). 엔진 키 형식이 weak 키라 죽은 대상의 null 키가 겹치기 때문이다(12절 EI2f8d2). 컴파일러는 받는다.
  - 엔진 `ObjectHandle`·`WeakObjectRef<Object>` 인자로 가는 handle은 타입을 묻지 않는다. 아무 객체나 받기 때문이다.
  - 엔진에서 Sparks `Object`로 오는 handle도 타입을 묻지 않는다. 에셋 객체의 handle이 오더라도 값은 불투명한 객체 handle로 남는다. 스크립트는 그것을 에셋 타입으로 내릴 수 없다(ob-D1).
- **ob-D5 도구.**
  - LSP 완성·hover·dictionary export는 언어 이름 표에서 `Object`를 얻는다.
  - 엔진 signature 표기(`fn … (item: Object?)`)는 schema 표기를 그대로 보인다.
- **ob-D6 UI 후속.** UI 세션이 `IUserObjectListEntry`의 `NativeOnly`를 떼어 Sparks가 구현할 수 있게 한다(53.7절 11항). 이 장이 push되면 알린다.

### 36.3 시험

- **컴파일러(SparksTestHost Conformance `Types/ObjectRoot` — 양성·음성):**
  - 양성:
    - `Actor`·Sparks class·engine interface·Sparks interface 값을 `Object`·`Object?` 지역·인자·반환에 넣는다.
    - `Object?`를 `if (let)`·`??`로 좁힌다.
    - `as? Actor`·`as? Sparks class`·`as? interface`로 내린다.
    - `==`로 비교한다.
    - `Array<Object>` 지역에 객체를 넣는다.
  - 음성:
    - 에셋 값을 `Object`에 넣는다(S0401류 불일치).
    - `x as? Object`(S0420).
    - `obj as? 에셋타입`(S0420).
    - `obj.Name`(멤버 없음).
    - `class C : Object`(기반 진단).
    - `Soft<Object>`·`Class<Object>`.
    - `Array<Actor>`를 `Array<Object>`에 대입한다.
    - `Object?`를 `Object`에 넣는다.
- **MetaCompiler(Rocks.ToolTests):**
  - `ObjectHandle` 매개변수와 이벤트 인자가 `Object?`로 나온다.
  - `Array<WeakObjectRef<Object>>`가 `Array<Object>`로 나온다.
  - `ObjectHandle` 인자가 있는 ScriptType interface가 RMC2610 없이 나온다.
  - `SoftObjectRef<Object>`는 여전히 RMC2602다.
- **ScriptRuntime(`ScriptObjectRootTests.cpp`):**
  - Sparks가 `ObjectHandle` 매개변수 엔진 함수에 Actor를 넘기면 C++가 같은 handle을 받는다.
  - C++가 `ObjectHandle` 인자로 Sparks override(interface 구현)를 부르면, 스크립트가 `as?`로 원래 타입을 되찾는다. 다른 타입이면 null이다.
  - `Object?` 필드와 `Array<Object>` 필드가 등록되고 값이 남는다.
  - struct 멤버 `Object?`가 있는 struct 필드도 class 등록을 통과한다.
- **SparksTools:** 언어 이름 사본(`Programs/Rocks.MetaCompiler/SparksNames.json`)에 `Object`가 있다(`SparksToolsBindingTests`의 수 대조).

### 36.4 UE와 다른 점

- UE의 에셋(`UDataAsset` 등)은 `UObject`라서 `UObject*` 인자에 들어간다. Sparks의 에셋 값은 host 에셋 값이라 `Object`가 아니다(ob-D1). 에셋을 받는 엔진 함수는 `Soft<T>`나 에셋 타입 인자로 보인다.
- UE `UObject`의 멤버(`GetName`·`GetClass`·`IsValid` 등)는 아직 없다. null 판정은 언어의 null 검사 하나(SL 4.3)가 맡는다.
