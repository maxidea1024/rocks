# 화면에 바로 그리기(ScreenCanvas)

설계일 2027-01-02, 개정 1(초안). 구현 전이다. 담당은 UI 세션이다.

게임 코드가 위젯을 만들지 않고 프레임마다 글자, 선, 상자, 그림을 플레이어의 화면에 바로 그리는 기능이다. 조준선, 표적 표시, 머리 위 이름, 드래그로 고르는 사각형, 시제품 HUD에 쓴다. UE의 `AHUD::DrawHUD`와 `UCanvas`에 대응한다. 글꼴 설계의 [FP5](Font/10-Stages.ko.md)가 이 문서다.

## 1. 지금 있는 것

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| 디버그 글자는 이미 화면에 뜬다. 목록은 World가, 그리기는 `DebugTextLayer`가 한다 | [EngineRuntime 45장](EngineRuntime/45-DebugText.ko.md) | UE의 `AddDebugText`, `ShowDebug`는 여기서 하지 않는다 |
| `PaintList`가 상자, 글리프, 꺾은선, 곡선, 단색 삼각형, 자르기, 회전을 받는다 | `UiCore/PaintList.h` | 그리기는 이 목록에 싣는다. 렌더러를 따로 만들지 않는다 |
| 삼각형 기록의 점에는 자리와 색만 있다. UV가 없다 | `UiCore/PaintPoint.h` | 그림을 입힌 삼각형은 `PaintList`와 `UiRender`를 넓혀야 한다(SC3) |
| 그림 상자에는 섞는 방법을 고르는 칸이 없다. 머티리얼은 자기 블렌드로 그려진다 | `PaintBox`, `UiMaterialTable.cpp` | 더하기, 곱하기 같은 섞기는 SC3에서 더한다 |
| 텍스처와 머티리얼 에셋은 `UiAssetBrushes`가 비동기로 읽어 UI 번호로 바꾼다 | `UiWorld/UiAssetBrushes.h` | 그릴 때 기다리지 않는다. 준비되기 전의 그림은 빠진다 |
| UI 글꼴 서비스는 미리 구운 글꼴(Prebaked)을 그리지 않는다 | `UiWorld/UiAssetFonts.h`, [Font 18.4절](Font/18-TextRender.ko.md) | Prebaked는 Font 모듈의 배치 함수로 사각형을 만든다(SC3) |
| 게임 화면을 가진 호스트는 World Tick 뒤, `GameViewportUi::Record` 전에 시점을 정하고 `ui::ShowDebugTexts`를 부른다 | `ScreenHost.cpp`의 `ShowGameDebugTexts`, `TryoutGameUi.cpp` | 그리기를 부를 자리가 바로 여기다 |
| 플레이어마다 layer가 있고 게임 UI를 숨기면 함께 숨는다 | `GameViewportUi::SetPlayerUiHidden` | UE `bShowHUD`의 자리다 |

## 2. 범위

| 한다 | 하지 않는다 |
|---|---|
| 글자, 선, 점선, 사각형(채움·테두리·점선), 다각형, 삼각형, 텍스처, 머티리얼, 아홉 조각 테두리 | `ShowDebug`와 디버그 대상 고르기. [게임플레이 디버거](GameplayDebugger/README.ko.md)가 한다 |
| 글자 크기 재기, 월드 자리와 화면 자리 바꾸기 | UE의 `HUD` Actor. 그리는 쪽은 아무 객체나 될 수 있다(SCD1) |
| 눌림 영역(UE hit box) | 통계 표시(`stat`) |
| render target 텍스처에 그리기(SC5) | 샘플 수가 1이 아닌 canvas(UE `UCanvasRenderTarget2D::SampleCount`). render target이 MSAA를 지원하지 않는다 |
| Sparks에서 쓰기(SC6) | |

## 3. 구조

```text
게임 코드(ScreenCanvasSource) ─ 프레임마다 DrawScreen(canvas)
        │
ScreenCanvasSubsystem(World) ─ 소스 목록, 차례
        │  호스트가 시점을 정한 뒤 플레이어마다
ScreenCanvasLayer(Element) ─ 플레이어 layer의 맨 아래, 기록을 PaintList로
```

새 플러그인 `Engine/Plugins/Runtime/ScreenCanvas`의 모듈 `ScreenCanvas`(Runtime, ClientOnly)에 둔다. 의존은 UiWorld, UiFramework, UiCore, TextLayout, World, Gameplay다. 전용 서버는 링크하지 않는다.

UiWorld에는 작은 연결 하나만 더한다.

- `ui::PlayerScreenDrawer`: `DrawPlayerScreen(GameViewportUi&, uint32 player, const WorldWidgetPlayerView&)`와 `ClearPlayerScreen(GameViewportUi&, uint32 player)` 둘을 가진 인터페이스다.
- `WorldWidgetSubsystem::AddScreenDrawer`·`RemoveScreenDrawer`로 등록한다.
- `ui::ShowPlayerScreens(world, viewport, shaper, font)`가 지금 호스트가 부르는 `ShowDebugTexts`를 부르고 이어서 등록한 drawer를 플레이어마다 부른다. 호스트 둘(Sandbox, Tryout)은 이 함수로 바꾼다. 다음에 화면 기능이 늘어도 호스트를 고치지 않는다.

레벨 편집 viewport에는 그리지 않는다. 게임이 돌지 않기 때문이다.

### 3.1 쓰는 모습

```cpp
class CrosshairSource final : public ScreenCanvasSource {
public:
    void DrawScreen(ScreenCanvas& canvas) noexcept override {
        const Vec2 center = canvas.Size() * 0.5f;
        canvas.DrawLine(center - Vec2(12, 0), center + Vec2(12, 0), LinearColor::White(), 2.0f);
        canvas.DrawLine(center - Vec2(0, 12), center + Vec2(0, 12), LinearColor::White(), 2.0f);

        const ScreenPoint name = canvas.Project(target_);
        if (name.inFront) {
            canvas.DrawText("Target", name.position, {.centerX = true, .shadow = true});
        }
    }
};

(void)world.GetSubsystem<ScreenCanvasSubsystem>()->AddSource(crosshair);
```

`ScreenCanvas`는 `DrawScreen` 안에서만 유효하다. 참조를 남기지 않는다. 밖에서 부를 길이 없도록 복사와 이동을 막고, 소스에 참조로만 준다. UE는 밖에서 부르면 경고하고 무시한다.

### 3.2 차례

- 소스는 `priority`가 작은 것부터, 같으면 등록한 차례로 부른다. 뒤에 그린 것이 위다.
- 부르는 동안 소스를 더하거나 빼면 다음 플레이어의 그리기부터 반영한다. 빠진 소스는 그 자리에서부터 불리지 않는다.
- 화면에서는 디버그 글자와 월드 위젯보다 위, 플레이어가 붙인 위젯보다 아래다. UE의 canvas도 Slate 위젯보다 아래다.
- World가 멈춰 있어도(pause) 불린다. UE와 같다.
- 시점이 없는 플레이어에게는 부르지 않고 화면을 비운다.

## 4. 좌표와 시점

- 단위는 **픽셀**이고 플레이어 화면의 왼쪽 위가 (0, 0)이다. UI 배율이 커져도 커지지 않는다(UE canvas와 같다). 기록할 때 UI 배율의 역수를 곱한다.
- `Size()`는 그 플레이어의 화면 크기다. 분할 화면이면 자기 몫이다. 화면 밖은 잘린다.
- `SafeArea()`는 기기의 안전 영역을 뺀 사각형이다. UE는 canvas 전체를 안전 영역 안으로 옮기고 `SizeX`를 줄인다. 그러면 화면 전체를 덮는 그림과 `Project`의 자리가 어긋난다. 옮기지 않고 값만 준다.
- `DpiScale()`은 UI 배율이다. 고해상도 화면에서 크기를 맞추고 싶은 쪽이 곱한다.
- `Project(Vec3d) → ScreenPoint{position, depth, inFront}`. 카메라 뒤면 `inFront`가 거짓이고 자리는 0이다. UE는 z를 0으로 주고 자리는 뒤집힌 값을 남긴다.
- `Deproject(Vec2) → Ray`는 그 픽셀에서 나가는 월드의 반직선이다. 시점을 역변환하지 못하면 오류다.
- `SelectActorsInRectangle(a, b, filter, fullyEnclosed, out)`: 두 점이 만드는 사각형과 Actor 경계 상자의 화면 사각형을 견준다(UE `GetActorsInSelectionRectangle`). 카메라 앞뒤에 걸친 상자는 UE처럼 앞쪽 꼭짓점만 쓰면 작아진다. near 평면에서 상자의 모서리를 잘라 구한다.

## 5. 그리기 함수

색은 `LinearColor`, 크기와 두께는 픽셀이다.

| 함수 | UE | 규칙 |
|---|---|---|
| `DrawText(text, position, options)` | `DrawText`, `K2_DrawText` | 5.1절 |
| `MeasureText(text, options) → Vec2` | `GetTextSize`, `K2_TextSize` | 그릴 때와 같은 셰이핑 결과를 쓴다 |
| `DrawLine(a, b, color, thickness)` | `DrawLine` | 두께 0은 1픽셀이다. 길이 0은 그리지 않는다 |
| `DrawDashedLine` | 없음(상자만) | 대시와 빈칸 길이 |
| `DrawPolyline(points, color, thickness)` | 없음 | 꺾인 자리를 잇는다 |
| `FillRect(rect, color)` | `DrawRect` | 크기가 0 이하면 그리지 않는다 |
| `DrawBox(rect, color, thickness, dash)` | `K2_DrawBox`, `FCanvasDashedBoxItem` | 선의 가운데가 사각형의 변이다 |
| `DrawTexture(texture, rect, options)` | `DrawTexture`, `K2_DrawTexture` | UV 사각형, 색, 회전, 회전 중심(0..1) |
| `DrawTextureAtSize(texture, position, scale)` | `DrawTextureSimple` | 텍스처의 픽셀 크기 그대로다. 크기를 모르는 동안은 그리지 않는다 |
| `DrawMaterial(material, rect, options)` | `DrawMaterial`, `K2_DrawMaterial` | 영역이 UserInterface인 머티리얼만 받는다(SCD5) |
| `DrawBrush(brush, rect, color)` | `K2_DrawBorder` | UE는 텍스처 여섯을 받는다. Rocks의 아홉 조각 brush가 같은 일을 한다 |
| `FillPolygon(center, radius, sides, color)` | `K2_DrawPolygon` | 변은 3 이상. 첫 꼭짓점은 UE와 같은 자리다 |
| `FillTriangles(vertices)`, `DrawTriangles(image, vertices)` | `K2_DrawTriangle`, `K2_DrawMaterialTriangle` | 꼭짓점마다 자리, UV, 색(SC3) |
| `PushClip(rect)`, `PushTransform(matrix)`와 되돌리기 | `PushRelativeTransform`, `ClipX` | 범위 객체로 준다. 되돌리기를 빠뜨릴 수 없다 |

- 그리기 함수는 오류를 돌려주지 않는다. 유한하지 않은 값은 그 그림만 빠지고, 소스마다 Warning을 한 번 남긴다. 메모리가 모자라면 그 프레임의 화면을 비우고 `ShowPlayerScreens`가 오류를 돌려준다.
- 화면 하나에 그림은 65,536개까지다. 넘으면 넣지 않고 Warning을 한 번 남긴다.
- 텍스처와 머티리얼은 `SoftObjectRef`나 `RuntimeRenderTargetId`로 준다. 처음 그린 프레임에 읽기 시작하고 준비되면 보인다. 120프레임 동안 그리지 않으면 놓는다. 첫 프레임부터 보여야 하면 `Preload(texture)`로 미리 잡는다.

### 5.1 글자

`ScreenTextOptions`는 `font`(글꼴과 typeface, 비우면 엔진 글꼴 `medium` — UE와 같다), `size`, `scale`, `color`, `centerX`, `centerY`, `shadow`·`shadowColor`·`shadowOffset`, `outline`·`outlineColor`, `letterSpacing`, `wrapWidth`다.

- 글자는 `StringView`로 받는다. 번역할 문구는 부르는 쪽이 `Text`를 풀어 넘긴다. 프레임마다 바뀌는 숫자와 이름이 대부분이기 때문이다.
- 셰이핑한 글은 글, 글꼴, 크기, 그림자, 줄바꿈 폭이 같으면 다시 쓴다. `DebugTextLayer`가 이미 같은 일을 한다. 그 레이블 저장소를 `UiWorld`의 내부 부품 `ShapedLabelPool`로 떼어 둘이 함께 쓴다. 떼는 커밋은 동작을 바꾸지 않는다.
- `scale`은 글꼴 크기에 곱한다. 래스터한 글자를 늘리지 않는다.
- 글꼴을 읽는 중이면 그 글자만 빠지고, `MeasureText`는 0을 준다.

### 5.2 다시 그리기

기록이 앞 프레임과 같으면 화면을 다시 그리지 않는다. 기록은 값의 배열이므로 그대로 견준다. 조준선처럼 늘 같은 그림은 비용이 기록과 비교뿐이다.

## 6. 눌림 영역(SC4)

`canvas.AddHitArea(name, rect, {.consumesInput, .priority})`. 프레임마다 다시 넣는다. 결과는 소스의 `OnHitArea(const ScreenHitEvent&)`로 온다. 종류는 `Pressed`, `Released`, `Entered`, `Left`다.

- `ScreenCanvasLayer`의 자식 Element 하나가 영역 하나다. 같은 이름은 프레임을 넘어 같은 Element를 쓴다. 그래서 화면 UI의 입력 길을 그대로 탄다: 위젯이 먼저 받고, 게임은 받지 않은 것만 본다. 마우스와 손가락을 따로 구현하지 않는다.
- 겹친 자리는 `priority`가 큰 것부터, 같으면 먼저 넣은 것부터 받는다. `consumesInput`인 영역에서 멈춘다. 모두 아니면 사건은 게임으로도 간다. UE의 차례와 같다.
- 이름은 한 소스 안에서 유일하다. 같은 이름을 두 번 넣으면 뒤의 것을 빼고 Warning을 한 번 남긴다.
- 놓음은 누른 영역에 간다. 밖에서 놓아도 온다(`inside`가 거짓). UE는 밖에서 놓으면 아무것도 보내지 않아, 누른 상태로 그리던 단추가 그대로 남는다.
- 그 프레임에 다시 넣지 않은 영역 위에 포인터가 있었으면 `Left`가 온다. 누르고 있었으면 `Released`가 먼저다.
- `screen_canvas.show_hit_areas`가 영역의 테두리를 그린다(UE `ShowDebug HitBox`).

## 7. render target에 그리기(SC5)

`DrawToRenderTarget(target, options, draw)`. `draw`는 같은 `ScreenCanvas`를 받고, 시점이 없어 `Project`는 쓸 수 없다. UE의 `BeginDrawCanvasToRenderTarget`과 `UCanvasRenderTarget2D`에 대응한다.

- 순서는 [RenderTargetTexture 7.1절](RenderTargetTexture/04-DrawMaterial.ko.md)의 줄을 따른다. 같은 대상에 머티리얼로 그리기, 지우기, canvas로 그리기가 부른 순서대로 일어난다.
- UI 렌더러가 만드는 대상은 8 bit뿐이라, 그 대상에 그린 뒤 복사하면 RGBA16f 대상의 밝은 값이 잘린다. render target에 바로 그리는 pass가 필요하다. 이 부분은 render target 쪽과 세부를 정한 뒤 구현한다.

## 8. 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SCD1 | `HUD` Actor를 두지 않고 소스 인터페이스를 둔다 | UE는 플레이어마다 HUD 하나라, 여러 기능이 그리려면 한 클래스에 모으거나 별도 목록(`PostRenderedActors`, `UDebugDrawService`)을 써야 한다 |
| SCD2 | 플러그인으로 둔다 | 게임의 정식 HUD는 위젯이다. 쓰지 않는 게임은 링크하지 않는다 |
| SCD3 | UI의 `PaintList`에 싣는다 | 글자, 자르기, 배율, HDR 출력, 모든 backend를 그대로 얻는다 |
| SCD4 | 시점을 정한 뒤에 부른다. World Tick 안에서 부르지 않는다 | Tick 안에서 투영하면 앞 프레임의 카메라라, 움직일 때 표시가 물체에서 밀린다 |
| SCD5 | 머티리얼은 UserInterface 영역만 받는다 | 화면 UI 렌더러의 셰이더가 그 영역만 만든다. UE는 Surface도 받는다. 다른 영역이면 Warning 한 번과 함께 그리지 않는다 |
| SCD6 | 안전 영역을 좌표에 섞지 않는다 | 4장 |

## 9. 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| SC1 | `ShapedLabelPool` 떼기, `PlayerScreenDrawer`와 `ShowPlayerScreens`, 호스트 둘 | 디버그 글자 시험이 그대로 통과 |
| SC2 | 플러그인, 소스와 Subsystem, 좌표와 시점, 글자·선·사각형·다각형·텍스처·머티리얼·brush, 자르기와 변환 | 10장 시험, Sandbox 장면의 화면 확인 |
| SC3 | 그림을 입힌 삼각형, 섞는 방법, Prebaked 글꼴 | 네 backend의 픽셀 검사 |
| SC4 | 눌림 영역 | 입력 시험(마우스, 두 손가락, 겹침) |
| SC5 | render target에 그리기 | 7장의 세부 설계 뒤 |
| SC6 | Sparks | 소스를 스크립트로 구현한 견본 |

## 10. 시험

- 차례: priority, 등록 차례, 부르는 동안 더하기와 빼기, 소스의 수명이 끝남.
- 플레이어 둘의 크기와 시점, 시점이 없는 플레이어, 숨긴 게임 UI, World를 바꿈.
- `Project`와 `Deproject`의 왕복, 카메라 뒤, 화면 밖, 원점에서 먼 월드 자리(배정밀도).
- 고르는 사각형: 걸침과 완전히 듦, 카메라에 걸친 상자.
- 함수마다 기록된 자리와 색. 0 크기, 음수, 유한하지 않은 값.
- UI 배율 1, 1.5, 2에서 같은 픽셀 자리.
- 글: 잰 크기와 그린 크기가 같음, 가운데 맞춤, 그림자, 외곽선, 줄바꿈, 글꼴을 읽는 중.
- 같은 그림이면 다시 그리지 않음. 색 하나만 바뀌어도 다시 그림.
- 상한을 넘음, 할당 실패 뒤 되살아남.
- 텍스처: 읽는 중, 실패, 쓰지 않아 놓음, 다시 그림.
