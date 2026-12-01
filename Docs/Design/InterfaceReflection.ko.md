# Interface 리플렉션(CU9 — SE-R5)

기준일: 2026-12-01 · 개정 2 · 상태: 설계(구현 전)

이 문서는 C++ interface의 리플렉션과 클래스의 interface 구현 표(UiToolkit CU9, Sparks 연동 요구 SE-R5)를 단계로 나눠 정한다. 규격의 정본은 [UiToolkit 7.3절 (f)](UiToolkit/07-CorePrerequisites.ko.md)("interface 구현 표지", "C++ interface 상속과 조회")와 [SL 10.3절](SparksLanguage/10-EngineBinding.ko.md) CU9 항목이고, 이 문서는 그것을 코드 단위의 결정과 단계로 옮긴다. 쓰는 곳은 Sparks(엔진 interface 구현·호출 — EI2), UI(위젯 interface), 게임 코드의 `ObjectCast`다.

- 개정 2(2026-12-01): 설계 교차 검증 반영 — 누락 구현은 생성 `static_assert(!is_abstract)`로 메타 오류(SL CU9 요구, IR-D10)·SL 136행 "클래스 지정자" 문구를 base 목록으로 정정, 데이터 멤버 없음 판정은 `sizeof` 식·virtual 여부는 토큰 규칙(IR-D13), `thisOffset`은 Object 하위 객체 기준(음수 가능 — UE `VTABLE_OFFSET`, IR-D4), 같은 interface 하위 객체 중복 규칙, interface 함수의 조회·receiver 검사(IR-D7), 구현 함수 리플렉션·이름 공간·FR3 결합(IR-D14), 리플렉션하지 않은 순수 가상은 `NativeOnly` 필수, Modular 링크·등록 순서, UE 대조 정정, 시험 보강.
- 개정 1(2026-12-01): 첫 판(IR-D1–IR-D13, 단계 IF1a–IF3). 메타 앞단은 렌더 세션과 정한 대로 지금 clang 앞단에 넣고 새 헤더 파서가 따라올 수 있는 형태로 한다(IR-D13).

## 1. 현재 상태

- 리플렉션 클래스는 public 비가상 base가 정확히 하나다(`Programs/Rocks.MetaCompiler/ClangAstParser.cs` 926행 — 헤더 파서 설계 [ReflectionHeaderParser](ReflectionHeaderParser.ko.md) 4절도 같은 규칙을 옮긴다). interface 매크로·스키마는 없다.
- `TypeSchema`(`MetaSchema/Public/Meta/TypeSchema.h`)에 interface 칸이 없다. 함수는 `functions`(자기 함수만 — FunctionReflection FD10)이고 호출은 `RuntimeFunctionOps::invoke(registry, access, self, frame)` — 생성 thunk가 self를 선언 클래스로 푼다. `TypeRegistry::FindFunction`은 기반 체인을 걷는다.
- Sparks 컴파일러는 binding schema의 `kind: "interface"` 타입과 Sparks class의 interface 구현 검사를 이미 가진다(`SparksCompiler/Private/BindingSchema.cpp` 441행, `BindDeclarations.cpp` 1321행). 엔진 타입이 구현한 interface 목록과 Sparks 구현 금지 표지는 schema에 없다.

## 2. UE 대조

| UE 5.8 | 위치 | Rocks |
|---|---|---|
| `UINTERFACE()` + `class IFoo` 쌍(UClass `CLASS_Interface`와 native 다중 상속 기반) | `CoreUObject/Public/UObject/Interface.h` | `ROCKS_INTERFACE` 타입 하나(IR-D1) — 짝 클래스 없음 |
| `FImplementedInterface{Class, PointerOffset, bImplementedByK2}`, `UClass::Interfaces`(자기 항목 — super 사슬로 상속) | `CoreUObject/Public/UObject/Class.h` 3788–3809행 | `InterfaceImplSchema{interfaceType, thisOffset, slots, flags}`(IR-D4) — 펼친 표 |
| `VTABLE_OFFSET(Class, Parent)` = `static_cast<Parent*>((Class*)1) - 1`(객체 없이 다중 상속 offset) | `Core/Public/Templates/UnrealTemplate.h` 234행 | 생성 코드의 offset 계산(IR-D4) — Object 하위 객체 기준 |
| `UObjectBaseUtility::GetInterfaceAddress` — 스크립트(non-native) interface면 `this`, native interface는 super 사슬에서 `IsChildOf`로 찾아 `this + PointerOffset`이되 K2가 구현한 항목은 건너뛴다(native 포인터 없음 → null) | `CoreUObject/Private/UObject/UObjectBaseUtility.cpp` 467–500행 | `InterfaceCast<I>`(IR-D6) — 펼친 표 한 번, 스크립트 구현은 null |
| `Cast<IFoo>(UObject*)` | `CoreUObject/Public/Templates/Casts.h` 146행 | `ObjectCast<I>`(IR-D6) |
| `UINTERFACE(NotBlueprintable)`·`meta=(CannotImplementInterfaceInBlueprint)`(같은 판정) | `EpicGames.UHT/Types/UhtClass.cs` 2260·2286–2289행 | `ROCKS_INTERFACE(NativeOnly)`(IR-D2) |
| `Execute_Foo` 정적 thunk(스크립트 구현이면 `ProcessEvent`, 아니면 native 가상 호출) | UHT 생성 코드 | interface 함수의 생성 thunk가 구현 표로 dispatch(IR-D7) |

## 3. 결정

- **IR-D1 interface 타입:** `ROCKS_INTERFACE(지정자) class IFoo { public: ROCKS_FUNCTION(...) virtual ... = 0; ... protected: ~IFoo() = default; };` — 비정적 데이터 멤버가 없고, 가상 함수와 비가상 inline 함수만 둔다. 소멸자는 protected 비가상이다(객체 소멸은 타입 연산표만 — interface 포인터로 지우지 않는다). interface의 base는 다른 `ROCKS_INTERFACE` 하나까지다(UE interface 상속과 같다 — 다중 interface 상속은 버린다, IR-D11). 리플렉션 데이터 base(`ROCKS_CLASS`·`ROCKS_STRUCT`)가 될 수 없고 객체로 만들 수 없다. 메서드가 없는 표지 interface도 된다.
- **IR-D2 지정자:** `Name = "…"`(타입 도구 이름 — 클래스와 같은 규칙), `NativeOnly`(UE `NotBlueprintable`·`CannotImplementInterfaceInBlueprint` — Sparks 클래스가 구현할 수 없다, binding schema `scriptImplementable: false`), Sparks 노출 `ScriptType`(클래스와 같다 — 노출해야 schema `kind: "interface"`로 나온다). 리플렉션하지 않은(`ROCKS_FUNCTION` 없는) 순수 가상 함수가 있는 interface는 `NativeOnly`가 필수다(Sparks가 그 함수를 구현할 slot이 없다 — UiToolkit 7.3 (f) "리플렉션하지 않는 메서드는 C++ 호출로만", 토큰 규칙으로 판정).
- **IR-D3 interface 스키마:** `TypeSchema`에 flag `TypeFlags::Interface`를 둔다. `fields`는 비고, `functions`는 자기 `ROCKS_FUNCTION`(선언 순서 — 모두 `virtual`)이며, `baseType`은 base interface다. 실행 연산표의 생성·소멸 함수는 없다(만들 수 없는 타입 — 생성 요청은 InvalidArgument). interface 함수의 slot 번호는 base interface의 slot 뒤에 자기 함수 선언 순서다(SL 10.3 "메서드 추가는 끝에만"). 안정 ID는 `type` kind(interface도 TypeId)와 함수 `function` kind다. `GeneratedType<I>::Id()`는 헤더의 inline 상수라 다른 모듈의 interface도 export 심볼 없이 쓴다(Modular 링크).
- **IR-D4 클래스의 구현 표:** `ROCKS_CLASS`의 base 목록은 리플렉션 데이터 base 하나(첫 번째) 뒤에 `ROCKS_INTERFACE` base 여럿(public 비가상)을 둘 수 있다(UiToolkit 7.3 (f) — SL 10.3의 "클래스 지정자로 등록"은 이 base 목록 방식으로 고친다). `TypeSchema`에 `interfaces: Span<const InterfaceImplSchema>`를 더한다. 항목은 `{interfaceType, thisOffset(int32), slots(Span<const Guid> — slot 번호마다 그 slot을 구현하는 FunctionId), flags(ScriptImplemented — IF3)}`다.
  - **펼친 표:** subobject 표와 같이(Prefab 10.2절) base 클래스의 항목 뒤에 자기 항목, interface 상속은 조상 interface 항목도 함께(같은 offset). 조회는 표 하나를 훑는다(UE는 super 사슬을 건다 — 동등).
  - **`thisOffset` 기준:** Object 하위 객체 주소에서 interface 하위 객체까지의 byte 차다. Object는 vptr이 없지만 interface를 구현한 클래스는 polymorphic이 되고 Itanium·MSVC 모두 vptr을 가진 base를 앞에 둘 수 있으므로 Object가 `C*`의 0 위치가 아니고 offset이 음수일 수 있다. 생성 코드는 UE `VTABLE_OFFSET`처럼 객체 없이 정렬된 가짜 주소 하나에서 `(char*)static_cast<IFoo*>(c) - (char*)static_cast<Object*>(c)`로 계산한다(null은 static_cast가 null로 두므로 쓰지 않는다 — 다중 상속 offset은 컴파일러가 정하므로 메타 컴파일러가 손으로 계산하지 않는다). 구현 시 Registry·생성 코드에 `C*`와 `Object*`가 같은 주소라는 가정(`reinterpret_cast<Object*>(storage)` 등)이 없는지 확인하고, 있으면 `static_cast`로 고친다.
  - **slots:** 구현 클래스가 그 interface 함수의 override를 `ROCKS_FUNCTION`으로 리플렉션했으면 그 FunctionId, 아니면 interface 함수 자신의 FunctionId다(호출 thunk가 가상 호출로 C++ 구현에 닿는다 — IR-D7, IR-D14).
- **IR-D5 등록 검사(TypeRegistry):** interface 타입은 interface flag·필드 없음·생성 함수 없음, 구현 표의 interface 타입은 등록된 interface이고(모듈 의존 순서대로 등록되므로 interface 모듈이 먼저다) slot 수가 그 interface의 펼친 함수 수와 같다, base 클래스의 표가 앞부분과 같다(펼친 표), 같은 interface가 두 번 나오지 않는다, interface 상속의 조상 항목이 빠지지 않는다, slot의 FunctionId는 그 interface 함수 자신이거나 이 클래스(또는 기반)의 리플렉션 함수다. 위반은 InvalidArgument다.
- **IR-D6 조회와 cast:** `TypeLease::FindInterface(TypeId interface) -> const InterfaceImplSchema*`(펼친 표 한 번 — 보통 0–3개), `TypeLease::Implements(TypeId)`. 객체 포인터 cast는 `template <class I> I* InterfaceCast(const TypeLease& type, Object* object) noexcept`(구현 표의 `thisOffset`을 Object 주소에 더한다, 스크립트 구현·미구현은 null — UE `GetInterfaceAddress`)와 Borrow 위 `ObjectCast<I>`(UiToolkit 7.3 (f)의 `ObjectCast`). RTTI·`dynamic_cast`는 쓰지 않는다. 메서드 없는 표지 interface도 cast된다(포인터는 offset 위치).
- **IR-D7 interface 함수 조회·호출:** interface 함수의 소유 타입은 interface다. `TypeRegistry::FindFunction(type, functionId)`·`FindFunctionByName`은 클래스 타입으로 찾을 때 기반 체인 뒤에 구현 표의 interface 함수도 찾는다(클래스 함수가 먼저 — 이름이 같은 리플렉션 override는 IR-D14). `FunctionCall`의 receiver 검사는 소유 타입이 interface면 `Implements`로 한다(아니면 TypeMismatch). 생성 thunk는 self의 타입 lease에서 `FindInterface`로 항목을 찾고 `thisOffset`으로 interface 포인터를 만들어 가상 호출한다(C++ 구현). 스크립트 구현(IF3)이면 slot 표의 FunctionId로 host를 부른다. 그래서 `FunctionCall`로 interface FunctionId를 부르는 코드(스크립트·UI 바인딩)는 구현 클래스를 몰라도 된다.
- **IR-D8 Sparks binding(EI1 확장):** interface 타입은 `kind: "interface"`(이미 있는 형식), `base`(base interface), `functions`(`ScriptCallable` — interface 함수), `scriptImplementable`(새 key, 기본 true — `NativeOnly`면 false). 엔진 클래스 항목에 새 key `interfaces`(구현한 노출 interface 이름 배열 — 자기 항목만, 상속분은 기반 타입에 있다). SL 10.2 형식 표와 CU9 문장(offset·flags 칸)을 개정하고 컴파일러 reader·타입 검사(엔진 객체를 interface 타입으로 쓰기·`is`·`as?`, `NativeOnly` interface의 Sparks 구현 거부)를 더한다.
- **IR-D9 descriptor:** 파생 모듈이 base 클래스의 구현 표를 이어받고 import interface를 구현하도록 descriptor에 interface 타입 flag(kind)·함수와 클래스의 구현 interface 목록(offset은 싣지 않는다 — 생성 코드가 등록 때 계산)을 싣는다(descriptor schema 판 올림).
- **IR-D10 오류 코드(RMC31xx — 메타 컴파일러 대역의 새 묶음 "interface"):** 토큰·이름으로 보는 것 — `ROCKS_INTERFACE` 표지 위치(class/struct 키워드 바로 앞), interface의 데이터 멤버 선언, interface의 base가 interface가 아님·둘 이상, interface의 `ROCKS_FUNCTION`에 `virtual` 키워드 없음, interface를 데이터 base로 씀, 클래스 base 목록의 interface 아닌 두 번째 base, 기반 사슬이나 interface 상속으로 이미 구현한 interface를 다시 base로 둠(비가상 상속이라 하위 객체가 둘이 되고 `static_cast`가 모호하다 — 펼친 표로 먼저 잡는다), 같은 interface 두 번, 리플렉션하지 않은 순수 가상이 있는데 `NativeOnly`가 아님. 생성 코드가 보는 것(IR-D13 (2) — 메시지에 RMC 코드) — interface에 비정적 데이터 멤버가 없음(`sizeof(I) == (IsPolymorphicV<I> ? sizeof(void*) : 1)` — `IsEmptyV`는 vptr 때문에 쓸 수 없다), `Abstract`가 아닌 클래스의 누락 구현(`!IsAbstractV<C>` — SL CU9 "메타 컴파일러가 누락 구현을 오류로 낸다"), 구현 override 시그니처 일치(IR-D14).
- **IR-D11 버린 대안:** (a) UE식 `UInterface`·`IInterface` 짝 — 짝 클래스의 쓸모가 UClass 객체뿐이고 Rocks TypeSchema가 그 자리를 갖는다. (b) super 사슬 조회 — 펼친 표가 한 번 훑기라 빠르고 subobject 표와 같은 방식이다. (c) interface 다중 상속 — 다이아몬드와 offset 표가 복잡해지고 UE 쓰임도 드물다(필요해지면 그때 — 하위호환 없음). (d) `dynamic_cast` — RTTI를 쓰지 않는다.
- **IR-D12 시험:** meta(규칙마다 양성·음성 RMC — 헤더 파서 shadow 대비 토큰 규칙 음성 사례 포함, 생성 offset이 실제 `static_cast` 주소 차와 같음 — 다중 interface·interface 상속·base 클래스 구현 상속·Object가 0 위치가 아닌 배치와 음수 offset, 기반 구현 + 재구현 중복 RMC, 리플렉션하지 않은 순수 가상의 `NativeOnly` 요구, `!IsAbstractV` static_assert 문구, descriptor 왕복·모듈 사이 구현), ObjectRuntime(등록 검사 거부마다, `FindInterface`·`InterfaceCast`·`ObjectCast`·표지 interface cast, 클래스 타입으로 interface 함수 찾기·호출, interface FunctionId 호출이 파생 재정의에 닿음, 미구현 TypeMismatch, override 리플렉션의 slot·이름 규칙), Sparks(schema `interfaces`·`scriptImplementable` 읽기·거부, 엔진 객체의 interface 대입·`is`·`as?` conformance, `NativeOnly` 구현 거부).
- **IR-D13 앞단 계약(헤더 파서 전환과 맞춤 — 렌더 세션 rocks-23과 2026-12-01 합의):** IF1a·IF1b는 지금 clang 앞단에 넣고, 그 meta 시험(양성·음성 RMC)이 새 헤더 파서([ReflectionHeaderParser](ReflectionHeaderParser.ko.md))의 계약이 된다(HP5 shadow 비교가 차이를 잡는다). 그래서 (1) clang에서만 얻는 정보에 기대는 새 탐침(정규 형식 탐침·clang 재실행)을 더하지 않는다 — interface 판정은 이름으로 하고, `ROCKS_INTERFACE` 타입은 리플렉션 타입이라 descriptor에 kind(interface flag)로 실려 import에서도 이름 해석 + descriptor kind로 base 목록("데이터 base 하나 + interface base 여럿")을 판정한다. (2) C++ 의미가 필요한 확인(this-offset, 데이터 멤버 없음의 `sizeof` 식, 누락 구현 `!IsAbstractV`, 구현 시그니처 일치)은 생성 코드의 `static_assert`·`static_cast`로 본 컴파일이 하고 메시지에 RMC 코드를 쓴다. 멤버 함수의 virtual 여부는 표준 trait가 없으므로 토큰 규칙(`ROCKS_FUNCTION` 뒤 선언의 `virtual` 키워드)으로 본다. (3) 원문 규칙(`ROCKS_INTERFACE` 표지 위치, base 목록 모양, interface 본문 규칙)은 매크로 확장·include 추적 없이 토큰만으로 판정할 수 있는 형태로 정한다.
- **IR-D14 구현 함수 리플렉션·이름 공간·스크립트 재정의(FR3):** 구현 클래스가 interface 함수의 override를 `ROCKS_FUNCTION`으로 리플렉션하면(같은 이름·같은 시그니처 — 생성 `static_assert`로 시그니처 일치) 그것은 그 interface slot의 구현 항목이다: 클래스 함수 이름 공간(FD2)에서 interface 함수와 같은 이름이 허용되는 유일한 경우이고, slot은 그 FunctionId를 가리킨다(SL CU9 "slot = 구현 FunctionId"). Sparks 멤버 이름 공간(B13·RMC2605)에서는 interface 멤버로 한 번만 보인다(override를 따로 `ScriptCallable`로 노출하면 RMC2605). 리플렉션하지 않은 override는 slot이 interface 함수 자신이다. Sparks 클래스가 엔진 기반 C의 native interface 구현을 재정의하려면 C의 override가 `ScriptOverridable` 리플렉션 함수여야 하고(FR3 — `invokeBase`는 그 FunctionId의 C 구현), 대리 클래스(`ScriptProxy<C>`)는 C의 구현 표를 그대로 물려받는다(Object와 interface 하위 객체가 같은 C 하위 객체 안에 있어 offset이 같다).

## 4. 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| IF1a interface 타입 | `ROCKS_INTERFACE` 매크로·지정자, 메타 컴파일러 해석·검사(IR-D1·IR-D2·IR-D10 — IR-D13 형태), `TypeFlags::Interface`·interface 등록(IR-D3), descriptor(IR-D9 중 interface 몫) | 없음(clang 앞단 — IR-D13) |
| IF1b 구현 표·cast | 클래스 base 목록 완화, `InterfaceImplSchema`·생성 offset·`!IsAbstractV`(IR-D4·IR-D10), 등록 검사(IR-D5), `FindInterface`·`InterfaceCast`·`ObjectCast`(IR-D6), descriptor 구현 목록, override 리플렉션의 slot(IR-D14) | IF1a |
| IF1c interface 함수 호출 | interface 함수 thunk의 구현 표 dispatch, `FindFunction`·receiver 검사(IR-D7) | IF1b |
| IF2 Sparks binding | schema `interfaces`·`scriptImplementable`, SL 10.2·CU9 문장 개정, 컴파일러 reader·검사(IR-D8) | IF1b(IF1c 없이 된다 — 타입 검사뿐) |
| IF3 스크립트 구현 | Sparks class가 엔진 interface를 구현한 표(`ScriptImplemented` 항목·slot = Sparks 함수 ID)의 실행 등록과 dispatch | EI2 host·SE-O3 |

EI2(실제 엔진 객체의 interface 메서드 호출)는 IF1c가 선행이다.

**메타 앞단 일정:** IF1a·IF1b는 메타 컴파일러 앞단(base 목록·매크로 해석)을 바꾼다. 렌더 세션이 앞단을 자체 헤더 파서로 바꾸는 중이고(ReflectionHeaderParser HP1–HP6), 합의대로 지금 clang 앞단에 IR-D13 형태로 넣는다. 렌더 세션이 헤더 파서 문서(2.3·4·11절)에 base 규칙 완화와 interface 항목을 반영한다 — 시작·push 때 알린다. 런타임 몫(등록·조회·cast·호출)은 앞단과 무관하다.

연동 목록 SE-R5는 IF1a–IF1c와 IF2가 끝나면 "있음"이다.
