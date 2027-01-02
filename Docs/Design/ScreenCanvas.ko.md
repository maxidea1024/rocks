# 화면에 바로 그리기(ScreenCanvas)

설계일 2027-01-02, 개정 13(SC6b 구현). SC1·SC2·SC3·SC4·SC5·SC6b는 구현했다(11장). 담당은 UI 세션이다.

게임 코드가 위젯을 만들지 않고 프레임마다 글자, 선, 상자, 그림을 플레이어의 화면에 바로 그리는 기능이다. 조준선, 표적 표시, 머리 위 이름, 드래그로 고르는 사각형, 시제품 HUD에 쓴다. UE의 `AHUD::DrawHUD`와 `UCanvas`에 대응한다. 글꼴 설계의 [FP5](Font/10-Stages.ko.md)가 이 문서다.

## 1. 지금 있는 것

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| 디버그 글자는 이미 화면에 뜬다. 목록은 World가, 그리기는 `DebugTextLayer`가 한다 | [EngineRuntime 45장](EngineRuntime/45-DebugText.ko.md) | UE의 `AddDebugText`, `ShowDebug`는 여기서 하지 않는다 |
| `PaintList`가 상자, 글리프, 꺾은선, 곡선, 단색 삼각형, 자르기, 회전을 받는다 | `UiCore/PaintList.h` | 그리기는 이 목록에 싣는다. 렌더러를 따로 만들지 않는다 |
| `TryAddTriangles`는 삼각형 전체에 색 하나만 받는다. 점에 UV가 없다 | `UiCore/PaintList.h`, `PaintPoint.h` | 꼭짓점마다 색과 UV를 가진 삼각형은 `PaintList`와 `UiRender`를 넓혀야 한다(SC3) |
| 점선은 대시와 빈칸의 길이가 같다 | `UiCore/LineStyle.h` | 빈칸을 따로 받지 않는다 |
| 그림 상자에는 섞는 방법을 고르는 칸이 없다. 머티리얼은 자기 블렌드로 그려진다 | `PaintBox`, `UiMaterialTable.cpp` | 더하기, 곱하기 같은 섞기는 SC3에서 더한다 |
| 텍스처와 머티리얼 에셋은 `UiAssetBrushes`가 비동기로 읽어 UI 번호로 바꾼다 | `UiWorld/UiAssetBrushes.h` | 그릴 때 기다리지 않는다. 준비되기 전의 그림은 빠진다 |
| UI 글꼴 서비스는 미리 구운 글꼴(Prebaked)에 `Unsupported`를 준다 | `Font/Private/FontSpecBuilder.cpp` | Prebaked는 `Font/PrebakedTextLayout.h`의 배치로 사각형을 만든다(SC3) |
| 게임 화면을 가진 호스트는 시점을 정하고 `ui::ShowDebugTexts`를 부른 뒤 `GameViewportUi::Record`(Tryout은 `RecordToTexture`)로 기록한다. 시점은 플레이어 0의 것만 준다 | `ScreenHost.cpp`의 `ShowGameDebugTexts`, `TryoutGameUi.cpp` | 그리기를 부를 자리가 바로 여기다 |
| `SetPlayerUiHidden`은 플레이어 layer와 월드 위젯을 숨기고 디버그 글자는 남긴다 | `GameViewportUi.cpp` | 새 자리도 함께 숨기도록 더한다(3장) |
| 플레이어 layer에 자식이 남아 있으면 `RemovePlayerLayer`가 `Busy`다 | 같은 파일 | 플레이어 layer 안에 넣지 않고 나란한 자리를 만든다 |
| 포인터의 누름, 놓음, 들어옴, 나감은 `PlayerController`가 프레임마다 판정한다. UI가 받은 입력은 거기까지 오지 않는다 | `Gameplay/Private/PlayerControllerPointer.cpp` | 눌림 영역을 여기서 판정한다(6장) |
| 기기의 안전 영역을 알려 주는 곳이 없다. `SafeZoneWidget::SetSafeInsets`를 부르는 호스트도 없다 | `UiWidget`, `PlatformWindow` | `SafeArea()`는 그 값이 생긴 뒤에 더한다 |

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
ScreenCanvasSubsystem(World) ─ 소스 목록, 차례, 눌림 영역
        │  호스트가 시점을 정한 뒤 플레이어마다
ScreenCanvasLayer(Element) ─ GameViewportUi의 screenDrawing 자리
```

새 플러그인 `Engine/Plugins/Runtime/ScreenCanvas`의 모듈 `ScreenCanvas`(ClientOnly)에 둔다. 의존은 UiWorld, UiFramework, UiCore, World, Gameplay다. 전용 서버는 링크하지 않는다.

엔진에는 플러그인을 모르는 연결만 더한다.

**UiWorld**

- `GameViewportUi`의 플레이어마다 자리 `screenDrawing`을 둔다. Element 하나를 받고, null이면 비운다(`SetScreenDrawing(player, element)`). z 순서는 −150이다. 플레이어를 지우면 함께 떼고, `SetPlayerUiHidden`이 함께 숨긴다. 자리는 포인터를 받지 않는다(`HitTestInvisible`).
- `ui::PlayerScreenDrawer`는 `DrawPlayerScreen(const ScreenDrawContext&) → Result<SharedPtr<Element>>` 하나를 가진 인터페이스다. 돌려준 Element를 `ShowPlayerScreens`가 자리에 건다. 그리는 쪽은 자리를 만지지 않으므로 비우는 일을 잊을 수 없다. 문맥은 viewport, 플레이어 handle과 번호, 시점의 사본, 셰이퍼를 담는다. 시점을 참조로 주지 않는다. 그리는 동안 시점 배열이 바뀔 수 있다.
- World 하나에 하나를 `WorldWidgetSubsystem::SetScreenDrawer`로 건다. 이미 있으면 `Busy`다. 여러 기능은 `ScreenCanvasSubsystem`의 소스로 모인다. `ScreenCanvasSubsystem`은 `WorldWidgetSubsystem`에 의존한다고 선언해 먼저 정리되고, 그때 등록을 푼다.
- `ui::ShowPlayerScreens(world, viewport, shaper, font)`가 `ShowDebugTexts`를 부르고 이어서 drawer를 플레이어마다 부른다. World나 시점이 없거나 게임 UI를 숨긴 플레이어는 drawer를 부르지 않고 `screenDrawing` 자리를 비운다(UE도 `bShowHUD`가 꺼지면 `DrawHUD`를 부르지 않는다). 호스트는 시점을 정하지 못하면 World에 null을 넘기므로, 비우는 일을 World의 목록에 맡기면 앞 화면이 남는다. drawer를 부를 때마다 그 번호의 플레이어가 그대로인지 보고, 바뀌었으면 나머지 화면을 비우고 끝낸다(`ShowDebugTexts`와 같다).
- 호스트 둘(Sandbox, Tryout)은 이 함수로 바꾼다. Sandbox는 지금 `GameInstanceClient::WithInstance` 안에서, Tryout은 밖에서 부른다. 둘 다 밖에서 부르게 맞춘다. 소스가 `GameInstance`를 쓸 수 있어야 한다.

**Gameplay**

- `ScreenHitTarget` 인터페이스와 `PlayerController::SetScreenHitTarget`이다(6장).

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

`ScreenCanvas`는 `DrawScreen` 안에서만 유효하다. 참조를 남기지 않는다. 밖에서 부를 길이 없도록 복사와 이동을 막고, 소스에 참조로만 준다. UE `AHUD`의 함수는 밖에서 부르면 경고하고, `UCanvas`의 함수는 말없이 무시한다.

### 3.2 차례

- 소스는 `AddSource(source, priority)`의 `priority`가 작은 것부터, 같으면 등록한 차례로 부른다. 뒤에 그린 것이 위다.
- 등록 규칙은 `DebugTextSource`와 같다: 소스는 `RemoveSource`까지 살아 있어야 하고, 부르는 동안 더하거나 빼면 `WrongContext`다. World가 끝날 때 남은 소스는 부르지 않고 버린다.
- 화면에서는 디버그 글자 바로 위, 화면 공간 월드 위젯과 터치 조작과 플레이어 위젯의 아래다. UE의 canvas도 Slate 위젯보다 아래이고, `PostRender`가 디버그 글자를 `DrawHUD`보다 먼저 그린다.
- World가 멈춰 있어도(pause) 불린다. UE와 같다.
- 시점이 없는 플레이어에게는 부르지 않고 화면을 비운다.

## 4. 좌표와 시점

- 단위는 **픽셀**이고 플레이어 화면의 왼쪽 위가 (0, 0)이다. UI 배율이 커져도 커지지 않는다(UE canvas와 같다). 기록은 게임 창의 픽셀로 하고 UI 배율을 곱하지 않는다.
- `Size()`는 그 플레이어의 화면 크기다. 분할 화면이면 자기 몫이다. 화면 밖은 잘린다.
- `SafeArea()`는 기기의 안전 영역을 뺀 사각형이다. 호스트가 안전 영역을 알게 된 뒤에 더한다. 그 전에는 함수를 두지 않는다. 늘 화면 전체를 주면 맞는 값으로 보인다. UE는 canvas 전체를 안전 영역 안으로 옮기고 `SizeX`를 줄인다. 그러면 화면 전체를 덮는 그림과 `Project`의 자리가 어긋난다. 옮기지 않고 값만 준다.
- `DpiScale()`은 UI 배율이다. 고해상도 화면에서 크기를 맞추고 싶은 쪽이 곱한다.
- `Project(Vec3d) → ScreenPoint{position, inFront}`. `PlayerSceneView::Project`를 쓰고 `rectMin`을 빼 플레이어 화면의 좌표로 바꾼다. 카메라 뒤면 `inFront`가 거짓이고 자리는 0이다. UE는 z를 0으로 주고 자리는 뒤집힌 값을 남긴다. 직교 시점은 카메라 뒤도 `PlayerSceneView`가 참을 주므로, 가까운 면과 견주어 뒤를 가린다.
- `Deproject(Vec2) → Ray`는 그 픽셀에서 나가는 월드의 반직선이다(`PlayerSceneView::RayThrough`). 시점을 역변환하지 못하면 오류다.
- `SelectActorsInRectangle(a, b, out, {type, fullyEnclosed, collidingOnly})`: 두 점이 만드는 사각형과 Actor 경계 상자의 화면 사각형을 견준다(UE `GetActorsInSelectionRectangle`). 카메라 앞뒤에 걸친 상자는 UE처럼 앞쪽 꼭짓점만 쓰면 작아진다. near 평면에서 상자의 모서리를 잘라 구한다.

## 5. 그리기 함수

색은 `LinearColor`, 크기와 두께는 픽셀이다.

| 함수 | UE | 규칙 |
|---|---|---|
| `DrawText(text, position, options)` | `DrawText`, `K2_DrawText` | 5.1절 |
| `MeasureText(text, options) → Vec2` | `GetTextSize`, `K2_TextSize` | 그릴 때와 같은 셰이핑 결과를 쓴다 |
| `DrawLine(a, b, color, thickness)` | `DrawLine` | 두께 0은 1픽셀이다. 길이 0은 그리지 않는다(UE는 `K2_DrawLine`만 거른다). 색의 알파를 지킨다. UE의 1픽셀 선은 알파를 1로 바꾼다 |
| `DrawDashedLine` | 없음(상자만) | 대시의 길이 하나를 받고 빈칸도 같은 길이다 |
| `DrawPolyline(points, color, thickness)` | 없음 | 꺾인 자리를 잇는다 |
| `FillRect(rect, color)` | `DrawRect` | 크기가 0 이하면 그리지 않는다 |
| `DrawBox(rect, color, thickness, dash)` | `K2_DrawBox`, `FCanvasDashedBoxItem` | 선의 가운데가 사각형의 변이다 |
| `DrawTexture(texture, rect, options)` | `DrawTexture`, `K2_DrawTexture` | UV 사각형, 색, 회전, 회전 중심(0..1) |
| `DrawTextureAtSize(texture, position, scale)` | `DrawTextureSimple` | 텍스처의 픽셀 크기 그대로다. 크기를 모르는 동안은 그리지 않는다 |
| `DrawMaterial(material, rect, options)` | `DrawMaterial`, `K2_DrawMaterial` | 영역이 UserInterface인 머티리얼만 받는다(SCD5) |
| `DrawBrush(brush, rect, color)` | `K2_DrawBorder` | UE는 텍스처 여섯을 받는다. Rocks의 아홉 조각 brush가 같은 일을 한다 |
| `FillPolygon(center, radius, sides, color)` | `K2_DrawPolygon` | 변은 3 이상. 첫 꼭짓점은 UE와 같은 자리다 |
| `FillTriangles(vertices)`, `DrawTriangles(texture, vertices)`, `DrawMaterialTriangles(material, vertices)` | `K2_DrawTriangle`, `K2_DrawMaterialTriangle` | 꼭짓점마다 자리, UV, 색(SC3) |
| `Clip(rect)`, `Transform(matrix)` | `PushRelativeTransform`, `ClipX` | 범위 객체로 준다. 되돌리기를 빠뜨릴 수 없다 |

- 그리기 함수는 오류를 돌려주지 않는다. 유한하지 않은 값은 그 그림만 빠지고, 소스마다 Warning을 한 번 남긴다. 메모리가 모자라면 그 프레임의 화면을 비우고 `ShowPlayerScreens`가 오류를 돌려준다.
- 기록은 `ScreenCanvas`가 가진 `PaintList`에 바로 쌓는다. Element는 그 목록을 `TryAppendRecorded`로 붙인다. 게임 코드를 `Element::OnPaint`에서 부르지 않는다. 그리는 동안 위젯 트리를 바꿀 수 있기 때문이다.
- 화면 하나에 그림은 65,536개까지다. 넘으면 넣지 않고 Warning을 한 번 남긴다.
- 텍스처와 머티리얼은 `AssetId`(`SoftObjectRef::asset`)로 준다. 텍스처는 `RuntimeRenderTargetId`도 받는다. 처음 그린 프레임에 읽기 시작하고 준비되면 보인다. 120프레임 동안 그리지 않으면 놓는다. 첫 프레임부터 보여야 하면 `Preload(texture)`로 미리 잡는다.

### 5.1 글자

`ScreenTextOptions`는 `font`(`FontStyle` — 글꼴, typeface, 크기, 자간, 외곽선), `scale`, `color`, `centerX`, `centerY`, `shadow`·`shadowColor`·`shadowOffset`, `wrapWidth`다.

- `font`의 글꼴을 비우면 게임의 기본 글꼴 Regular 10이다. 엔진 글꼴 설정의 `medium`을 쓰려면 `EngineFontStyle`로 얻은 값을 준다. UE `AHUD::DrawText`는 비우면 `GetMediumFont`를 쓴다.

- 글자는 `StringView`로 받는다. 번역할 문구는 부르는 쪽이 `Text`를 풀어 넘긴다. 프레임마다 바뀌는 숫자와 이름이 대부분이기 때문이다.
- 셰이핑한 글은 글, 글꼴과 typeface, 크기, 자간, 줄바꿈 폭이 같으면 다시 쓴다. 색과 자리만 바뀌면 다시 셰이핑하지 않는다.
- `DebugTextLayer`의 레이블 저장소를 UiWorld의 `ShapedLabelPool`로 떼어 둘이 함께 쓴다. 지금 저장소의 열쇠는 글, 크기, 그림자 거리뿐이고 글꼴은 Element에 하나다. 먼저 동작을 바꾸지 않고 떼고, 글꼴, 자간, 외곽선, 줄바꿈 폭, 그림자를 열쇠에 더한다. 즉시 그리기는 글을 미리 모으지 못하므로 저장소를 `LabelSharing::PerFrame`으로 만든다. 한 프레임의 같은 글이 한 레이블을 쓰고, 앞 프레임에 쓴 레이블은 그 프레임이 끝날 때까지 다른 글에 주지 않는다.
- `MeasureText`와 `DrawText`는 같은 레이블을 쓴다. 재고 나서 그려도 셰이핑은 한 번이다.
- `scale`은 글꼴 크기에 곱한다. 래스터한 글자를 늘리지 않는다.
- 글꼴을 읽는 중이면 그 글자만 빠지고, `MeasureText`는 0을 준다.

### 5.2 다시 그리기

`PaintList`의 기록(상자와 점)이 앞 프레임과 같으면 화면을 다시 그리지 않는다. 상자의 비교는 이미 있다(`PaintBox::operator==`). 글자의 색, 외곽선, 그림자, 텍스처 번호가 모두 기록에 들어 있어 따로 견줄 것이 없다. 텍스처의 내용만 바뀐 것은 UI 렌더러가 알린다(`TextureContentRevision`).

### 5.3 그림을 입힌 삼각형, 섞는 방법, 미리 구운 글꼴(SC3)

**삼각형.** `DrawTriangles(texture, vertices, blend)`와 `DrawMaterialTriangles(material, vertices)`가 점 셋마다 삼각형 하나를 그린다. 점은 자리, UV, 색을 가진다(`ScreenVertex`). 그림 없이 점마다 색만 다른 삼각형은 `FillTriangles(vertices)`다.

- `PaintPoint`에 `uv`를 더하고, `PaintList`에 점 배열을 그대로 받는 `TryAddMesh`를 더한다. 단색인 `TryAddTriangles`는 그대로 둔다. 점 풀, 자르기, 변환, 캐시 붙이기는 지금의 Mesh 기록이 쓰는 길을 쓴다.
- 머티리얼 삼각형의 정점 `material` 칸은 xy가 점의 UV, zw가 삼각형 묶음을 감싸는 상자의 로컬 크기다.
- 점은 픽셀에 맞추지 않는다. 지금의 삼각형과 같다.
- 한 번에 65,536점까지다. 넘으면 나눠 기록하고, 3으로 나누어떨어지지 않으면 `InvalidArgument`다.

**섞는 방법.** `ui::PaintBlend`를 `PaintBox`와 `DrawCommand`에 더한다. 값이 다른 명령은 묶지 않는다. 텍스처, 단색 상자, 삼각형에 쓴다. 머티리얼은 자기 블렌드를 쓰고, 둥근 상자, 선, 거리장 글자에 `Translucent`가 아닌 값을 주면 기록할 때 `InvalidArgument`다.

아래에서 `c`는 텍스처 색 × 정점 색, `a`는 그 알파, `v`는 정점 알파(불투명도를 곱한 값)다.

| 값 | 결과 색 | 대상 알파 | UE `FBatchedElements`와 다른 점 |
|---|---|---|---|
| `Translucent`(기본) | `c × a + 대상 × (1 - a)` | 덮은 만큼 오른다 | 없다 |
| `Opaque` | `c × v + 대상 × (1 - v)` | 덮은 만큼 오른다 | UE는 불투명도도 무시한다. 흐려지는 UI 안에서 혼자 남는다 |
| `Additive` | `c × a + 대상` | 그대로 | UE는 알파를 무시하고 `c`를 더한다. 투명한 곳에 남은 색까지 더해지고 불투명도가 듣지 않는다 |
| `Modulate` | `대상 × (1 - a + c × a)` | 그대로 | UE는 `대상 × c`다. 알파가 1이면 같다 |
| `AlphaComposite` | `c × v + 대상 × (1 - a)` | 덮은 만큼 오른다 | 없다. 텍스처의 색에 알파가 이미 곱해져 있다 |
| `AlphaHoldout` | `대상 × (1 - a)` | 같은 비율로 준다 | 없다 |

- 식의 `c`는 대상 공간의 값이다. 감마 대상에서는 부호화한 뒤에 곱하고 더한다. UI 머티리얼과 같다.
- `Modulate`는 UI가 그려지는 대상에 이미 있는 색에만 듣는다. HDR 출력처럼 UI를 투명한 층에 따로 그려 합치면 뒤의 장면을 곱하지 못한다. UI 머티리얼의 `Modulate`에도 있는 한계다.
- UE의 `Masked`는 두지 않는다. 텍스처의 알파로 잘라 낸 그림은 `Translucent`로 그린다.
- 픽셀 셰이더의 출력은 넷이다: 지금의 `(c, a)`(`Translucent`, `AlphaHoldout`), `(c × a, a)`(`Additive`, `Modulate`), `(c, v)`(`Opaque`), `(c × v, a)`(`AlphaComposite`). 나머지는 파이프라인의 블렌드 상태다.
- 파이프라인은 그 섞는 방법을 처음 그릴 때 만든다. 쓰지 않는 게임은 비용이 없다. 만들지 못하면 stencil 변형처럼 Error를 한 번 남기고 그 명령을 건너뛴다.
- 알파를 미리 곱한 텍스처(보관 표면)는 `Translucent`만 받는다. 다른 값이면 그리지 않고, 읽기 방식이 틀린 명령과 함께 센다.

**미리 구운 글꼴.** `ScreenTextOptions::font`의 글꼴이 Prebaked면 `DrawText`와 `MeasureText`가 그 길로 간다. 부르는 쪽은 같다.

- 글꼴 값은 `Font` 모듈의 `PrebakedFontMetrics`로 읽는다. 페이지의 에셋은 `ReadPrebakedFontPages`, 글꼴의 종류는 `ReadFontCacheType`이 읽고, 월드 글자도 같은 함수를 쓴다. 글꼴 에셋은 플레이어 화면의 `ScreenCanvasFonts`가 쥔다. 처음 쓸 때 읽기 시작하고, 120프레임 동안 쓰지 않으면 놓는다. 에디터에서 다시 저장한 글꼴은 새 판이 준비될 때까지 앞 판으로 그린다. 필요할 때 그리는(OnDemand) 글꼴은 UI 글꼴 서비스가 그린다. 어느 쪽인지 알려면 에셋을 읽어야 하므로 그동안은 보이지 않는다.
- 페이지는 그림과 같은 길(`ScreenCanvasImages`)로 읽는다. 쓰는 페이지가 모두 준비될 때까지 글을 그리지 않는다. 일부 글자만 보이는 일이 없다.
- 크기는 글꼴 크기를 픽셀로 바꾼 값 ÷ `EmSize()`를 배율로 쓴다. 줄바꿈 폭(`wrapWidth`)은 Prebaked 배치에 없으므로 0이 아니면 Warning을 한 번 남기고 줄을 바꾸지 않는다. 외곽선은 거리장 페이지에서만 그린다.
- 외곽선 두께는 UI 글자처럼 글꼴 배율을 곱하지 않은 픽셀이다. 거리장이 담은 거리의 95%까지만 그린다. 끝까지 쓰면 칸 전체가 칠해진다.
- 글자 칸은 잉크보다 1화소만 넓다. 그래서 외곽선의 사각형과 UV를 두께만큼, 많아도 페이지의 2화소까지 넓힌다. 굽는 도구가 칸 둘레에 적어 두는 가장 좁은 여백이 2화소이고(`PrebakedFontMetrics::DistanceFieldMargin`), 더 넓히면 이웃 글자가 보인다. 페이지에서 3화소보다 두꺼운 외곽선을 쓰는 글꼴은 UE처럼 임포트 옵션 `extendBox`로 칸을 넓혀 굽는다. 그러지 않으면 외곽선이 칸에서 잘린다.
- 마스크 페이지는 텍스처 × 색이고 삼각형으로 기록한다. 상자는 픽셀에 맞추므로 배율을 곱한 글자의 폭이 들쭉날쭉해진다. 거리장 페이지는 `PaintDistanceField`의 `Sdf`로 그린다. 거리장 페이지는 R 한 채널로 쿠킹되므로 거리는 R에서 읽고, 전체 spread는 `2 × distanceFieldRadius` 화소다.
- 그림자는 같은 사각형을 옮겨 먼저 그린다.
- 글의 자리, 색, 그림자, 외곽선 색이 유한하지 않으면 기록하기 전에 `InvalidArgument`다. 상자 기록은 값을 보지 않아, 그대로 두면 창 전체를 그리지 못한다.

**한 채널 텍스처.** 장치는 쿠킹 swizzle을 적용하지 않는다([RenderBase 6.5절](RenderBase/06-ResourceLifetime.ko.md)). 그래서 UI가 압축 설정에 맞게 읽는다(`UiTextureSampling`). `DrawTexture`뿐 아니라 이미지 위젯과 brush도 같다.

| 압축 설정 | 읽는 방식 | 값 |
|---|---|---|
| `Alpha`, `DistanceFieldFont` | `Mask` | rgb는 1, 알파는 R |
| `Grayscale` | `Grayscale` | rgb는 R, 알파는 1 |
| 나머지 | `Image` | 읽은 그대로 |

- UE Slate는 `Alpha`만 덮임률로 읽고 나머지 한 채널 텍스처는 빨갛게 그린다. 이것은 고친다.
- 셰이더 순열 `UI_SOURCE`가 고른다. 회색 그림, 섞는 방법을 고른 덮임률, 한 채널 텍스처를 곱하는 둥근 상자의 파이프라인은 처음 그릴 때 만든다.
- 거리장 글자는 이 방식을 보지 않고 R을 읽는다.

**시험.** 섞는 방법 여섯 × 대상 공간 둘의 픽셀 값을 식에서 구한 값과 견준다. 자른 영역(stencil 변형), 불투명도 0.5, 투명한 대상에 그린 뒤 합치기, 섞는 방법이 다른 명령이 묶이지 않음, 점별 UV와 색의 보간, 머티리얼 삼각형의 UV, 페이지가 둘인 글, 읽는 중인 페이지, 잰 크기와 그린 크기를 본다. 화소는 UiDemo의 `VerifyPaintBlendPixels`가 실제 장치에서 본다: 단색 상자, 텍스처 상자, 감마 렌더 타깃을 읽는 상자, 한 채널 텍스처 상자 둘, 텍스처를 입힌 삼각형의 색과 대상 알파를 섞는 방법 여섯과 대상 공간 둘에서 식과 견준다.

## 6. 눌림 영역(SC4)

`canvas.AddHitArea(name, rect, {.consumesInput, .priority})`. `consumesInput`의 기본은 참이다. 프레임마다 다시 넣는다. 결과는 소스의 `OnHitArea(const ScreenHitEvent&)`로 온다. 종류는 `Pressed`, `Released`, `Entered`, `Left`다.

**판정은 `PlayerController`가 한다.** UE도 `APlayerController`가 HUD에 묻는다. UI의 Element로 만들지 않는다(SCD7).

- `PlayerController`의 포인터 처리(`DispatchPointers`)가 월드의 것에 알리기 전에 `ScreenHitTarget`(`Gameplay/ScreenHitTarget.h`)에 묻는다. World에 하나이고 `GameplayWorldSubsystem::SetScreenHitTarget`으로 건다. 위젯이 받은 입력은 여기까지 오지 않으므로 위젯이 늘 먼저다. 키 바인딩은 영역을 눌러도 그대로 돈다(UE와 같다).
- 판정에는 마지막으로 끝까지 그린 프레임의 목록을 쓴다. 그리는 중인 목록은 쓰지 않는다. 다 그리면 둘을 바꾼다.
- 겹친 자리는 `priority`가 큰 것부터, 같으면 위에 그린 소스부터, 한 소스 안에서는 먼저 넣은 것부터 받는다. `consumesInput`인 영역에서 멈춘다. 목록 하나를 차례로 보므로 겹친 영역이 모두 받는다.
- `consumesInput`인 영역이 덮은 자리의 Actor는 누름, 놓음, 들어옴을 받지 않는다. 그 영역에서 시작한 누름의 놓음도 어디에서 놓든 Actor에 가지 않는다. 누르자마자 영역이 없어지거나 UI를 숨겨도 같다. 아닌 영역은 Actor를 막지 않는다. UE는 아닌 영역도 Actor의 누름을 막는다.
- 마우스 단추는 `PlayerController`의 `clickKeys`를 쓴다. `enableClickEvents`는 보지 않는다. 영역을 넣는 것이 곧 켜는 것이다. UE는 그 값이 꺼져 있으면 말없이 눌리지 않는다. 커서가 숨어 있는 동안은 마우스로 누르지 못하고 들어옴도 없다.
- 마우스와 손가락은 따로 센다. 같은 영역이라도 포인터마다 `Entered`와 `Left`, `Pressed`와 `Released`가 짝으로 온다. 사건에 포인터의 종류와 손가락 번호가 있다. UE는 들어옴을 포인터를 가리지 않고 영역마다 한 번만 보낸다.
- 누른 키가 `clickKeys`에서 빠져도 그 키를 놓을 때 누름을 끝낸다. 놓음을 받지 못했으면 다음 판정이나 다음 누름에서 취소로 끝낸다.
- 이름은 한 소스 안에서 유일하다. 대소문자를 가린다. 한 화면의 영역은 1024개까지다. 같은 이름을 두 번 넣으면 뒤의 것을 빼고 Warning을 한 번 남긴다.
- 놓음은 누른 영역에 간다. 밖에서 놓아도 온다(`inside`가 거짓). UE는 밖에서 놓으면 누른 영역에 아무것도 보내지 않고, 다른 영역 위면 누른 적 없는 그 영역에 보낸다. 창이 포인터를 잃은 놓음은 `cancelled`다.
- 포인터가 멈춰 있어도 영역이 움직여 들어오면 `Entered`가 온다. 판정이 사건이 아니라 프레임마다이기 때문이다.
- 넣지 않게 된 영역, 숨긴 화면(`PlayerController::SetGameUiHidden`), 시점을 잃은 화면, 떠난 플레이어의 영역은 다음 판정에서 `Released`(`cancelled`)와 `Left`를 받는다. `RemoveSource`한 소스에는 보내지 않는다. 사건은 입력을 나누는 때(`DispatchPointers`)와 `PlayerController`가 없어지는 때에만 나간다. 그리는 도중에는 오지 않는다. 사건을 받은 코드가 판정하는 쪽을 떼어도 된다.
- 영역은 넣을 때의 변환과 자르기를 기억한다. 플레이어 화면 밖과 잘린 자리는 눌리지 않는다.
- 콘솔 변수 `screen_canvas.show_hit_areas`가 영역의 테두리와 이름을 모든 소스 위에 그린다(UE `ShowDebug HitBox`). 포인터가 가리키는 영역은 빨갛다.

## 7. render target에 그리기(SC5)

`DrawToRenderTarget(target, draw, done)`. `draw`는 같은 `ScreenCanvas`를 받고, 시점이 없어 `Project`는 쓸 수 없다. UE의 `BeginDrawCanvasToRenderTarget`과 `UCanvasRenderTarget2D`에 대응한다. 있던 내용 위에 그린다. 지우고 그리려면 먼저 `RenderTargetScene::Clear`를 부른다.

아래 세부는 줄을 맡은 Terrain 세션, 렌더러를 맡은 Rendering 세션과 정했다.

**부르는 쪽.** `ScreenCanvasSubsystem::DrawToRenderTarget(target, draw, done) → 번호`. `draw`는 그 자리에서 한 번 불리고, 기록은 사본으로 남는다. 부른 뒤에 게임의 값이 바뀌어도 그림은 부른 때의 것이다. 크기는 부른 때의 대상 크기이고, 좌표 1은 픽셀 하나다(UI 배율을 곱하지 않는다). 취소와 `done`, 바로 돌려주는 오류는 아래의 것을 빼면 `RenderTargetScene::DrawMaterial`과 같다.

**기록.** `ScreenCanvasDrawing`이 canvas의 호출(글, 선, 도형, 그림, 자르기)과 그때의 변환을 사본으로 적는다. 글리프의 자리, 텍스처 번호, 그림의 크기는 적지 않고, 보낼 차례마다 새 그리기 목록에 되풀이해 그때의 값을 얻는다. 부른 자리에서도 한 번 그려 보므로 에셋을 그때 읽기 시작하고, 잘못된 값도 그때 안다.

화면은 잘못되거나 읽지 못한 그림 하나를 빼고 다음 프레임에 다시 그린다. render target의 그림은 한 번 그리고 남으므로 다르게 한다.

- 잘못된 값, 상한, 눌림 영역(`WrongContext`), 읽지 못한 에셋(`DependencyFailed`)이 하나라도 있으면 아무것도 그리지 않고 그 오류로 끝낸다.
- 읽는 중인 그림과 글꼴이 있으면 다 읽을 때까지 기다린다.
- 이 그림이 쓰는 글리프에 거리장의 자리표시나 올리지 않은 화소가 있으면(`TextShaper::HasPendingGlyphs(boxes)`) 기다린다. 다른 글자의 것은 보지 않는다. 글꼴 캐시를 비운 뒤 다시 찾지 못한 글리프가 있어도 기다린다. 1,800프레임이 지나도 그대로면 `DependencyFailed`다.
- 게임 화면이 아직 없으면(`BeginPlay`에서 부른 때) 120프레임까지 기다리고, 그래도 없으면 `Unsupported`다. 화면은 있는데 그림이 쓰는 글꼴 서비스나 에셋을 읽는 곳이 없을 때도 같다. 그런 World가 뒤 요청을 계속 막지 않게 한다.

크기를 알아야 그리므로 대상 에셋은 다 읽은 뒤에 부른다. `DrawMaterial`은 읽는 중인 대상도 받아 두지만, 여기서는 사용자가 없는 에셋이 `NotFound`, 읽는 중인 에셋이 `NotReady`로 바로 끝난다.

바로 거절한 그리기는 줄에 닿지 않으므로, 열린 묶음에는 `RenderTargetScene::NoteGroupError`로 적는다. 그러지 않으면 그림이 빠진 대상을 읽고도 묶음이 성공으로 끝난다.

**줄.** [RenderTargetTexture 7.1절](RenderTargetTexture/04-DrawMaterial.ko.md)의 줄에 요청의 종류 `Passes`를 더한다. 그래서 같은 대상에 머티리얼로 그리기, 지우기, 복사, canvas로 그리기가 부른 순서대로 일어나고, 묶음(7.7절)과 자동 mip도 그대로 쓴다. 줄은 UI를 모르고 인터페이스 둘만 안다.

| 인터페이스 | lane | 하는 일 |
|---|---|---|
| `RenderTargetPassSource` | 게임 | 줄이 요청과 함께 갖는다. 아래 함수 넷이 있다 |
| `RenderTargetPasses` | 렌더 | packet의 요청이 가리킨다. `AddPasses(context)`가 장면의 그래프에 pass를 더한다 |

`RenderTargetPassSource`의 함수:

- `ReadsTarget(target)`: 그리는 것이 그 대상을 읽는가다. 그림으로 바로 그리는 것만 본다. 머티리얼이 읽는 것은 렌더 lane이 그리기 전에 견주어 `InvalidArgument`로 거절한다(`UiLaneRenderer`). 줄이 요청을 받을 때와 `Prepare` 앞에서 부르고, 참이면 `InvalidArgument`다.
- `Preload()`: 앞 요청에 막힌 동안에도 그림이 쓰는 에셋을 미리 읽는다.
- `Prepare()`: 읽는 중인 텍스처와 머티리얼이 있으면 `NotReady`, 읽지 못했으면 그 오류다. UI의 텍스처는 머티리얼이 읽는 것까지 `TextureUserKind::Full`로 잡으므로(`UiAssetBrushes`) 모든 mip이 올라와야 준비된 것이다. 그래서 낮은 mip으로 그린 흐린 그림이 남지 않는다. mip을 끝내 읽지 못하면 기다리지 않고 `DependencyFailed`로 끝낸다.
- `Record(arena)`: packet에 실을 사본을 만든다. 렌더러가 `NotReady`를 돌려주거나 packet이 거절되면 다시 불린다. 몇 번을 불러도 결과가 같아야 한다.

`Prepare`와 `Record`는 packet을 만드는 동안 불리므로 그 안에서 render target 창구를 부르지 않는다. 에셋의 사용자는 요청을 더할 때 모두 잡고, 요청이 끝날 때 한 번 놓는다(취소와 장치 손실도 같다).

`AddPasses`의 `context`는 그래프, 장치, lane, 그래프에 가져온 대상과 그 형식, 크기, 부른 때의 시간 넷, 결과를 알리는 객체를 갖는다. 그 객체로 "적었다"와 실행 중의 실패를 요청의 번호에 남긴다. 준비되었는지를 모두 본 뒤에 pass를 더한다. `NotReady`면 아무것도 더하지 않는다. 더하기 시작한 뒤의 실패는 다른 오류다. 그러지 않으면 다시 보낼 때 두 번 그린다. 대상은 Load로 연다. 다른 render target을 읽으면 그 텍스처도 그래프로 가져와 읽기로 적는다. 그래야 앞 요청의 결과를 읽는다.

**머티리얼의 값.** 머티리얼 에셋은 바뀌는 값이 없어 따로 담지 않는다. 요청이 그 에셋의 사용을 끝날 때까지 쥔다. 런타임 머티리얼은 부른 때의 값을 사본으로 담는다([12.4절](#124-실행-중에-만든-그림과-render-target에-그리기sc6b)).

**줄의 다른 자리.** `OpenTarget`은 `Material`과 같은 검사(2D, 정수가 아닌 형식, 블렌드)를 한다. `Finish`, `CountWait`, `ReportFailure`, `ActionName`은 `Passes`의 갈래와 로그 문장을 따로 둔다.

ScreenCanvas가 `RenderTargetPassSource`를(`ScreenCanvasTargetDraw`), UiRender가 `RenderTargetPasses`를 구현한다. ScreenCanvas는 그래픽을 모르는 UI 모듈이므로([UiToolkit 18.2절](UiToolkit/18-RenderBoundary.ko.md)) UiWorld의 `ui::RecordUiTargetPasses(world, arena, batch)`로 부른다. 그 함수가 호스트가 붙인 `LaneUiRenderer`를 월드 위젯과 게임 화면에서 차례로 찾는다. 머티리얼이 읽는 텍스처는 게임 lane에서 알 수 없어, 그것이 대상이면 렌더 lane이 pass를 더하기 전에 `InvalidArgument`로 끝낸다. Renderer는 UiRender에 의존하지 않는다. `RenderTargetPasses`는 RenderGraph 모듈에 두고, RenderData의 요청은 전방 선언한 포인터만 갖는다. `RenderTargetPassSource`는 줄이 있는 WorldIntegration에 둔다.

장면 렌더러는 지금 `RenderLaneContext`를 받지 않는다. `SceneRenderer::Record`와 `RendererGpu::AddScenePasses`의 마지막 인자로 더하고(기본 null) `SceneLaneRenderer`가 넘긴다. 부르는 동안만 쓰고, pass의 람다는 잡지 않는다. null이면 `Passes` 요청만 `WrongContext`로 끝내고 로그를 한 번 남긴다. 대상은 `ImportTargetDrawTarget`이 가져온 것을 넘긴다. 따로 가져오면 같은 대상을 쓰는 앞뒤 요청의 순서가 끊긴다.

"적었다"(7.4절)는 그 pass가 실행될 때 남긴다. 그림이 pass 여럿으로 나뉘면 pass마다 남긴다. 뒤의 pass를 더하지 못해도 대상은 이미 바뀌었기 때문이다.

**색.** 대상에는 선형 값을 쓴다. UI 셰이더의 선형 출력을 쓰고, sRGB 형식은 장치가 부호화한다. 화면용 파이프라인은 8 bit 형식 둘뿐이라, 대상의 형식마다 그 그림이 쓰는 파이프라인만 처음 그릴 때 만든다. 요청 하나가 한 프레임에 넷씩 만들고, 만드는 동안 `NotReady`를 돌려준다. 렌더 lane을 세우지 않는다. 알파는 덮은 정도다(7.2절의 표와 같다). `Additive`와 `Modulate`는 알파를 그대로 둔다.

**글자.** 글리프 아틀라스는 프레임이 지나면 바뀔 수 있다. 줄에서 기다리는 기록은 글리프의 UV가 아니라 부른 글과 양식을 갖고, 보낼 때마다 UV를 다시 찾는다.

**시험.** 기록: 되풀이한 기록이 처음과 같고 부른 뒤의 값 변경과 무관함, 그림과 글꼴과 글리프를 기다림, 읽지 못한 에셋의 오류, 화면이 생기기 전과 끝내 없는 World, 글꼴 서비스나 에셋 해석기가 없는 화면, 끝내 올리지 못한 글리프, 자기 대상 읽기, 묶음 안에서 바로 거절된 그리기. 줄: packet이 거절된 뒤 다시 보내기, `NotReady` 뒤에 한 번만 그림, 기다리는 중 취소, 모양이 바뀐 대상(`StaleHandle`), 같은 묶음에서 다른 종류와 섞인 순서와 mip. 렌더러: lane이 없는 호스트, 프레임마다 나눠 만드는 파이프라인, 대상을 지우지 않음.

**부르는 자리.** 호스트가 packet을 채우는 동안에는 render target 창구를 부르면 치명 오류다. Sandbox는 `DrawScreen`을 packet을 채우기 앞에서 부르므로 그 안에서 불러도 된다.

## 8. 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SCD1 | `HUD` Actor를 두지 않고 소스 인터페이스를 둔다 | UE는 플레이어마다 HUD 하나라, 여러 기능이 그리려면 한 클래스에 모으거나 별도 목록(`PostRenderedActors`, `UDebugDrawService`)을 써야 한다 |
| SCD2 | 플러그인으로 둔다 | 게임의 정식 HUD는 위젯이다. 쓰지 않는 게임은 링크하지 않는다 |
| SCD3 | UI의 `PaintList`에 싣는다 | 글자, 자르기, 배율, HDR 출력, 모든 backend를 그대로 얻는다 |
| SCD4 | 시점을 정한 뒤에 부른다. World Tick 안에서 부르지 않는다 | Tick 안에서 투영하면 앞 프레임의 카메라라, 움직일 때 표시가 물체에서 밀린다 |
| SCD5 | 머티리얼은 UserInterface 영역만 받는다 | 화면 UI 렌더러의 셰이더가 그 영역만 만든다. UE는 Surface도 받는다. 다른 영역이면 Warning 한 번과 함께 그리지 않는다 |
| SCD6 | 안전 영역을 좌표에 섞지 않는다 | 4장 |
| SCD7 | 눌림 영역은 UI Element가 아니라 `PlayerController`가 판정한다 | Element의 hit 판정은 맨 위 하나만 준다. 겹친 영역이 함께 받지 못한다. 받지 않은 누름도 마우스 capture를 시작하며 놓음을 잃고, 월드 위젯과 Actor의 들어옴을 막는다. 움직이는 영역은 프레임마다 화면 전체의 hit 격자를 다시 만든다 |
| SCD8 | 화면을 비우는 일은 `GameViewportUi`의 자리가 맡는다 | World나 시점이 없을 때 그리는 쪽을 찾을 수 없다 |
| SCD9 | `Additive`, `Modulate`, `Opaque`가 불투명도를 따른다 | UE의 식은 알파를 무시해, 서서히 사라지는 UI 안에서 그 그림만 그대로 남는다. 알파가 1이면 결과가 UE와 같다 |

## 9. 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| SC1 | `ShapedLabelPool` 떼기, `screenDrawing` 자리, `PlayerScreenDrawer`와 `ShowPlayerScreens`, 호스트 둘 | 디버그 글자 시험이 그대로 통과 |
| SC2 | 플러그인, 소스와 Subsystem, 좌표와 시점, 글자·선·사각형·다각형·텍스처·머티리얼·brush, 자르기와 변환 | 10장 시험, `Sandbox --hud --screen-canvas` 화면 확인(그림은 `--sky hdri`로 TestContent 쿠킹을 쓸 때 보인다) |
| SC3 | 그림을 입힌 삼각형, 섞는 방법, Prebaked 글꼴 | 네 backend의 픽셀 검사 |
| SC4 | 눌림 영역, `ScreenHitTarget` | 입력 시험(마우스, 두 손가락, 겹침) |
| SC5 | render target에 그리기 | 10장 시험, 견본의 두 팻말(바로 그린 것과 render target)이 같아 보임 |
| SC6 | Sparks([12장](#12-sparks에서-쓰기sc6)) | 스크립트로 그린 견본, 서버용 schema로도 컴파일됨 |
| SC6b | 런타임 머티리얼과 render target을 Sparks로 그리기, render target에 그리기([12.4절](#124-실행-중에-만든-그림과-render-target에-그리기sc6b)) | 스크립트 시험, 견본 화면 |

## 10. 시험

- 차례: priority, 등록 차례, 부르는 동안 더하기와 빼기(`WrongContext`), World가 먼저 끝남.
- 그리는 동안 플레이어를 빼거나 시점을 바꿈. World를 null로 부르면 앞 화면이 지워짐.
- 눌림 영역: 겹친 영역 셋, 막지 않는 누름과 그 놓음이 게임에 감, 밖에서 놓음, 누른 채 사라진 영역, 움직이는 영역과 멈춘 커서, 자른 영역, 두 손가락, 커서를 숨김, 위젯이 위에 있음.
- 플레이어 둘의 크기와 시점, 시점이 없는 플레이어, 숨긴 게임 UI, World를 바꿈.
- `Project`와 `Deproject`의 왕복, 카메라 뒤, 화면 밖, 원점에서 먼 월드 자리(배정밀도).
- 고르는 사각형: 걸침과 완전히 듦, 카메라에 걸친 상자.
- 함수마다 기록된 자리와 색. 0 크기, 음수, 유한하지 않은 값.
- UI 배율 1, 1.5, 2에서 같은 픽셀 자리.
- 글: 잰 크기와 그린 크기가 같음, 가운데 맞춤, 그림자, 외곽선, 줄바꿈, 글꼴을 읽는 중.
- 같은 그림이면 다시 그리지 않음. 색 하나만 바뀌어도 다시 그림.
- 상한을 넘음, 할당 실패 뒤 되살아남.
- 텍스처: 읽는 중, 실패, 쓰지 않아 놓음, 다시 그림.

## 11. 개정 기록

- 개정 11(2027-01-02): 12장에 SC6의 설계를 적었다. 스크립트의 기반은 컴포넌트이고, 서버에서도 컴파일되도록 UI에 의존하지 않는 Runtime 모듈에 둔다.
- 개정 13(2027-01-03): SC6b를 구현하며 맞췄다. 재정의가 없으면 Warning을 남긴다. 머티리얼이 대상을 읽는 것은 렌더 lane이 거절한다. 값을 바꾸는 머티리얼의 견본은 파라미터가 있는 UserInterface 시험 에셋과 함께 더한다.
- 개정 12(2027-01-03): 12.4절에 SC6b의 설계를 적었다. UI가 런타임 머티리얼을 그리는 길을 `UiAssetBrushes`에 두고, 스크립트 함수는 새 모듈 `ScreenCanvasScript`의 bridge가 더한다.
- 개정 9(2027-01-02): SC5를 구현하며 맞췄다. 그린 결과가 아니라 canvas의 호출을 적어 보낼 때마다 되풀이한다. 잘못되거나 읽지 못한 그림이 있으면 요청 전체를 오류로 끝내고, 올리지 않은 글리프와 아직 없는 게임 화면을 기다린다. 지우기는 `RenderTargetScene::Clear`에 맡겨 `options`를 뺐다.
- 개정 10(2027-01-02): SC5 리뷰를 반영했다. 묶음 안에서 바로 거절된 그리기를 묶음의 실패로 적고, 글리프는 이 그림의 것만 상한을 두어 기다린다. 글꼴 서비스나 에셋을 읽는 곳이 없는 화면도 끝낸다. 대상 에셋은 다 읽은 뒤에 부른다고 정하고, 5장의 시험 문단을 되돌렸다.
- 개정 8(2027-01-02): 7장에 SC5의 세부를 적었다. render target의 줄에 pass를 더하는 요청을 새로 두고, 대상의 형식마다 선형 출력 파이프라인을 만든다.
- 개정 7(2027-01-02): SC4를 구현하며 맞췄다. 판정하는 쪽을 거는 곳은 PlayerController가 아니라 World의 `GameplayWorldSubsystem`이다(PlayerController가 재생성되어도 다시 걸 필요가 없다). 같은 priority면 위에 그린 소스가 먼저다. 포인터마다 사건을 따로 보내고, 영역에서 시작한 누름의 놓음은 Actor에 보내지 않는다.
- 개정 6(2027-01-02): SC3 리뷰를 반영했다. 한 채널 텍스처를 압축 설정에 맞게 읽고, 거리장 글자의 칸을 외곽선만큼 넓히고, 유한하지 않은 글자 값을 거절한다.
- 개정 5(2027-01-02): SC3을 구현하며 맞췄다. 글꼴을 쥐는 곳과 놓는 때, 외곽선 두께의 단위와 한도, 마스크 글자를 삼각형으로 기록하는 까닭, 화소 시험의 자리를 적었다.
- 개정 4(2027-01-02): 5.3절에 SC3의 세부를 적었다. 점별 UV 기록, 섞는 방법 여섯의 식, 미리 구운 글꼴의 그리기를 정했다.
- 개정 3(2027-01-02): SC2를 구현하며 맞췄다. 소스를 부르는 동안의 오류는 `WrongContext`다(`DebugTextSource`와 같다). 기본 글꼴, 에셋을 주는 값, 고르는 조건, 범위 함수의 이름, 글자 저장소의 공유 방식을 정했다.
- 개정 2(2027-01-02): 사실 확인, 반례, 독립 설계의 세 검증을 반영했다. 눌림 영역을 `PlayerController`의 판정으로 바꿨다(SCD7). 플레이어 layer 안에 넣던 Element를 나란한 자리로 옮기고, 비우기를 그 자리에 맡겼다(SCD8). 시점은 사본으로 준다. 글자 저장소의 열쇠, 점선, 안전 영역, UE와 다른 점을 바로잡았다.
- 개정 1(2027-01-02): 초안.

## 12. Sparks에서 쓰기(SC6)

스크립트는 `ScreenCanvasComponent`를 상속하고 `ReceiveDrawScreen`을 재정의한다. 그리기 함수는 물려받은 것을 부른다. UE에서 블루프린트 `HUD`가 `ReceiveDrawHUD` 안에서 `DrawText`와 `DrawRect`를 부르는 것과 같다.

```text
class TargetMarks : ScreenCanvasComponent {
    @edit var Icon: Soft<Texture>?;
    var Shots: int = 0;

    override fn ReceiveDrawScreen(_: ScreenDrawInfo): Result<void> {
        let at = Project(Owner.Location);
        if (at.InFront) {
            DrawTexture(Icon, at.Position, vec2(32.0, 32.0), ScreenImageStyle());
            DrawText("Target", at.Position, ScreenTextStyle(CenterX: true, Shadow: true));
        }

        AddHitArea("Fire", vec2(20.0, 20.0), vec2(120.0, 40.0), ScreenHitOptions());
    }

    override fn ReceiveHitArea(hit: ScreenAreaHit): Result<void> {
        if (hit.Kind == ScreenHitEventKind.Released && hit.Inside && !hit.Cancelled) { Shots += 1; }
    }
}
```

### 12.1 모듈

플러그인에 모듈을 하나 더 둔다.

| 모듈 | 종류 | 담는 것 |
|---|---|---|
| `ScreenCanvasBase` | Runtime | `ScreenCanvasComponent`, 스크립트에 보이는 값과 enum, 그리는 쪽의 인터페이스 `ScreenCanvasPainter`, World의 목록 `ScreenCanvasComponentList` |
| `ScreenCanvas` | ClientOnly | 지금의 것. `ScreenCanvasPainter`를 `ScreenCanvas`로 구현하고 목록의 컴포넌트를 소스로 건다 |

기반 클래스를 ClientOnly 모듈에 두면 Server 타깃의 스크립트 schema에 그 타입이 없어, 상속한 스크립트가 서버용으로 컴파일되지 않는다. 컴포넌트는 서버에도 있고 거기서는 `ReceiveDrawScreen`이 불리지 않는다. `ScreenCanvasBase`는 UI 모듈에 의존하지 않는다.

- 이 컴포넌트를 쓰는 게임은 플러그인을 서버 타깃에도 켠다. 타입이 한쪽에만 있으면 레벨과 복제가 어긋난다.
- 쿠킹하는 Commandlet과 에디터(RocksStrata)의 플러그인 목록에도 더한다. 그 타입을 모르면 컴포넌트를 둔 레벨과 prefab을 읽지 못한다.
- 컴포넌트는 `Component`에서 바로 파생한다. 직접 놓는 것이 아니므로 `Abstract`다. C++ 코드는 지금처럼 `ScreenCanvasSource`를 쓴다. C++에서 이 컴포넌트를 상속해 그리는 것은 지원하지 않는다. 재정의했는지를 스크립트의 것만 알 수 있다.

`ScreenPoint`, `ScreenRay`, `ScreenHitOptions`, `ScreenHitEventKind`는 `ScreenCanvasBase`로 옮겨 리플렉션하고 C++와 스크립트가 함께 쓴다. 나머지 C++ 옵션은 UiCore의 타입을 담으므로 스크립트용 값을 따로 둔다.

### 12.2 부르는 차례

- 컴포넌트는 활성이 되면(`OnEnable`) `ScreenCanvasComponentList`에 들고 비활성이 되면 빠진다. 목록은 핸들만 갖는다.
- `ScreenCanvasSubsystem`은 플레이어의 화면을 그리기 전에 목록을 자기 소스와 맞춘다. 소스가 비었는지 보는 것보다 먼저 한다. 컴포넌트마다 자기가 소유한 어댑터를 소스로 건다. 어댑터는 컴포넌트의 핸들만 쥐고, 부를 때마다 살아 있고 활성이며 시작했는지(`Playing`)를 다시 본다. 그래서 `on Start`보다 먼저 그리지 않고, 다음 맞추기 전에 온 눌림 사건도 없어진 객체를 부르지 않는다.
- 스크립트가 그리는 도중에 낸 `SetEnabled`와 `RequestDestroy`는 `ReceiveDrawScreen`이 끝난 직후에 적용된다. 아직 다른 소스를 그리는 중이지만 바뀌는 것은 컴포넌트 목록뿐이고, 소스는 다음 맞추기에서 바뀐다. 분할 화면이면 다음 플레이어의 화면부터 보인다.
- 컴포넌트의 `priority`가 C++ 소스의 `priority`와 같은 차례에 든다. 바꾸면 다음 맞추기에서 자리만 옮긴다. 누르고 있던 영역은 그대로다.
- 플레이어마다 한 번 부른다. `ScreenDrawInfo`는 화면 크기, UI 배율, 플레이어의 번호, 카메라 자리, 그 플레이어의 `PlayerController`(`Controller`)와 조종하는 Pawn(`PlayerPawn`)이다. 자기 플레이어에게만 그리려면 `info.PlayerPawn`을 `Owner`와 견준다. UE의 HUD는 플레이어마다 하나라 이 비교가 없다.
- 일시 정지 중에도 부른다. 편집 World에서는 부르지 않는다.
- 재정의하지 않은 컴포넌트는 부르지 않는다.
- 재정의가 실패하면(`Result`의 실패나 스크립트의 중단) 그때까지 그린 것은 남기고 컴포넌트마다 Warning을 한 번 남긴다. C++ 기본 구현은 `DependencyFailed`를 돌려준다. 중단한 재정의는 기본 구현으로 떨어지므로, 성공을 돌려주면 중단을 알 수 없다.
- 중단이 짧은 사이에 세 번 쌓이면 스크립트 런타임이 그 컴포넌트를 격리한다. `Tick`과 다른 이벤트도 멈춘다. 분할 화면은 한 프레임에 여러 번 센다. 계속할 수 있는 잘못은 `Error`를 돌려준다.
- 눌림 영역의 사건은 `ReceiveHitArea`로 온다. 꺼졌거나 파괴를 기다리는 컴포넌트에는 보내지 않는다. 그래서 누른 채 꺼지면 놓음을 받지 못한다. 누름을 기억하는 스크립트는 `on Disable`에서 지운다.

### 12.3 함수

자리와 크기는 픽셀이고 사각형은 왼쪽 위와 크기로 준다. 스크립트에 `Box2`가 없다.

| 함수 | C++ |
|---|---|
| `DrawText(text, position, style: ScreenTextStyle)` | `DrawText` |
| `MeasureText(text, style): vec2` | `MeasureText` |
| `DrawLine(from, to, color, thickness)` | `DrawLine` |
| `DrawDashedLine(from, to, color, dashLength, thickness)` | `DrawDashedLine` |
| `DrawPolyline(points: Array<vec2>, color, thickness)` | `DrawPolyline` |
| `FillRect(position, size, color)` | `FillRect` |
| `DrawBox(position, size, color, thickness, dashLength)` | `DrawBox` |
| `FillPolygon(center, radius: vec2, sides, color)` | `FillPolygon` |
| `FillTriangles(points: Array<ScreenTrianglePoint>, blend: ScreenBlend)` | `FillTriangles` |
| `DrawTexture(texture: Soft<Texture>?, position, size, style: ScreenImageStyle)` | `DrawTexture` |
| `DrawMaterial(material: Soft<MaterialBase>?, position, size, style)` | `DrawMaterial` |
| `DrawTriangles(texture: Soft<Texture>?, points, blend)` | `DrawTriangles` |
| `DrawMaterialTriangles(material: Soft<MaterialBase>?, points)` | `DrawMaterialTriangles` |
| `Preload(texture: Soft<Texture>?): bool`, `PreloadMaterial(material): bool` | `Preload` |
| `Project(location): ScreenPoint` | `Project` |
| `Deproject(pixel): Result<ScreenRay>` | `Deproject` |
| `SelectActors(from, to, type: Class<Actor>?, fullyEnclosed, collidingOnly): Array<Actor>` | `SelectActorsInRectangle` |
| `AddHitArea(name, position, size, options: ScreenHitOptions)` | `AddHitArea` |
| `PushClip(position, size)`, `PushTransform(offset, rotation, scale)`, `Pop()` | `Clip`, `Transform` |

- 모든 인자를 적는다. 리플렉션한 함수에는 기본 인자와 오버로드가 없다.
- 에셋은 `Soft<T>?`로 받는다. 스크립트 런타임은 리플렉션 함수가 에셋을 객체 참조로 받는 것을 거절한다. canvas도 에셋의 번호만 쓰고 스스로 읽는다. 그래서 처음 몇 프레임은 보이지 않을 수 있다(C++와 같다). `Soft`는 타입을 바꾸어 넘길 수 없으므로 render target 에셋을 그릴 필드도 `Soft<Texture>?`로 선언한다.
- `Texture`에는 2D 텍스처와 render target 에셋을 줄 수 있다. 다른 종류(큐브 등)는 잘못된 값이다. 에셋이 null이면 아무것도 그리지 않는다(UE와 같다). 에셋 안의 객체를 가리키는 참조는 잘못된 값이다.
- `PushClip`과 `PushTransform`은 마지막 것부터 `Pop`으로 끝낸다. `ReceiveDrawScreen`이 끝날 때 남은 것은 대신 끝내고 Warning을 한 번 남긴다. 빈 `Pop`도 Warning 한 번이다. 이렇게 해야 한 컴포넌트의 자르기가 다음 소스로 새지 않는다.
- 모두 자기 `ReceiveDrawScreen` 안에서만 듣는다. 그리는 쪽은 컴포넌트마다 걸므로, 한 컴포넌트가 그리는 중에 다른 컴포넌트의 함수를 부르는 것도 밖이다. 밖에서 부르면 아무것도 하지 않고 컴포넌트마다 Warning을 한 번 남긴다. 값을 주는 함수는 0이나 빈 값, `Deproject`는 `WrongContext`다. 예외가 하나 있다. 그리는 도중에 자기를 끄거나 파괴하면 `on Disable`이 그리기가 끝나기 직전에 불리므로, 거기서 그린 것도 그 프레임에 나온다.
- 잘못된 값의 처리는 C++와 같다(5장).

`ScreenTextStyle`은 글꼴 에셋, typeface, 크기, 배율, 자간, 색, 가운데 맞춤 둘, 그림자, 외곽선, 줄바꿈 폭이다. `ScreenImageStyle`은 UV의 시작과 끝, 색, 회전, 축, 섞는 방법이다. 적지 않은 필드는 C++의 기본값이다. 색 필드의 스크립트 이름은 `Tint`다(`Color`는 Sparks의 타입 이름이다).

### 12.4 실행 중에 만든 그림과 render target에 그리기(SC6b)

`RenderTarget`과 `DynamicMaterial`은 Sparks의 유지 자원이라 리플렉션 함수의 인자가 될 수 없다. 플러그인의 bridge([ScriptRuntime 59장](ScriptRuntime/59-PluginBridges.ko.md))가 host 함수로 더한다.

| 함수(`ScreenCanvasComponent`) | 하는 일 |
|---|---|
| `DrawRenderTarget(target: RenderTarget?, position, size, style: ScreenImageStyle)` | 만들거나 연 render target을 그린다 |
| `DrawDynamicMaterial(material: DynamicMaterial?, position, size, style)` | 실행 중에 값을 바꾸는 UserInterface 머티리얼을 그린다 |
| `DrawRenderTargetTriangles(target, points, blend)`, `DrawDynamicMaterialTriangles(material, points)` | 점 셋마다 삼각형 하나 |
| `PaintRenderTarget(target: RenderTarget?)` | 그 자리에서 `ReceivePaintRenderTarget(size: vec2)`를 한 번 부르고, 그동안의 그리기를 target에 남긴다(7장) |

```text
on Start() {
    Sign = World.Rendering.CreateRenderTarget(256, 64, RenderTargetTextureFormat.RGBA8Srgb);
    PaintRenderTarget(Sign);
}

override fn ReceivePaintRenderTarget(size: vec2): Result<void> {
    FillRect(vec2(0.0, 0.0), size, Color(A: 1.0));
    DrawText("Gate 7", size * 0.5, ScreenTextStyle(CenterX: true, CenterY: true));
}
```

UE의 `UCanvasRenderTarget2D::UpdateResource`와 `ReceiveUpdate`에 대응한다. UE는 render target의 파생 클래스지만 여기서는 컴포넌트가 그린다. 부르는 동안 실행이 이어지므로, 여러 곳에 그리는 스크립트는 부르기 전에 자기 필드에 무엇을 그릴지 적는다.

**스크립트 쪽 규칙.**

- null이면 아무것도 하지 않는다. 그리기 함수의 나머지 규칙은 12.3절과 같다.
- `ReceivePaintRenderTarget`을 재정의하지 않은 컴포넌트는 Warning 한 번을 남기고 아무것도 그리지 않는다. 부른 쪽의 실수이므로 조용히 넘기지 않는다.
- `PaintRenderTarget`은 컴포넌트가 꺼져 있거나 시작하기 전에도, `ReceiveDrawScreen` 안에서도 부를 수 있다. 끝나면 앞의 그리는 쪽으로 돌아간다. `ReceivePaintRenderTarget` 안에서 자기의 것을 다시 부르면 거절한다(`WrongContext`).
- 재정의가 실패하거나 중단하거나, 넣은 자르기를 빼지 않고 끝나면 아무것도 그리지 않는다. render target의 그림은 한 번 그리고 남으므로 반쯤 그린 것을 남기지 않는다(7장).
- 바로 안 오류는 컴포넌트마다 Warning 한 번이다. 나중의 실패는 render target의 줄이 알린다. 연 에셋을 읽는 중이면 `NotReady`다. `target.IsReady()`를 본 뒤에 부른다.
- 서버에는 그리는 쪽이 없다. 재정의를 부르지 않고 Warning도 없이 끝난다(`RenderTarget.Draw`와 같다).

**모듈.** `ScreenCanvasScript`(Runtime)를 더한다. bridge와 선언 파일(`ScreenCanvasScript.sparkbind.json5`)만 둔다. `ScreenCanvasBase`는 스크립트 런타임에 의존하지 않는다. 컴포넌트는 bridge가 부를 C++ 함수(`RenderTargetRef`와 `RuntimeMaterialId`를 받는 것)를 공개한다. `PaintRenderTarget`은 목록 Subsystem에 걸린 `ScreenTargetPainter`로 가고, `ScreenCanvasSubsystem`이 그것을 구현해 건다.

**UI가 런타임 머티리얼을 그리는 길.** 지금 `UiAssetBrushes`는 에셋만 푼다. 실행 중 render target과 같은 모양으로 `ui::UiAssetKeyOf(RuntimeMaterialId)`를 더한다. canvas만이 아니라 `Image` 같은 위젯도 같은 키를 쓴다.

- 값과 텍스처는 장면 연결의 `RuntimeMaterialRenderCache`가 푼다. 부모 테이블에 값을 덮는 일, 텍스처 준비, 없는 파라미터의 Warning, 부모의 새 판이 모두 거기에 있다. UI는 그 사본에서 값을 복사하므로 렌더러에 보냈다는 표시(`MarkSent`)를 하지 않는다. 장면이 같은 머티리얼을 그려도 서로 영향이 없다.
- 호스트가 연결을 만든 뒤 `UiAssetBrushes::AttachRuntimeMaterials(&connection.RuntimeMaterials())`로 잇고, 연결을 없애기 전에 뗀다. 잇지 않은 호스트에서는 그런 키가 `Unsupported`다.
- `UiAssetBrushes::Update`가 먼저 캐시를 새로 맞춘다. 그래서 게임 프레임이 끝난 뒤 `Update`를 부르는 호스트(게임)는 그 프레임에 바꾼 값을 바로 그린다. 먼저 부르는 호스트(에디터 셸)는 한 프레임 늦다.
- 값만 바뀌면 UI 머티리얼의 번호를 지키고 값만 보낸다(`UpdateMaterial`). 부모가 새 판이면 다시 만든다. 이것을 알도록 캐시가 사본마다 번호를 준다(`RuntimeMaterialRenderCache::ValuesRevision`).
- 텍스처 칸은 에셋과 render target을 받는다. 렌더 lane에 직접 만든 텍스처(지형 weightmap)는 `Unsupported`다. 정한 텍스처를 쓸 수 없으면 에셋 머티리얼처럼 통째로 Failed다. 값을 고치면 다시 본다. 쓰지 않게 된 텍스처는 바로 놓는다(에셋 머티리얼과 달리 그 판을 쥔 동적 인스턴스가 없다).
- 키는 사용자가 되지 않는다. 만든 쪽이 놓으면 이미 그리던 것은 마지막 값으로 남는다.
- `UiAssetResolver::CreateDynamicMaterial`은 런타임 머티리얼 키를 받지 않는다(`InvalidArgument`). 값은 저장소에서 바꾼다.

**C++ canvas.** `DrawMaterial`과 `DrawMaterialTriangles`에 `RuntimeMaterialId`를 받는 것을 더한다. 화면은 프레임 끝의 값을 그린다. 한 프레임에 값을 바꿔 가며 여러 번 그려도 모두 마지막 값이다(UE도 그렇다). render target에 그릴 때는 부른 때의 값이다(7장): 요청이 값의 사본(`RuntimeMaterialStore::CaptureValues`)을 만들어 끝날 때까지 쥔다. 사본은 요청 안에서 머티리얼과 값의 판마다 하나라, 값을 바꾸지 않고 여러 번 그리면 하나를 함께 쓴다. 없는 머티리얼은 `InvalidArgument`다.

### 12.5 시험

- 컴포넌트: 재정의를 부름, 재정의하지 않으면 부르지 않음, 시작하기 전, 꺼짐, 주인 Actor가 꺼짐, 파괴, 그리는 도중에 자기를 끄거나 파괴하거나 새 컴포넌트를 더함, `priority`로 C++ 소스와 섞인 차례, 플레이어 둘의 `info`.
- 함수마다 C++로 그린 것과 같은 기록. null 에셋, 잘못된 종류의 텍스처, 남은 `PushClip`, 빈 `Pop`, 밖에서 부름.
- 사건: 누름과 놓음, 꺼진 컴포넌트, 사건 안에서 자기를 파괴.
- 프로그램을 다시 읽은(reload) 뒤에도 그림과 사건이 이어짐. 중단한 재정의의 남은 자르기가 다음 소스로 새지 않음.
- 화면 없이(전용 서버처럼 `ScreenCanvas` 모듈 없이) 컴포넌트가 생기고 없어짐.
- SC6b: 런타임 머티리얼의 키가 값, 텍스처, render target을 풂. 값만 바꾸면 번호가 그대로이고 부모의 새 판이면 바뀜. 없는 번호, 연결이 없는 호스트, lane 텍스처, 읽지 못한 텍스처와 고친 뒤. render target에 그린 뒤 값을 바꾸거나 머티리얼을 놓아도 부른 때의 값. 사본의 수와 놓기.
- SC6b 스크립트: 네 그리기와 `PaintRenderTarget`이 C++와 같은 기록을 남김, null, 놓은 값, 밖에서 부름, `ReceiveDrawScreen` 안에서 부른 뒤 화면 그리기가 이어짐, 자기 안에서 다시 부름, 실패한 재정의, 서버.
- 스크립트: 모든 함수를 부르는 예제를 컴파일해 실제 Engine에 링크한다. 컴파일만으로는 런타임이 거절하는 인자가 드러나지 않는다. 같은 예제를 `ScreenCanvas` 모듈의 schema가 없는 구성(서버)으로도 컴파일한다.
