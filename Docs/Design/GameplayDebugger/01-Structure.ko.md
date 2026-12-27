# 게임플레이 디버거 — 1. 범위·구조·단계

[목차](README.ko.md)

## 1.1 범위

게임을 하다가 키 하나(기본 `'`)를 누르면 화면 위에 글과 선이 뜬다. 보고 있는 Pawn 하나를 대상으로 잡고, 항목을 켜고 끄며 그 Pawn의 상태를 본다. 항목은 시스템마다 하나씩이다. 예를 들어 behavior tree 항목은 지금 도는 노드와 blackboard 값을 보인다.

UE 근거: `Engine/Source/Runtime/GameplayDebugger`(본체), `Runtime/AIModule/Private/GameplayDebugger`(AI 항목).

하지 않는 것:

- 시각 로그(UE Visual Logger)의 기록과 다시 보기. 별도 기능이다.
- 출시 빌드의 표시. `ROCKS_DEBUG_DRAWING`이 0이면 아무것도 하지 않는다.
- 게임을 바꾸는 명령. 치트는 각 시스템의 콘솔 명령이 맡는다.

## 1.2 구조

```text
항목(Ai, Abilities, Navigation …)
   │ Collect(문맥, 보고서)
   ▼
GameplayDebuggerSubsystem (World마다 하나, 플레이어마다 상태)
   │ DebugTextSource            │ DebugDrawSource
   ▼                            ▼
DebugTextSubsystem → 화면 글자   LineBatchSubsystem → 선과 면
```

- **항목**(`GameplayDebuggerCategory`)은 대상 Actor를 받아 보고서를 채운다. 그리지 않는다.
- **보고서**(`GameplayDebuggerReport`)는 글줄, 도형, 월드 글자의 목록이다. 값만 가지므로 서버에서 만들어 보낼 수 있다(GD7).
- **본체**(`GameplayDebuggerSubsystem`)는 World Subsystem이다. 대상, 켠 항목, 키를 맡고 항목을 부른다.
- **그리기**는 이미 있는 공급자 길을 쓴다. 화면은 [디버그 글자](../EngineRuntime/45-DebugText.ko.md) 45.4절, 선은 [내비게이션](../Navigation/09-DebugDrawing.ko.md) 9.3절이다. 그래서 `ui::ShowDebugTexts`를 부르는 호스트는 고칠 것이 없다.

모듈 `GameplayDebugger`(Runtime)는 `World`와 `Gameplay`에 기댄다. UI는 모른다. 전용 서버도 이 모듈을 쓴다. 항목은 그 시스템의 모듈이 가진다. 그 시스템이 `Gameplay`를 몰라야 하면 항목만 따로 모듈에 둔다(`AnimationDebug` — [4.1절](04-SystemCategories.ko.md)). `Ai`, `Abilities`가 `GameplayDebugger`에 기대고 거꾸로는 아니다.

## 1.3 항목

```cpp
class HealthCategory final : public GameplayDebuggerCategory {
    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override {
        context.world.With<HealthComponent>(…, [&](HealthComponent& health) noexcept {
            out.Line().Text("Health: ").Value(health.Current());
            out.AddCylinder(…, Color::Green());
        });
    }
};
```

모듈은 시작할 때 항목의 설명을 목록에 올린다. World Subsystem을 올리는 것과 같은 방식이다(`GameplayDebuggerCatalog`, `SubsystemCatalogOffer`).

| 설명의 칸 | 뜻 | UE |
|---|---|---|
| `name` | 화면, 명령, 사용자 설정에 쓰는 이름. 영어 글자, 숫자, 밑줄만 쓴다 | `CategoryName` |
| `slot` | 숫자 키 자리(0–99). 음수거나 다른 항목이 먼저 받았으면 빈 자리를 준다 | `SlotIdx` |
| `enabledByDefault` | 처음부터 켜짐 | `EGameplayDebuggerCategoryState` |
| `needsTarget` | 대상이 있을 때만 부르고 보인다(기본 참) | `bShowOnlyWithDebugActor` |
| `showsName` | 이름 줄을 보인다(기본 참) | `bShowCategoryName` |
| `intervalMilliseconds` | 다시 모으는 간격. 0이면 매 프레임 | `CollectDataInterval`(초) |
| `keys` | 항목이 켜져 있을 때 받는 키 | `BindKeyPress` |

항목 객체는 플레이어마다 하나다. 고른 줄, 펼침 같은 화면 상태를 객체가 가진다.

## 1.4 모으는 때

본체는 World Tick의 LateUpdate에서 켜진 플레이어마다 항목을 부르고 보고서를 가진다. 그리기 공급자는 가진 보고서를 옮기기만 한다.

- 글과 선이 같은 순간의 값이다. 글을 그리는 때와 선을 싣는 때가 달라도 어긋나지 않는다.
- 화면이 없는 서버와 시험에서도 같은 길이 돈다.
- World가 멈춰 있어도 모은다. 멈춘 채로 다른 대상을 골라 볼 수 있어야 한다.
- 간격이 있는 항목은 앞 보고서를 그대로 보인다. 대상이 바뀌면 간격과 관계없이 바로 다시 모은다(UE와 같다).

## 1.5 단계

| 단계 | 내용 | 기다리는 것 |
|---|---|---|
| GD1 | 화면 글자: 색이 섞인 줄, 단, 바탕, 가운데 맞춘 월드 글자(2장) | — |
| GD2 | 본체: 보고서, 항목, 목록, 대상, 키, 명령, 설정, 머리 줄(3장) | — |
| GD3 | AI 항목 넷: AI(경로 포함), behavior tree, perception, perception system | GD2 |
| GD4a | EQS: 끝난 질의의 기록, 시험의 설명, EQS 항목 | GD2 |
| GD4b | EQS 디버그 컴포넌트(`EqsDrawComponent`)와 시험용 Pawn | GD4a |
| GD5a | StateTree를 `BehaviorTree` 항목에 보인다([4장](04-SystemCategories.ko.md)) | GD3 |
| GD5b | 능력 항목 | GD2 |
| GD5c | Smart Object 항목 | GD2 |
| GD5d | navmesh 항목 | GD2 |
| GD6 | 자유 카메라와 게임 UI 숨기기([5장](05-CameraAndGameUi.ko.md)) | GD2 |
| GD7 | 서버의 보고서를 클라이언트로 보내기, 대상의 권한 표시(3.5절) | 네트워킹 |
| GD8 | 편집 화면에서 고른 Actor를 대상으로 보기 | Strata |

GD3과 GD4는 AI 런타임의 AI9다. AI9의 behavior tree 실행 기록은 디버거와 따로다([AiRuntime 17장](../AiRuntime/17-BehaviorTreeSteps.ko.md)).

## 1.6 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| GDD1 | 항목은 `Collect` 하나만 구현한다. UE의 `CollectData`(서버)와 `DrawData`(클라이언트)로 나누지 않는다 | UE의 항목은 같은 내용을 자료 묶음으로 한 번, 글로 한 번 쓴다. 보고서가 곧 보낼 값이면 한 번만 쓴다. 클라이언트에만 있는 값은 클라이언트에서 모으는 항목이 따로 낸다 |
| GDD2 | 글의 색은 `Text`, `Value` 같은 호출로 준다. UE의 `{yellow}` 표기를 쓰지 않는다 | Actor 이름에 중괄호가 있으면 글이 깨진다 |
| GDD3 | 화면과 선은 디버그 글자와 line batch의 공급자로 낸다. 전용 화면 Element를 만들지 않는다 | 호스트마다 이어 줄 것이 늘지 않는다. 내비게이션의 화면 줄과 같은 목록에 쌓이므로 겹치지도 않는다 |
| GDD4 | 본체는 World Subsystem이고, 켠 항목은 사용자 설정에 남긴다 | UE와 같다. 맵을 옮기면 디버거는 꺼지고 고른 항목은 남는다 |
| GDD5 | 디버거가 받는 키는 게임에 보이지 않는다 | UE의 키 바인딩도 입력을 소비한다. 숫자 키를 쓰는 게임에서 두 번 처리되지 않아야 한다 |

## 1.7 UE와 다른 점

1. 항목의 함수가 하나다(GDD1).
2. 머리 줄에 시각 로그 상태가 없다. 시각 로그가 없기 때문이다.
3. AI 머리 위의 아이콘은 그림이 아니라 글자 표시다. 디버그 글자에 그림이 없다.
4. 항목의 간격은 ms다.
