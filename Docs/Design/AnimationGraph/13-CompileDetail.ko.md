# 13. AG1 세부: 에셋과 컴파일러

3장과 4장을 구현하는 방법이다. 규칙이 3·4장과 다르면 3·4장이 맞고, 이 장을 고친다.

이 장에서 쓰는 말:

| 말 | 뜻 |
|---|---|
| 속성 | 문서의 노드에 저장한 Record. 편집기가 고치는 값 |
| 설정 | 속성을 읽어 만든 실행용 struct |
| 값 자리 | 값 하나를 가리키는 번호. 파라미터, 상수, 계산 결과 가운데 하나다 |
| 명령 | 값 노드 하나의 계산. 프로그램 전체에 표가 하나다 |
| 필요 목록 | pose 노드나 조건 하나가 쓰는 명령의 번호를 계산 순서로 적은 것 |
| 위, 아래 | 출력 노드가 맨 위다. pose를 주는 쪽이 아래다 |

## 13.1 범위

AG1은 문서를 프로그램으로 만들고, 쿠킹하고, 다시 읽는 데까지다. 값 계산은 여기서 끝까지 구현한다. pose를 만드는 실행기는 AG2다.

| AG1에 넣는 것 | 뒤로 미루는 것 |
|---|---|
| 값 노드: 파라미터, 상수, 계산, 비교, 고르기, 커브 읽기, 변환 | 부드럽게 따라가기, 애니메이션 커브 값(AG2) |
| pose 노드의 핀과 속성: 13.5절 | 그 노드의 실행, 나머지 pose 노드, 4.4절의 섞는 값 입력(AG2) |
| 주 그래프와 접힌 그래프 | 상태 기계와 상태 그래프(AG4, [16장](16-StateMachineDetail.ko.md)), 입력 pose와 그래프 부르기(AG7) |
| 파라미터, 값, pose 노드의 표 | 상태 기계, 동기 그룹, 슬롯 표와 pose 버퍼 수. 쓰는 단계에서 넣고 형식 번호를 올린다 |

미룬 노드의 종류는 등록하지 않는다. 그런 노드가 문서에 있으면 모르는 종류로 컴파일이 실패한다.

## 13.2 에셋

`AnimationGraph`는 `Asset`에서 갈라진다. `AnimationAsset`이 아니다. 혼자 재생되는 자료가 아니고, `AnimationAsset`을 받는 자리(단일 재생, 컴포지션)에 들어가면 안 된다. UE의 `UAnimBlueprint`도 `UAnimationAsset`이 아니다.

3.1절의 필드에서 `graphs`는 AG7에 넣는다. AG1은 커브 읽기 노드가 쓰는 `ObjectRefArray<FloatCurveAsset> curves`를 더한다. AG5의 전이 커브도 이 배열을 쓴다.

```cpp
ROCKS_ENUM()
enum class AnimationValueType : uint8 { Bool, Int, Float, Vec2, Vec3, Name };

// 저장하는 값이다. 타입은 이 값을 가진 쪽(파라미터, 핀, 상수 노드의 종류)이 안다. 그 타입이 쓰는 칸만
// 적고 나머지는 기본값으로 둔다. 그래서 같은 값은 같은 byte다.
ROCKS_STRUCT()
struct AnimationGraphValue {
    bool boolValue = false;
    int32 intValue = 0;
    float x = 0.0f;             // Float는 x, Vec2는 x와 y
    float y = 0.0f;
    float z = 0.0f;
    Name name;
};

ROCKS_STRUCT()
struct AnimationGraphParameter {
    Name name;
    AnimationValueType type = AnimationValueType::Float;
    AnimationGraphValue defaultValue;
    Text tooltip;
};
```

벡터와 타입을 평평한 칸으로 둔 것은 편집기의 핀 값 쓰기(`NodePropertyWriter`)가 struct와 enum 필드를 쓰지 않기 때문이다. `SoundPinValue`와 같은 모양이다.

에셋의 `parameters`는 문서처럼 편집 자료(`EditorOnly`)다. 게임은 프로그램에 들어 있는 파라미터만 읽는다. 같은 것이 두 곳에 있어 어긋나는 일을 막는다.

실행 중의 값 `AnimationValueSlot`은 타입을 갖지 않는 12바이트다. 타입은 프로그램이 알고 로드할 때 확인한다. `Name`은 `id`와 `number`만 넣는다. 한 `NamePool` 안에서는 `Name`의 비교와 결과가 같다. 다른 pool의 `Name`은 값을 줄 때 거부한다.

수는 `float`다. 파라미터, 블렌드의 축, 가중이 모두 `float`이고, 월드 위치를 다루지 않는다. 중간 계산은 `double`로 할 수 있다.

**프로그램을 올리는 길.**

- 프로그램의 byte는 에셋의 `program` 배열에 바로 둔다. 큰 그래프도 수십 KB라 bulk로 나누어 따로 읽을 까닭이 없고, 패키지를 읽으면 바로 쓸 수 있다. 상한은 1,048,576 byte이고 넘으면 컴파일이 `ProgramTooLarge`로 실패한다.
- `ReadAnimationGraphData(registry, access, graph, nodes)`가 그 byte와 참조한 에셋에서 `AnimationGraphData`를 만든다. 만든 뒤 바꾸지 않으므로 여러 캐릭터와 작업 스레드가 함께 읽는다. 에셋은 마지막에 만든 것을 기억해 두고, byte와 노드 등록표의 번호와 커브의 내용이 같으면 그것을 준다. 커브만 바뀌었으면 프로그램은 다시 읽지 않는다.
- `AnimationGraphData`는 프로그램, 설정, 커브의 사본을 갖는다. `FloatCurveAsset`은 소유 스레드에서만 읽을 수 있기 때문이다. 클립과 블렌드의 재생 자료는 AG2에서 더한다. 커브 에셋이 바뀌면 다시 만든다. 컴포지션이 자기 자료를 다시 만드는 때와 같다.
- 쿠킹하지 않은 편집기에서는 저장 전 처리가 `SyncAnimationGraphReferences`로 배열을 맞추고 `UpdateAnimationGraphProgram`으로 컴파일해 `program`을 써 둔다. 컴파일이 실패하면 `program`을 비우고 저장한다. 빈 그래프를 재생하면 `NotReady`다.
- 배열을 맞추다가 배열이 바뀌면 `program`을 비운다. 프로그램은 배열의 번호로 에셋을 가리킨다.

## 13.3 노드의 등록

노드 종류의 원본은 실행 모듈의 `AnimationNodeRegistry` 하나다. 도구 모듈이 그 내용으로 `NodeTypeRegistry`에 문서 노드를 등록한다. 핀을 두 곳에 적지 않는다.

| `AnimationNodeType`의 필드 | 내용 |
|---|---|
| `key`, `version` | `Animation.Add.Float` 같은 이름과 번호 |
| `kind` | `Parameter`, `Constant`, `Value`, `Pose`, `SavePose`, `UsePose`, `Output`. `Value`와 `Pose`만 게임 모듈이 등록할 수 있다. 나머지는 컴파일러가 따로 다룬다 |
| `pins` | 이름, 타입, 방향, 입력의 기본값, 고급 핀인지. pose 입력은 늘 이어야 하고 값 입력은 잇지 않아도 된다 |
| `describePins` | 속성에 따라 핀이 달라지는 종류의 함수. `pins` 뒤에 더한다. 없을 수 있다 |
| `properties` | 속성 struct의 schema. 없을 수 있다 |
| `migrate` | 옛 버전의 노드를 옮기는 함수(NodeGraph의 `MigrateFn`). 버전이 1보다 크면 있어야 한다 |
| `settingsSize`, `settingsAlign`, `readSettings` | 속성을 설정으로 바꾸는 함수 |
| `collectReferences` | 속성이 가리키는 에셋을 알리는 함수. 에셋을 쓰지 않으면 비운다 |
| `poseRule` | pose 노드의 결과가 입력과 에셋에서 어떻게 정해지는지: `Pose`, `AnyAdditive`, `Asset`, `SameAsInputs`, `ApplyAdditive`, `MakeLocalAdditive`, `MakeMeshAdditive`(13.7절) |
| `evaluate` | 값 노드의 계산 함수. `Value`에는 꼭 있어야 한다 |
| `valueStateSize`, `valueStateAlign` | 값 노드가 인스턴스마다 갖는 상태의 크기(14.3절) |
| `pose` | pose 노드의 함수와 상태의 크기(14.3절) |
| `placement` | 놓을 수 있는 곳: 어디나, pose 입력에만, 조건에만. AG1의 노드는 모두 어디나다 |
| `displayName`, `category`, `tooltip` | 영어 |

값 노드의 함수는 처음부터 아래 모양이다. 게임 모듈이 쓰는 공개 API라 나중에 바꾸기 어렵다.

```cpp
using AnimationValueFn = void (*)(AnimationValueContext& context, const void* settings,
                                  Span<const AnimationValueSlot> inputs,
                                  Span<AnimationValueSlot> outputs) noexcept;
```

`AnimationValueContext`는 커브 표와 잘못된 계산을 적는 자리를 준다. 진행 시간, 노드의 상태, 앞서 계산한 갱신 번호(AG2), 상태 기계와 동기 그룹의 값(AG4, AG6), 전이 요청(AG5)은 그 단계에서 함수로 더한다. 함수의 모양은 그대로다.

**속성과 버전.**

- 속성은 문서에 있던 Record를 그대로 프로그램에 넣고, 로드할 때 `readSettings`가 읽는다. 엔진 노드와 게임 노드가 같은 길을 쓴다.
- 실행 중의 Record 읽기는 struct의 migration을 돌리지 않는다. 그래서 **지금 버전의 Record만 받는다.** 속성 struct의 버전을 올리면 노드의 `version`도 올리고, `migrate`가 Record를 지금 버전으로 다시 쓴다. 기본값을 바꾸는 것도 버전을 올리는 변경이다. 적히지 않은 칸은 기본값으로 읽히기 때문이다.
- 컴파일러와 로드는 노드의 버전이나 Record의 버전이 지금과 다르면 거부한다. 쿠킹은 문서의 사본을 먼저 옮긴다(13.10절).

**`readSettings`의 문맥.** `AnimationSettingsReader`가 속성 읽기(`NodePropertyReader`), 참조 표에서 번호 찾기, `NamePool`, 자료가 갖는 메모리를 준다. 설정은 소멸자가 없는 struct이고, 길이가 변하는 것은 그 메모리를 가리키는 `Span`으로 둔다. 속성은 에셋을 `Guid`로 적고, 설정은 참조 표의 번호를 갖는다. 표에 없으면 실패다.

**등록의 수명.**

- 등록은 키의 중복, 빈 이름, 겹치는 핀 이름, 종류에 맞지 않는 필드를 거부한다.
- 등록과 해제는 게임 스레드에서 한다. 등록표는 바뀔 때마다 `Revision()`이 오른다. 도구의 등록(`AnimationGraphCatalog`)은 쓰기 전에 이 번호를 보고 다르면 다시 맞춘다.
- 서술이 가리키는 핀과 글자는 모듈의 정적 자료다. `AnimationGraphData`는 서술의 사본과 `ModuleLease`를 갖는다. 모듈을 내리려면 그 모듈의 노드를 쓰는 자료가 먼저 없어져야 한다. 자료는 게임 스레드에서 만들고 놓는다. 작업 스레드는 인스턴스가 쥔 것을 빌려 읽기만 한다.
- 쿠킹하는 동안에는 등록을 바꾸지 않는다. 모듈을 모두 올린 뒤 쿠킹을 시작한다.

**속성에 따라 달라지는 핀.** NodeGraph의 `DynamicPinsFn`은 문서만 받으므로 어느 `AnimationNodeType`인지 알 수 없다. `NodeTypeDescriptor`에 `const void* dynamicPinsContext`를 더하고 `DynamicPinsInput`으로 넘긴다(NodeGraph 개정 70). 로드의 검사도 `describePins`로 같은 핀을 구한다. AG1의 엔진 노드는 핀이 고정이고, 시험용 노드가 이 길을 확인한다. 하위 그래프를 갖는 노드의 역할과 capability는 AG4에서 서술에 더한다.

## 13.4 값 노드

타입마다 종류를 따로 둔다. 핀이 고정되어 서술이 단순하다. 메뉴에는 `Add (Float)`처럼 보인다.

| 종류 | 타입 | 규칙 |
|---|---|---|
| `Parameter` | 여섯 모두 | 속성에 이름을 적는다. 명령을 만들지 않고 파라미터의 자리를 그대로 준다 |
| `Constant` | 여섯 모두 | 속성은 `AnimationGraphValue`다. 명령을 만들지 않고 상수 표의 자리가 된다 |
| `Add`, `Subtract`, `Multiply`, `Divide` | `Int`, `Float`, `Vec2`, `Vec3` | 벡터는 성분끼리. 정수의 넘침은 2의 보수로 감는다 |
| `Scale` | `Vec2`, `Vec3` | 벡터와 수의 곱 |
| `Min`, `Max`, `Clamp` | `Int`, `Float` | `Clamp`는 `Max(Min(값, 최대), 최소)`다. 최소가 더 크면 최소가 나온다(UE와 같다) |
| `MapRange` | `Float` | 속성 `clamp`(기본 참). 들어오는 범위의 폭이 0에 가까우면(1e-8 이하) 값이 최대 이상일 때 1, 아니면 0을 비율로 쓴다(UE `GetRangePct`) |
| `Abs` | `Int`, `Float` | `Int`의 최솟값은 그대로 최솟값이다 |
| `Length` | `Vec2`, `Vec3` | `double`로 계산한다 |
| `Make`, `Break` | `Vec2`, `Vec3` | |
| `Less`, `LessEqual`, `Greater`, `GreaterEqual` | `Int`, `Float` | |
| `Equal`, `NotEqual` | `Bool`, `Int`, `Float`, `Name` | `Float`도 정확히 비교한다. `Name`은 대소문자를 구별하지 않는다 |
| `And`, `Or`, `Not` | `Bool` | 두 입력을 모두 계산한다. 부작용이 없어 결과가 같다 |
| `Select` | 여섯 모두 | 핀은 `Condition`, `True`, `False`. 두 값을 모두 계산하고 고른다 |
| `Truncate`, `Floor`, `Round` | `Float` → `Int` | `int32` 밖이면 가까운 끝값. `Round`는 `double`에서 0.5를 더해 내린다(UE `RoundToInt`) |
| `Curve` | `Float` | 속성의 `FloatCurveAsset`을 입력 값에서 읽는다. 범위 밖은 커브의 바깥 규칙을 따른다 |
| `Convert` | `Bool` → `Int`, `Bool` → `Float`, `Int` → `Float` | 핀을 이을 때 저절로 들어간다. 참은 1이다 |

`Float`에서 `Int`로 가는 연결은 저절로 바꾸지 않는다. 버리는 방법을 사람이 골라야 하기 때문이다.

**잘못된 계산.** 0으로 나누면 0이다. 벡터는 나누는 쪽의 성분이 하나라도 0이면 결과 전체가 0이다(UE `Divide_VectorVector`). 정수의 최솟값을 −1로 나누면 최솟값이 나온다. 결과가 유한하지 않으면 그 성분을 0으로 바꾼다. 계산 함수는 문맥에 표시만 하고 로그는 남기지 않는다. 인스턴스를 가진 쪽(AG3)이 표시를 모아 인스턴스마다 한 번 경고한다. 그래서 계산 함수는 어느 스레드에서도 돌 수 있다.

## 13.5 pose 노드의 핀과 속성

굵은 핀은 꼭 이어야 한다. 값 핀은 잇지 않으면 핀에 적은 값을 쓴다.

| 종류 | pose 핀 | 값 핀(기본값) | 속성 |
|---|---|---|---|
| `Output` | 입력 **`Result`** | | |
| `ReferencePose` | 출력 `Pose` | | |
| `AdditiveIdentity` | 출력 `Pose` | | |
| `Clip` | 출력 `Pose` | `Rate` Float(1), `Start` Float(0, 초) | `clip`, `loop`(참), `resetOnRelevant`(거짓) |
| `Blend` | 출력 `Pose` | `X` Float(0), `Y` Float(0), `Rate` Float(1), `Start` Float(0, 0–1) | `blend`, `loop`(참), `resetOnRelevant`(거짓) |
| `TwoWayBlend` | 입력 **`A`**, **`B`**, 출력 `Pose` | `Weight` Float(0). 0이면 `A`, 1이면 `B` | |
| `ApplyAdditive` | 입력 **`Base`**, **`Additive`**, 출력 `Pose` | `Weight` Float(1) | |
| `SavePose` | 입력 **`Pose`** | | `name` |
| `UsePose` | 출력 `Pose` | | `name` |

- 블렌드의 축이 하나인데 `Y`를 이으면 경고한다(`BlendAxisUnused`). 핀의 수를 에셋에 따라 바꾸지는 않는다. 핀을 구하는 함수는 문서만 볼 수 있기 때문이다.
- 가중에 참·거짓과 애니메이션 커브를 주는 것(4.4절)은 AG2에서 속성으로 더한다. 동기 그룹은 AG6에서 더한다. 노드의 버전은 올리지 않는다. 문서를 만들고 저장하는 편집기가 아직 없어 옮길 문서가 없다.
- `ReferencePose`와 `AdditiveIdentity`를 뺀 노드의 실행 규칙은 5장과 8장에 있다.

## 13.6 프로그램의 값

값 자리의 위 두 bit가 어느 표인지 정한다.

| 표 | 쓰는 때 |
|---|---|
| 파라미터 | 갱신 시작에 복사 |
| 상수 | 로드할 때. 바뀌지 않는다 |
| 계산 결과 | 명령이 쓴다 |

명령 하나는 노드 종류, 입력의 값 자리들, 설정이다. 결과의 자리는 적지 않는다. 앞 명령들의 출력 수를 더하면 나온다. 명령은 입력을 만드는 명령보다 뒤에 있다.

값을 쓰는 곳(pose 노드, AG4의 조건)마다 필요 목록을 갖는다. 실행기는 이 목록만 돌므로 갱신하지 않는 가지의 값은 계산되지 않는다.

- pose 노드의 목록을 돌 때는 명령마다 마지막으로 계산한 갱신 번호를 보고, 이번 갱신에 이미 계산했으면 건너뛴다(4.3절 — 갱신마다 한 번).
- 조건의 목록을 돌 때는 번호를 보지 않고 모두 다시 계산한다. 조건 그래프의 명령은 그 조건 그래프만 쓴다. 별칭에서 나온 전이 여럿이 조건 하나를 함께 써도 볼 때마다 새로 계산하므로 문제가 없다.

긴 계산을 여러 pose 노드가 함께 쓰면 필요 목록마다 같은 명령이 적힌다. 필요 목록의 합에 상한(262,144)을 두고, 넘으면 컴파일 오류다. 번호 하나가 4 byte라 프로그램의 크기 상한(13.2절)과 맞춘 값이다.

`AnimationValueEvaluator`가 이 목록을 돈다. 계산 결과의 칸과 갱신 번호를 갖고, 만들 때만 할당한다. AG2의 인스턴스가 이것을 하나 갖는다.

## 13.7 컴파일 순서

1. 문서의 도메인과 불변식을 확인한다. 불변식을 어긴 문서는 여기서 멈춘다.
2. 접힌 그래프를 편다(`FlattenCollapsedGraphs`). 주 그래프를 펴지 못해도 나머지 그래프까지 보고 문제를 모두 알린다. 접힌 노드와 재경유만 지나는 고리(`Loop`)는 지나는 노드 모두에 `Cycle`이고, 나머지 문제는 `CollapsedInvalid`다([NodeGraph](../NodeGraph/10-NodeRegistration.ko.md) 10.1절 개정 93).
3. 출력 노드를 찾는다. 없거나 둘이면 오류다. 저장 노드 전부의 버전, 속성, 이름, 이름의 겹침도 여기서 본다. 이어지지 않은 저장 노드도 본다. 읽기 노드가 이름으로 찾아가려면 먼저 알아야 하기 때문이다.
4. 출력에서 입력을 따라 내려가며 쓰는 노드를 모은다. 노드에 닿으면 종류, 버전, 속성을 확인하고, 틀렸으면 진단하고 그 아래로 가지 않는다. 재경유 노드는 지나간다. 읽기 노드는 같은 이름의 저장 노드로 이어진 것으로 본다. 여기서 닿지 않은 노드는 검사하지도 넣지도 않는다.
5. 순환을 찾아 고리 위의 노드 모두에 알린다. 저장한 pose를 거친 순환은 코드가 다르다.
6. 모은 노드의 핀 값, 타입, 필수 입력, 파라미터, 에셋을 확인한다.
7. 저장하지 않은 pose를 두 곳 이상에서 쓰는지 본다.
8. pose 노드의 순서를 정한다.
9. 그 순서를 거꾸로 돌며 pose의 가산 여부를 정하고 확인한다.
10. 표를 만든다.
11. 만든 byte를 로드와 같은 함수로 다시 읽는다. 실패하면 컴파일러의 결함이므로 `InternalError` 진단을 낸다.

오류를 하나 찾아도 같은 단계 안에서는 끝까지 보고 모두 알린다. 단계 사이에서는 오류가 있으면 멈춘다.

**재경유.** 사슬의 끝이 비어 있으면 재경유 노드에 남은 기본값, 받는 핀에 적은 값, 서술의 기본값 순서로 찾아 쓴다. 접힌 그래프를 펴면 경계의 기본값이 재경유 노드로 간다. 재경유로만 이어진 필수 입력이 비어 있으면 `MissingPoseInput`의 글에 이어진 끝이 비었다고 적는다. 화면에서는 이어진 것처럼 보이기 때문이다. 사슬의 끝은 한 번만 찾아 지나온 재경유에 모두 적어 둔다.

**순서.** 출력에서 시작해 핀을 **거꾸로** 방문하는 깊이 우선으로 내려간 뒤, 늦게 끝난 노드부터 놓는다. 그러면 위의 노드가 아래의 노드보다 앞이고, 같은 노드의 입력은 핀 순서대로 놓이고, 저장한 pose는 그것을 읽는 노드가 모두 앞에 온다. 값 명령은 핀을 순서대로 방문해 먼저 끝난 것부터 놓는다. 입력이 앞에 온다.

노드의 id나 문서 안의 순서는 쓰지 않는다. 이어진 모양과 속성의 byte가 같은 문서는 같은 프로그램이 된다. 재귀하지 않고 쌓아 두는 배열로 돈다. 긴 사슬이 스택을 넘치지 않게 하기 위해서다.

AG2의 실행기도 재귀하지 않는다. 갱신은 pose 노드의 표를 앞에서 뒤로, 평가는 뒤에서 앞으로 한 번 훑는다. 저장한 가지를 읽는 노드 뒤에 갱신하는 규칙(8.4절)과 동기 그룹에서 먼저 갱신한 재생을 정하는 순서(7.1절)가 이 표에서 나온다.

**가산 여부.** pose마다 보통 자세인지 가산인지 정해진다. 가산에는 로컬 공간과 메시 공간이 있다.

| 노드 | 입력 | 결과 |
|---|---|---|
| `ReferencePose` | | 보통 |
| `AdditiveIdentity` | | 어느 공간과도 맞는 가산 |
| `Clip`, `Blend` | | 에셋을 따른다 |
| `TwoWayBlend`, `MultiBlend`, 고르기 | 모두 공간까지 같아야 한다 | 입력과 같다 |
| `ClipSample`, `BlendSample` | | 에셋을 따른다 |
| `LayeredBlend` | 모두 보통 | 보통 |
| `MakeAdditive`, `MakeMeshAdditive` | 둘 다 보통 | 로컬 가산, 메시 가산 |
| `ApplyAdditive` | `Base`는 보통, `Additive`는 가산 | 보통 |
| `SavePose`, `UsePose` | | 입력과 같다 |
| `Output` | 보통 | |

결과는 `AnimationPoseSpace`로 적는다: `Pose` 0, `LocalAdditive` 1, `MeshAdditive` 2, `AnyAdditive` 3. 표의 규칙은 `ResolveAnimationPoseSpace` 하나에 있고 컴파일러와 로드가 함께 쓴다.

- 움직임 없음끼리만 섞으면 결과도 `AnyAdditive`다. 어느 공간으로 더해도 결과가 같으므로 실행기는 로컬로 다룬다.
- 오류가 난 노드의 결과는 "모름"이고, 위의 노드에서 다시 오류를 내지 않는다.
- 결과는 pose 노드의 표에 적는다. 로드할 때 위 표와 맞는지 다시 본다.
- 클립과 블렌드가 가산인지, 블렌드의 축이 몇 개인지, 스켈레톤이 그래프와 같은지는 에셋을 읽어야 안다. 컴파일러는 에셋을 열지 않는다. 부르는 쪽이 참조 표와 함께 에셋마다 알려 준다. 에셋이 바뀌면 그래프를 다시 쿠킹해야 하므로 클립과 블렌드를 Build 의존으로 알린다.
- 편집기에서 클립의 가산 종류를 바꾸고 그래프를 다시 컴파일하지 않았으면 프로그램과 에셋이 어긋난다. AG2에서 `ReadAnimationGraphData`가 클립의 재생 자료를 읽을 때 이것을 보고 `InvalidArgument`로 거부한다. AG1은 아직 pose를 만들지 않으므로 보지 않는다.

## 13.8 연결 판정

- 같은 타입은 잇는다. 입력이 차 있으면 바꿔 잇는다.
- 13.4절의 `Convert`가 있는 타입은 변환 노드를 넣어 잇는다. 입력이 차 있으면 기존 간선을 끊고 바꿔 잇는다(UE와 같다. NodeGraph 개정 82).
- 순환이 되면 거부한다. 저장과 읽기를 거친 순환은 연결할 때 보지 않고 컴파일에서 알린다.
- pose 출력은 한 곳에만 잇는다. 출력이 차 있으면 `MakeReplacingOutput`, 입력도 차 있으면 `MakeReplacingBoth`다. UE의 애니메이션 그래프와 같다.
- 재경유 핀에는 타입이 없다. 위와 아래로 재경유를 따라가 나르는 타입을 구해 판정한다. pose를 나르게 될 재경유의 출력이 이미 둘 이상이면 거부한다.
- 값 편집기는 `Bool`, `Int`, `Float`, `Name`, 벡터에 있다. pose 핀에는 없다.

편집기를 거치지 않은 문서는 이 규칙을 어길 수 있다. 컴파일러가 재경유를 지나 실제로 닿은 소비자의 수를 다시 센다. 결과에 이어지지 않은 소비자는 세지 않는다.

## 13.9 프로그램 형식

byte는 little-endian이고 `RAGP`와 형식 번호로 시작한다. 이름은 글자로 적는다. 다른 칸에서 구할 수 있는 값은 적지 않는다.

| 차례 | 내용 |
|---|---|
| 노드 종류 | 키, 버전. 처음 나온 순서 |
| 참조 | 종류(클립, 블렌드, 커브)와 `Guid`. 에셋의 배열과 같은 순서 |
| 파라미터 | 이름, 타입, 기본값 |
| 상수 | 타입, 값. bit가 같은 값은 한 번만 |
| 명령 | 종류 번호, 입력의 수와 값 자리, 속성 Record |
| 필요 목록 | 명령 번호들 |
| pose 노드 | 종류 번호, pose 입력의 수와 번호, 값 입력의 수와 자리, 필요 목록의 범위, 가산 여부, 속성 Record |

읽기는 두 단계다. `ReadAnimationProgramTables`가 byte의 모양만 보고 표를 만들고, `LinkAnimationProgram`이 등록표와 맞춰 보고 설정을 읽는다. `LoadAnimationProgram`이 둘을 이어 부른다. 컴파일러의 마지막 확인도 이것이다.

첫 pose 노드가 출력이다. 저장한 pose와 읽는 노드의 짝은 읽기 노드의 pose 입력으로 적는다.

**로드가 확인하는 것.** 실행기는 확인하지 않고 표를 읽는다. 그래서 아래를 모두 로드에서 막는다.

- 개수는 남은 byte로 담을 수 있는지 먼저 본다. 상한(13.11절)도 본다. 범위의 끝과 크기의 합은 넘침을 확인하며 더한다.
- 이름은 바른 UTF-8이고 비어 있지 않고 1,024 byte를 넘지 않는다. 노드 종류의 키도 같다. 파라미터의 이름과 참조의 `Guid`는 겹치지 않는다. `Guid`는 0이 아니다. 수는 유한하다.
- 명령의 종류는 `Value`, pose 표의 종류는 `Pose`, `SavePose`, `UsePose`, `Output`이다. `Output`은 첫 노드 하나다.
- 핀의 수와 타입이 노드 종류와 같다. 값 자리는 표 안에 있고 타입이 맞고, 쓰지 않는 bit 조합이 아니다. 명령의 입력은 앞 명령의 결과만 가리킨다.
- 필요 목록은 번호가 커지는 순서이고 겹치지 않는다. 목록에 든 명령의 입력과 pose 노드의 값 입력을 만드는 명령이 그 목록에 있다.
- pose 입력은 자기보다 뒤의 노드를 가리킨다. `SavePose`는 `UsePose`만, 하나 이상이 가리킨다. 다른 노드는 정확히 하나가 가리킨다.
- 가산 여부가 13.7절의 표와 맞는다.

| 경우 | 오류 |
|---|---|
| 위의 확인에 걸림, 앞 글자가 다름, 잘림, 남는 byte, 읽을 수 없는 속성 | `CorruptData` |
| 형식 번호, 노드 종류의 버전, 속성의 버전이 다름 | `Unsupported` |
| 등록되지 않은 노드 종류 | `Unsupported`. 키를 로그로 알린다 |
| 에셋 배열의 수나 `Guid`가 참조 표와 다름 | `InvalidArgument` |
| 배열의 원소가 비었음(에셋이 없음) | `NotFound` |

## 13.10 쿠킹과 참조 배열

참조 배열은 SoundGraph와 같은 방법이다. 문서는 `Guid`로 적고, 에셋의 배열은 문서에서 나오는 값이다.

- `CollectAnimationGraphReferences`가 문서의 모든 노드에서 에셋을 모은다. 결과에 이어지지 않은 노드의 것도 넣는다. 저장했다가 다시 이을 때 에셋이 이미 있어야 하기 때문이다. 대신 그 에셋도 게임 패키지에 들어간다. id 순이고 겹치지 않는다.
- 편집기는 저장하기 전에 `SyncAnimationGraphReferences`로 배열을 맞춘다. 없는 에셋과 형식이 다른 에셋은 넣지 않고, 빈 원소와 겹친 원소는 뺀다. 그런 에셋을 고른 노드는 컴파일이 진단한다. 모르는 종류나 옛 버전의 노드가 하나라도 있으면 배열에 더하기만 하고 빼지 않는다. 게임 모듈 없이 열어 저장했을 때 그 노드의 에셋을 잃지 않기 위해서다.

쿠킹 처리기는 아래 순서로 한다.

1. 옛 버전의 노드가 있으면 문서의 사본에 `MigrateGraphDocument`를 돌린다. 옮기지 못한 노드는 진단이 된다. 원본은 바꾸지 않는다. 이 함수는 문서와 짝이 맞는 배치를 받는데, 저장된 배치 대신 문서의 모양만 담은 배치를 만들어 준다. 배치의 흠 때문에 컴파일이 실패하지 않는다.
2. 컴파일한다. 결과가 쓰는 에셋이 배열에서 빠졌거나 배열에 빈 원소가 있으면 `AnimationGraphReferencesOutOfSync`이고 빠진 에셋을 `related`에 적는다. 다시 저장하면 고쳐진다. 색인에 없는 에셋은 다시 저장해도 들어가지 않으므로 여기에 넣지 않는다. 그 밖에는 `AnimationGraphCompileFailed`다. 세부 칸에 첫 오류의 코드를 넣는다. 첫 오류가 다른 것이어도 `UnresolvedAsset`이 하나라도 있으면 배열을 확인한다. 이어지지 않은 노드가 쓰는 에셋이 배열에 없는 것은 알리지 않는다. 결과에 영향이 없다. 스켈레톤이 비었으면 `AnimationGraphNoSkeleton`이다.
3. 프로그램을 잠시 에셋에 넣어 쿠킹 패키지를 쓰고, 편집한 에셋의 값은 되돌린다.

참조한 클립이나 블렌드의 스켈레톤이 그래프와 다르면 컴파일 오류 `SkeletonMismatch`다(3.1절). 결과에 이어지지 않은 노드의 것도 확인한다(19.3절).

**다시 쿠킹하는 때.** 처리기의 버전 Guid는 형식 번호나 컴파일 규칙을 바꿀 때 손으로 올린다. 게임 모듈의 노드는 거기에 넣을 수 없다. 그래서 `WriteSettingsKey`가 등록된 노드 전부의 키, 노드 버전, 속성 struct의 id와 버전을 키 순으로 쓴다. 노드의 버전을 올리면 모든 그래프가 다시 쿠킹된다. 컴파일이 빨라서 노드마다 나누지 않는다.

## 13.11 진단 코드

`AnimationGraphDiagnosticCode`는 1000부터 시작한다.

| 코드 | 뜻 |
|---|---|
| `WrongDomain`, `CollapsedInvalid` | 문서가 이 도메인이 아님, 접힌 그래프를 펼 수 없음 |
| `UnknownNodeType`, `NodeVersionMismatch`, `NodeNotAllowed` | 모르는 종류, 다른 버전, 이 자리에 둘 수 없는 종류 |
| `MissingOutput`, `DuplicateOutput` | 출력이 없음, 둘 이상. 상태 기계의 입구와 조건의 결과도 이 코드다. 진단의 그래프로 가린다 |
| `MissingPoseInput`, `PoseOutputShared` | 필수 pose가 이어지지 않음, pose 출력이 두 곳에 이어짐 |
| `Cycle`, `SavedPoseCycle` | 순환, 저장한 pose를 거친 순환 |
| `InvalidProperties`, `InvalidPinValue`, `TypeMismatch`, `RetainedPinConnected` | 속성, 핀 값, 타입, 사라진 핀에 남은 간선 |
| `UnknownParameter`, `ParameterTypeMismatch` | 에셋에 없는 파라미터, 타입이 다름 |
| `InvalidParameter`, `DuplicateParameter`, `TooManyParameters` | 빈 이름이나 유한하지 않은 기본값, 겹치는 이름, 1,024개를 넘음 |
| `UnresolvedAsset` | 에셋을 고르지 않았거나 참조 배열에 없음 |
| `EmptySavedPoseName`, `DuplicateSavedPose`, `UnknownSavedPose` | 저장한 pose의 이름 |
| `AdditiveMismatch` | 가산 여부가 맞지 않음 |
| `SkeletonMismatch` | 클립이나 블렌드의 스켈레톤이 그래프와 다름 |
| `BlendAxisUnused`(경고) | 축이 하나인 블렌드의 `Y`를 이음 |
| `ProgramTooLarge` | 노드 65,536개, 필요 목록의 상한, 프로그램의 크기 상한 가운데 하나를 넘음 |
| `InternalError` | 만든 프로그램을 다시 읽지 못함 |
| `EmptySlotName` | 슬롯을 고르지 않음 |
| `DuplicateSlot`(경고) | 같은 그래프에 같은 슬롯을 쓰는 노드가 또 있음. 다른 상태의 것은 세지 않는다 |
| `StateToItself`, `TransitionToTransition` | 핀을 이을 때만 쓴다: 상태를 자기 자신에게, 전이나 입구를 전이에 이음 |
| `MissingSubgraph` | 상태 기계, 상태, 전이, 분기점에 하위 그래프가 없음 |
| `EmptyName`, `DuplicateName` | 상태 기계, 상태, 분기점, 전이 요청의 이름. 동기 그룹과 마커의 이름은 빈 것만 본다 |
| `MissingState`, `EntryNotConnected` | 상태가 없음, 입구가 상태나 분기점 하나에 이어지지 않음 |
| `TransitionNotConnected`, `AliasNotSingle` | 전이의 끝이 없거나 둘, 상태 하나를 가리키지 않는 별칭으로 감 |
| `AutomaticFromJunction` | 분기점에서 나가는 자동 전이 |
| `SavedPoseOutOfReach` | 다른 상태에 저장한 pose를 읽음 |
| `UnknownStateMachine`, `UnknownState` | 상태 값 노드가 가리키는 것이 없음 |
| `UnreachableState`, `BlockedTransition`, `ConditionNotConnected`, `AutomaticWithoutPlayer`, `AliasIncomplete`, `EntryMayBlock`(모두 경고) | 16.5절의 경고 여섯 |
| `UnknownSyncGroup`(경고) | 전이의 `requiredSyncGroup`이나 값 노드의 그룹에 들어가는 재생이 이 그래프에 없음. 입력 pose나 부르는 노드가 있으면 내지 않는다 |

상태 기계의 코드는 16.5절에서 설명한다.

**노드 여럿이 만드는 문제는 관련된 노드 모두에 표시한다.** 컴파일하기 전에 문서의 노드를 id 순으로 정렬하고, id는 노드를 만들 때 임의로 정해진다. 뒤에 본 노드에만 표시하면 같은 순서로 같은 그래프를 만들어도 표시되는 노드가 달라진다. 어느 하나가 잘못이라고 정할 근거도 없다. 사운드 그래프도 같은 규칙이다(AudioSystem 3.68절).

| 코드 | 표시하는 노드 |
|---|---|
| `DuplicateOutput` | 그 그래프의 결과 노드 모두 |
| `DuplicateSavedPose`, `DuplicateInputPose`, `DuplicateCall`, `DuplicateName` | 이름이 같은 노드 모두. 파라미터와 이름이 겹친 입력 pose는 그 노드 하나다 |
| `DuplicateSlot` | 같은 그래프에서 같은 슬롯을 쓰는 노드 모두 |
| `Cycle`, `SavedPoseCycle` | 고리 위의 노드 모두. 고리에 이어지기만 한 노드에는 표시하지 않는다. 노드 사이에 낀 재경유에도 표시하지 않는다. 계산하는 노드가 없는 고리는 그 재경유와 접힌 노드 모두다(13.7절 2단계) |

노드마다 같은 문제는 한 번만 낸다. 고리는 공용 `algo::ForEachStrongComponent`로 찾으므로, 노드를 나눠 쓰는 고리가 여럿이어도 빠지는 노드가 없다. 고리에 저장한 pose를 읽는 노드가 있으면 고리의 노드 모두가 `SavedPoseCycle`이다.

이름이 1,024 byte를 넘으면 프로그램에 적을 수 없다. 있는 곳에 따라 `InvalidParameter`, `InvalidPinValue`, `InvalidProperties`다.

`NodeVersionMismatch`는 옮기지 못한 옛 노드다. 빌드보다 새 노드, 다른 struct의 속성, 핀을 정할 수 없는 속성은 문서의 불변식(GI13)이 먼저 막으므로 공통 층의 번호로 알린다.

메모리나 이름 pool이 다 찬 것은 문서의 문제가 아니다. 진단하지 않고 그 오류를 그대로 돌려준다. 저장된 길이나 개수가 상한을 넘은 것은 자료가 틀린 것이다. 둘 다 `CapacityExceeded`이므로 이름을 만들다가 난 오류를 따로 기억해 가린다. 컴파일은 뒤의 것을 `InvalidProperties`로 알리고, 로드는 `CorruptData`로 거부한다.

파라미터의 진단에는 노드가 없다. 파라미터의 이름을 핀 칸에 넣고 번호를 글에 적는다.

도구의 등록이 실행 등록표보다 낡았으면 문서를 보지 않고 `NotReady`를 돌려준다. 문서의 문제가 아니므로 진단은 없다.

재생할 클립이나 블렌드를 고르지 않은 노드도 `UnresolvedAsset`이다.

## 13.12 파일

| 모듈 | 내용 |
|---|---|
| `AnimationGraph` | 에셋 `AnimationGraph.h`, `AnimationGraphValue.h`, `AnimationGraphParameter.h`, 노드 서술 `AnimationNodeType.h`, `AnimationNodePin.h`, `AnimationPoseSpace.h`, 등록표 `AnimationNodeRegistry.h`, 프로그램 `AnimationGraphProgram.h`, `AnimationProgramTables.h`, `AnimationProgramFormat.h`, `AnimationProgramLimits.h`, 재생 자료 `AnimationGraphData.h`, 값 계산 `AnimationValueEvaluator.h`, 노드 속성 struct, 엔진 노드의 등록 |
| `AnimationGraphTools` | `AnimationGraphCatalog.h`, `AnimationDocumentNodeRegistry.h`(편집기 밖에서 쓰는 문서 등록표), `AnimationGraphSchema.h`, `AnimationGraphCompiler.h`, `AnimationGraphAssetCompiler.h`, `AnimationGraphReferences.h`, `AnimationGraphCook.h`, `AnimationGraphTypeHooks.h`(Build 의존), 진단 코드 |
| `NodeGraph` | `dynamicPinsContext`(개정 70) |
| `AssetRuntime` | `AssetDiagnosticCode`의 새 값 셋 |

엔진 노드는 `RegisterBuiltInAnimationNodes`가 등록한다. 프로세스가 함께 쓰는 등록표 `EngineAnimationNodes()`는 처음 부를 때 이것을 불러 채운다. 게임 모듈과 쿠킹 도구가 엔진 객체 없이 같은 표를 쓴다. 시험은 자기 등록표를 만든다.

구현은 넷으로 나눈다. 각각 빌드할 수 있는 커밋이다.

1. NodeGraph 개정 70, 값과 등록표, 엔진 노드의 서술, 값 계산.
2. 프로그램, 형식, 로드, `AnimationGraphData`, 에셋.
3. 도구의 등록, 연결 판정, 컴파일러.
4. 참조 배열, 쿠킹, Build 의존.

## 13.13 시험

- 13.4절의 노드마다 손으로 구한 값과 끝값. 0으로 나누기, 한 성분만 0인 벡터 나누기, 최솟값 나누기와 절댓값, 유한하지 않은 결과의 표시, 뒤집힌 `Clamp`, `MapRange`의 자르기와 뒤집힌 범위와 폭 0, `Round`의 반과 0.49999997, 큰 벡터의 `Length`.
- 여러 곳에 이은 값은 한 갱신에 한 번 계산되고, 조건으로 돌리면 매번 계산된다. 시험용 노드가 부른 횟수를 센다. 쓰지 않는 가지의 노드는 한 번도 불리지 않는다.
- 진단 코드마다 그 코드만 나오는 문서 하나와 코드가 없는 바른 문서. `NodeNotAllowed`는 조건에만 놓는 시험용 노드로, `InternalError`는 설정을 처음 한 번만 읽는 시험용 노드로 본다. `CollapsedInvalid`는 시험이 없다. 불변식 검사가 같은 문서를 먼저 막아 거기까지 오는 문서를 만들 수 없다. 두 검사가 어긋났을 때를 위한 코드다. 재경유만으로 된 순환은 접힌 그래프를 편 뒤에 생기는 것으로 본다.
- 겹친 출력과 이름은 노드의 id 순서를 뒤집어도 같은 노드들에 표시된다. 셋이 겹치면 노드마다 하나다. 순환은 고리에 이어지기만 한 노드가 빠지고, 노드를 나눠 쓰는 고리 둘은 모든 노드가 표시된다.
- 노드의 id와 순서를 바꾼 문서의 프로그램이 byte까지 같다. 두 입력의 순서가 표의 순서와 같다. 저장한 pose가 읽는 노드 뒤에 온다.
- 노드 10,000개를 한 줄로 이은 값 사슬과 pose 사슬을 컴파일하고 로드한다.
- 형식: 왕복, 모든 길이에서 자른 byte, 로드가 확인하는 항목마다 어긴 프로그램, 칸마다 바꾼 번호, 다른 형식 번호, 큰 개수.
- 버전: 노드 버전이 다른 프로그램과 속성 버전이 다른 프로그램의 거부, 읽을 수 없는 속성, 참조 표에 없는 에셋을 쓰는 설정, 옛 노드가 든 문서의 쿠킹, 옮기지 못하는 노드.
- 에셋 저장과 로드, 쿠킹한 패키지에서 문서와 파라미터가 빠지는 것, 배열이 맞지 않을 때의 쿠킹 진단, 클립의 가산 종류나 노드의 버전을 바꾸면 다시 쿠킹되는 것.
- 배열: 원소의 순서가 바뀜, 빈 원소, 모르는 종류가 있는 문서의 맞춤.
- 게임 모듈의 노드: 등록하고, 문서에 쓰고, 컴파일해 계산한다. 속성에 따라 핀 수가 달라지는 노드도 같다. 등록을 풀면 도구의 등록이 따라 바뀌고 로드가 거부한다.
- 커브: 자료를 만든 뒤 에셋을 바꿔도 앞의 자료는 그대로다.
- 할당 위치마다 실패를 넣어 컴파일, 로드, 등록을 되풀이한다. 컴파일은 접힌 그래프, 재경유, 저장한 pose, 파라미터, 에셋, 설정, 달라지는 핀을 모두 쓰는 그래프로 한다.
- 연결 판정: 바꿔 잇기 셋(입력, 출력, 양쪽), 변환 노드, 재경유로 갈라진 자리에 pose를 잇기, 순환.
