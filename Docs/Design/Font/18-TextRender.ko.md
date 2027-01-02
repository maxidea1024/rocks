# 글꼴 설계 — 18. 월드 공간 글자(`TextRenderComponent`)

[목차](README.ko.md)

## 18. `TextRenderComponent`(컴포넌트 목록 CM5)

레벨에 놓는 3D 글자다. [7.3절](07-Consumers.ko.md)의 계약을 구현 설계로 옮긴다. **상태: TX1(글자 배치)과 TX2(컴포넌트)를 구현했다. 페이지를 나눠 주는 TX3a와 편집기 몫(TX4의 18.9절), 기본 글꼴도 썼다. 렌더 쪽이 페이지를 읽는 TX3b와 글자 머티리얼도 썼다. 빌드와 시험, 화면 확인은 남았다.**

UE 근거는 `Runtime/Engine`의 `Classes/Components/TextRenderComponent.h`와 `Private/Components/TextRenderComponent.cpp`(아래 `TRC`)다. `TextRenderActor`의 생성자도 `TRC` 37–67행에 있다.

### 18.1 범위

- 미리 구운 글꼴(Prebaked)만 그린다. UE와 같다. 셰이핑이 없으므로 아랍 문자의 연결형, 결합 문자의 자리 맞춤, 오른쪽에서 왼쪽 쓰기는 되지 않는다. 이런 글자는 월드 위젯(`WorldWidgetComponent`)으로 그린다.
- 자동 줄바꿈은 없다. 줄은 글에 적은 줄바꿈으로만 나뉜다(UE와 같다).
- 글자마다 삼각형 둘인 평면 메시다. 두께는 없다.
- UE의 보기 플래그 `TextRender`(글자만 끄고 켬)는 넣지 않는다. 렌더 쪽에 프리미티브 종류별 보기 플래그가 아직 없다. 생기면 그 목록에 더한다.

### 18.2 모듈

새 모듈 `Engine/Source/Runtime/WorldText`에 둔다.

```text
WorldText → { WorldIntegration, Font, Localization } → { World, Material, Texture, RenderBase, … }
```

- 전용 서버도 링크한다. 레벨에 든 컴포넌트를 읽어야 하기 때문이다. 글꼴 라이브러리(`TextLayoutBackend`)와 UI 모듈에는 의존하지 않는다.
- `WorldIntegration`에 넣지 않는다. 넣으면 메시를 쓰는 모든 모듈이 `Font`와 `TextLayout`에 의존한다.
- `GameFonts`에 넣지 않는다. 그 모듈은 `ClientOnly`다.
- 글자 배치 함수는 Font 모듈에 둔다(18.4절). Canvas(FP5)와 글꼴 편집기도 쓴다.

### 18.3 컴포넌트

`class TextRenderComponent : public MeshComponent`. UE는 `UPrimitiveComponent`에서 파생한다. Rocks에서 실행 중 메시(`SceneMesh`)를 그리는 길은 `MeshComponent`에 있다(`WorldWidgetComponent`와 같다). 생성자가 `castShadow`·`useAsOccluder`·`canEverAffectNavigation`·`generateOverlapEvents`를 거짓으로 되돌리고, `DefaultCollisionProfileName()`이 `NoCollision`을 준다. 모두 UE의 기본값이다.

| 필드 | 형 | 기본값 | UE |
|---|---|---|---|
| `text` | `Text`(여러 줄) | `Loc("WorldText.DefaultText", "Text")` | `Text` |
| `font` | `SoftObjectRef<Font>` | 엔진 글자 글꼴(18.8절) | `Font` |
| `horizontalAlignment` | `TextRenderHorizontalAlignment` `Left`·`Center`·`Right` | `Left` | `HorizontalAlignment` |
| `verticalAlignment` | `TextRenderVerticalAlignment` `TextTop`·`TextCenter`·`TextBottom`·`QuadTop` | `TextBottom` | `VerticalAlignment` |
| `textColor` | `Color`(정점 색) | 흰색 | `TextRenderColor` |
| `xScale`·`yScale` | `float` | 1 | `XScale`·`YScale` |
| `worldSize` | `float`(cm) | 26 | `WorldSize` |
| `horizontalSpacing`·`verticalSpacing` | `float`(글꼴 화소, Advanced) | 0 | `HorizSpacingAdjust`·`VertSpacingAdjust` |
| `alwaysRenderAsText` | `bool`(Advanced, Rendering) | 거짓 | `bAlwaysRenderAsText` |

`alwaysRenderAsText`는 선행 3(18.12절) 뒤에 더한다. 그 전에 넣으면 켜도 아무 일이 없는 필드가 된다. `font`의 기본값은 `EngineTextFontId`(`Font/EngineFontAssets.h`)다. 슬롯 0의 기본값은 `EngineTextMaterialId`다(18.8절).

- **머티리얼은 `MeshComponent`의 슬롯 0 하나에만 저장한다.** `textMaterial` 필드는 두지 않는다. `SetTextMaterial(m)`은 `SetMaterial(0, m)`이고, 읽는 쪽은 다른 메시처럼 `OverrideMaterial(0)`을 쓴다. 비었으면 `MeshSlotMaterial(0)`이 엔진의 불투명 글자 머티리얼을 준다. `NumMaterials()`는 1로 재정의한다. 기반은 메시의 구간 수를 주므로 페이지가 둘이면 슬롯도 둘로 보인다.
  - UE도 저장하는 곳은 하나다(`SetMaterial(0)`이 `TextMaterial`을 바꾼다. `TRC` 1322). 필드를 따로 두면 `SetRuntimeMaterial`이나 `SetScalarOnMaterials`가 override를 저장한 뒤로 `textMaterial`을 바꿔도 화면이 그대로다.
- **`worldSize`는 글꼴 높이(18.4절)가 월드에서 차지할 길이다.** 배율은 `worldSize × xScale ÷ 글꼴 높이`이고 세로는 `yScale`이다. UE는 `1 ÷ 가장 큰 칸`을 `InvDefaultSize`로 저장한다. 여기서는 저장하지 않고 글꼴에서 읽는다(18.10절 1).
- `worldSize`의 UE 기본값은 기본 글꼴 에셋이 정하고(글꼴이 없으면 30), 그 에셋은 소스 저장소에 없다. 26은 이 설계가 정한 값이다.
- **값의 범위.** setter는 유한하지 않은 값을 `InvalidArgument`로 거절한다. 편집하거나 읽은 값이 유한하지 않으면 `SettleEditedField`와 배치가 그 필드의 기본값을 쓴다. 배율의 곱이 0이거나 넘치면 그리지 않고, 넘칠 때만 Warning을 한 번 남긴다.
- **음수 배율은 그 축으로 뒤집은 글자다.** 배치는 절댓값으로 하고 부호는 정점을 만들 때 곱한다. 한 축만 음수면 삼각형의 순서와 `bitangentSign`도 뒤집어 +X에서 보이게 한다(18.10절 5).
- setter는 모두 `ScriptCallable`이다. `TextLocalSize()`와 `TextWorldSize()`는 `(0, 폭, 높이)`를 준다. 월드 크기는 회전한 상자를 감싸는 축 정렬 상자의 크기다. 컬링을 위한 경계 배율은 곱하지 않는다(UE는 곱한다).
- `IsReadyToStart`는 첫 글꼴의 로드가 끝날 때까지 거짓이다. 그래서 `OnStart`에서 부른 크기 함수가 맞는 값을 준다. 로드가 실패했거나 `font`가 비었으면 기다리지 않는다.

`TextRenderActor`는 뿌리가 `TextRenderComponent`인 Actor다. UE는 편집기에서만 보이는 billboard 컴포넌트를 붙인다. 여기서는 다른 Actor처럼 `Actor::RootEditorSprite`가 아이콘을 준다([RocksStrata](../RocksStrata/README.ko.md) 45.3절). 아이콘 에셋이 생기는 TX4에서 넣는다.

### 18.4 글자 배치

Font 모듈에 `Font/PrebakedTextLayout.h`를 둔다. 글꼴 편집기의 `LayPrebakedText`(EditorFont)를 옮기고 여러 줄로 넓힌다. 문자를 고르는 규칙이 두 곳에 있으면 편집기의 미리보기와 게임이 달라진다.

```cpp
struct PrebakedTextOptions {
    Vec2 scale{1.0f, 1.0f};         // 0보다 크다. 뒤집기는 부르는 쪽이 한다
    float horizontalSpacing = 0.0f; // 글꼴 화소
    float verticalSpacing = 0.0f;
    PrebakedTextAlignment alignment = PrebakedTextAlignment::Left;
    // None은 줄을 나누지 않는다(편집기의 미리보기 줄).
    PrebakedLineBreaks lineBreaks = PrebakedLineBreaks::NewLines; // None·NewLines·NewLinesAndBreakTag
};

// 오류: UTF-8이 아닌 글, 0 이하이거나 유한하지 않은 배율, 유한하지 않은 간격 InvalidArgument,
// 자리가 float을 넘침 Overflow, 할당 실패.
Result<void> LayPrebakedText(const PrebakedFontMetrics& font, StringView text,
                             const PrebakedTextOptions& options, PrebakedTextLayout& out) noexcept;
```

- **글꼴 높이**는 `ascent + descent`(화소)와, 올바른 칸의 `verticalOffset + sizeV`의 최댓값 가운데 큰 쪽이다. 0이면 그릴 것이 없는 글꼴이므로 빈 배치를 준다.
- **줄 높이는 모든 줄이 같다**: `max(글꼴 높이 + verticalSpacing, 0) × scale.y`. 빈 줄도 같다. UE와 다르다(18.10절 2).
- **줄바꿈.** `\n`, `\r\n`, `\r`이고, 컴포넌트는 UE처럼 `<br>`도 줄바꿈으로 읽는다. 글 끝의 줄바꿈은 줄을 더하지 않는다(UE와 같다).
- **글자.** 16.3절의 "그리는 규칙"과 "없는 문자"를 쓴다. `(kerning + horizontalSpacing) × scale.x`는 같은 줄에 앞 글자가 있고 자신이 공백류가 아닌 글자의 앞에 더한다. 16.3절에 따라 지나가는 제어 문자는 없는 것으로 친다.
- **줄 폭**은 펜이 간 가장 먼 자리다. 간격이 음수여도 줄지 않는다. 가로 정렬은 줄마다 이 폭으로 한다.
- `PrebakedFontMetrics`는 문자 표, 페이지 크기, 커닝, 글꼴 높이를 담은 읽기 전용 사본이다. 컴포넌트는 에셋을 쥔 채 읽을 수 없고(에셋은 다른 Registry의 객체다) 같은 글꼴을 쓰는 컴포넌트들이 하나를 나눠 가진다.
- 편집기의 미리보기 줄은 `lineBreaks` = `None`, `verticalSpacing` = `leading`으로 부른다. 글자의 자리는 옮기기 전과 같다. 높이는 가장 깊은 칸까지 넓어질 수 있고, 음수 `leading`은 0으로 본다.

### 18.5 그리기

**메시.** 칸의 왼쪽 위가 `(left, top)`, 오른쪽 아래가 `(right, bottom)`이면 정점은 `(0, -left, -top)`, `(0, -right, -top)`, `(0, -left, -bottom)`, `(0, -right, -bottom)`이다. tangent는 `(0, -1, 0)`, 법선은 `(1, 0, 0)`이고 쌍법선은 `(0, 0, -1)`이다. 글자는 +X에서 볼 때 바로 읽힌다. 삼각형은 `(0, 3, 1)`, `(0, 2, 3)`이다(UE의 V00·V11·V10과 V00·V01·V11). 세로 정렬은 정점에 넣는다.

| 정렬 | 정점 Z에 더하는 값 |
|---|---|
| `TextTop` | 0 |
| `TextCenter` | 전체 높이 ÷ 2 |
| `TextBottom` | 전체 높이 |
| `QuadTop` | -줄 높이 |

UE는 세로 정렬을 render matrix로 한다. 결과는 같고, 정점에 넣으면 컴포넌트의 변환과 렌더 장면의 변환이 갈라지지 않는다.

**구간.** 글자 순서대로 놓고 페이지가 바뀔 때마다 `SceneMesh` 구간을 나눈다(UE의 batch와 같다). 페이지로 모으지 않는다. 칸은 서로 겹칠 수 있어(음수 `horizontalOffset`, 넓힌 칸, 음수 간격) 반투명한 외곽선이나 그림자의 덮는 순서가 달라진다. 그릴 칸이 없는 문자(공백)는 구간을 나누지 않는다.

그릴 칸이 하나도 없는 글(빈 글, 공백만)은 오류가 아니라 메시가 없는 상태다. `SceneMesh`를 만들지 않는다.

**다시 만들기.** 번호 둘을 따로 센다. 배치의 판은 글·글꼴·정렬·배율·간격·색이 바뀔 때 오르고, 메시는 자신이 담은 배치의 판을 적어 둔다. 크기 함수가 배치를 먼저 새로 놓아도 메시가 낡았다는 사실은 남는다. 한 프레임에 여러 번 바꿔도 메시는 한 번 만든다.

- 배치를 낡게 하는 곳은 함수 하나이고, `InvalidateBounds`를 함께 부른다. 빠지면 `Bounds()`가 앞 상자를 계속 준다.
- `WantsSystemState(Render)`는 늘 참이다(`DynamicMeshComponent`와 같다). 그릴 칸이 없으면 render state는 있고 프리미티브만 없다. 그래서 빈 글로 시작한 컴포넌트도 `MarkRenderStateDirtyIfPresent`로 나타난다.
- 바뀐 컴포넌트는 `TextRenderSubsystem`에 이름을 올리고, subsystem이 프레임에 한 번 맞춘다. 게임은 `OnFrameEnd`라 그 프레임에 바꾼 값이 같은 프레임에 보인다. 편집 월드는 `TickInEditor`의 `OnTick`이다. subsystem이 없는 월드에서는 render state를 다시 만들게 표시한다.
- 렌더 장면이 없거나 숨은 컴포넌트는 메시를 만들지 않는다. 다시 보일 때 지금 값으로 만든다.
- **`SceneMesh::UpdateVertices`로 값만 바꾸는 것은 정점 수, 구간의 범위와 페이지 번호, 글꼴의 판, 뒤집기가 모두 같을 때뿐이다.** 머티리얼이 바뀌면 `MeshComponent`가 render state를 다시 만들게 하므로 이 길에 오지 않는다. 페이지 머티리얼도 그때 다시 쥔다. 점수의 숫자가 바뀌는 경우다. 이때는 render state를 다시 만들지 않는다. 그 밖에는 새 `SceneMesh`를 만든다. 새 머티리얼이 준비될 때까지 장면은 앞 메시를 옛 페이지로 계속 그리므로, 그 메시를 고치면 옛 페이지에 새 UV가 찍힌다.

**경계.** 정렬에 쓴 상자와 칸들의 상자를 합친 것이다. 칸은 글자의 폭을 넘을 수 있어(16.3절) 정렬 상자만 쓰면 가장자리에서 글자가 사라진다.

레벨을 저장할 때 글꼴을 읽지 않았으면 크기를 알 수 없다. `TryLocalBoundsFromAssets`는 에셋의 상자만 묻는데 글자의 크기는 문자 표가 정한다. 그래서 묻는 접점(`ComponentAssetBoundsSource`)을 넓힌다.

- 접점이 상자뿐 아니라 에셋의 타입이 만든 읽기 전용 사본도 돌려준다(`ComponentAssetBoundsSource::FindData(asset, type)`). World는 Font를 모르므로 사본은 ObjectRuntime에 두는 작은 기반 형 `AssetBoundsData`로 넘긴다(`ComponentAssetShared`는 EngineAssets에 있어 쓸 수 없다). 에셋이 물은 타입이 아니면 null이라, 받은 쪽은 그 타입의 사본으로 바로 읽는다.
- 글꼴의 사본은 `FontBoundsData`이고 `PrebakedFontMetrics`를 담는다. 그릴 수 없는 글꼴이면 비어 있다. 컴포넌트가 글꼴을 읽을 때와 같은 함수(`ReadPrebakedFontMetrics`)로 채워 둘의 판단이 갈리지 않는다. `TryLocalBoundsFromAssets`가 그것으로 글을 놓아, 글꼴을 읽은 뒤와 같은 상자를 낸다. 경계를 읽는 쪽(`AssetBoundsReader`)은 에셋 16개마다 패키지를 닫으므로 사본은 에셋 객체를 가리키지 않는다.
- 글꼴을 바꾼 뒤 새 글꼴을 기다리는 동안에도 묻는다. 그때 화면은 앞 글꼴로 그리지만 저장하는 상자는 새 글꼴의 것이다.
- 사본을 만드는 확장은 `AssetBoundsHook` 옆에 새 종류(`AssetBoundsDataExtension`)로 더하고 FontTools가 Font에 건다(`RegisterFontTypeHooks`). 메시의 것은 그대로다. [월드 스트리밍](../WorldStreaming/README.ko.md) 2.5.1절을 함께 고친다.
- 마지막 크기를 저장 필드에 두지 않는다. prefab 에셋의 저장은 그 값을 채우지 않아 레벨에 놓은 글자마다 override가 생기고, 글꼴을 읽지 않은 채 글을 바꿔 저장하면 옛 상자가 남는다.
- 저장되는 상자는 원문으로 잰 크기다. 번역문이 더 길면 그 글자가 든 셀이 늦게 로드될 수 있다. 여유는 두지 않는다. 번역문의 길이를 저장할 때 알 수 없고, 어림한 여유는 모든 셀을 일찍 읽게 한다.

**머티리얼.** 구간마다 페이지 텍스처가 다르므로 페이지마다 런타임 머티리얼이 하나 있어야 한다. 월드의 `TextRenderSubsystem`이 (부모 머티리얼, 페이지 텍스처)로 나눠 준다. 같은 글꼴과 머티리얼을 쓰는 글자 천 개가 머티리얼 하나를 쓴다.

- 글꼴의 판은 열쇠에 넣지 않는다. 다시 구워도 페이지 텍스처의 에셋 번호는 그대로이고, 텍스처의 새 판은 렌더 쪽 사본이 스스로 바꾼다(`NoteRefreshed`). 판을 넣어도 새 머티리얼이 가리키는 텍스처는 같다.

- subsystem의 생성 조건은 `WorldSubsystemWithPreview`다. 프리팹 편집과 썸네일의 Preview World도 글자를 그린다. 렌더 장면이 없는 월드에서는 머티리얼을 만들지 않는다.
- 컴포넌트가 render state를 가진 동안 사용자 하나로 쥔다. 마지막 사용자가 놓은 머티리얼은 바로 지우지 않고 subsystem이 다음에 글자를 맞출 때 지운다. render state를 다시 만드는 일은 없애고 만드는 순서라, 바로 지우면 글이 바뀔 때마다 새 머티리얼이 준비되기를 기다린다. 숨은 컴포넌트는 render state를 다시 만들지 않으므로 다시 만들 때만 놓으면 남는다. UE는 정리 주기(10초)마다 두 번 이어서 쓰이지 않은 것을 지운다.
- `SectionMaterial(구간)`이 그 구간의 페이지 머티리얼을 준다. 구간이 여럿이어도 페이지가 같으면 머티리얼도 같다.
- **부모의 모든 글꼴 파라미터에 같은 페이지를 넣는다**(UE `TRC` 334–361). 파라미터의 이름은 정해져 있지 않다. 부모는 아직 읽는 중일 수 있으므로 컴포넌트가 목록을 묻지 않는다. `RuntimeMaterialStore`에 "모든 글꼴 파라미터"를 가리키는 값을 두고, 렌더 쪽 사본(`RuntimeMaterialRenderCache`)이 부모의 파라미터 테이블에서 글꼴 표시(`MaterialParameterInfo::isFont`, 머티리얼 6.15절)가 있는 칸에 넣는다. 목록을 따로 만들지 않는다. `RuntimeMaterialStore::SetFontPage(id, texture)`이고 규칙은 다음과 같다.
  - 같은 파라미터에 이름으로 넣은 텍스처(`SetTexture`)가 있으면 그쪽이 이긴다. 한 파라미터를 짚어 넣은 값이 전체에 넣은 값보다 분명하다. 짚어 넣은 텍스처를 읽지 못해도 페이지로 바꾸지 않는다. 다른 텍스처 값과 같이 앞 텍스처나 부모 텍스처로 그린다.
  - `ClearFontPage`와 `ClearAll`은 페이지 값을 지운다. `Clear(이름)`은 그 이름의 값만 지우므로 페이지 값이 다시 보인다. `CopyValues`와 `CaptureValues`는 원본의 페이지 값으로 바꾼다(원본에 없으면 없어진다).
  - 텍스처의 사용 수(`AddTextureUse`·`DropTextureUse`)와 `UsesLaneTexture`, `DropLaneTextures`가 페이지 값도 센다.
  - 부모의 판마다 그 판의 테이블로 정한다. 새 판은 글꼴 파라미터가 늘거나 줄 수 있고, 그동안 옛 판의 배치(`Entry::kept`)로 만든 사본도 있다. 텍스처 칸을 채우는 `SyncCells`가 배치마다 불리므로 여기에 넣는다.
  - 그 파라미터의 지금 값을 읽으면 페이지 텍스처가 나온다(`AppliedValue`).
- 글꼴 파라미터가 없는 머티리얼이면 그 머티리얼이 그대로 보인다. 알리지 않는다. 글자 모양이 필요 없는 머티리얼도 쓸 수 있다.
- 메시에 쓸 수 없는 영역(UI, 후처리)의 머티리얼은 다른 메시와 같은 규칙을 따른다. 이 컴포넌트에 따로 두지 않는다.
- **사용자가 런타임 머티리얼을 준 경우**(`SetRuntimeMaterial`, `SetScalarOnMaterials`)에는 그것을 바꾸지 않고, 페이지마다 값을 복사한 머티리얼을 만든다(18.10절 3).
  - 복사는 `CaptureValues`로 하고 곧바로 페이지 값을 다시 넣는다. 복사가 대상의 값을 통째로 바꾸기 때문이다. `CopyValues`를 쓰면 값마다 새 번호가 붙어 부모에 없는 파라미터의 Warning이 페이지 수만큼, 바꿀 때마다 되풀이된다.
  - 원본의 `version`이 오르면 다시 복사한다. 게임에서는 `OnFrameEnd`(일시정지 중에도 불리고, 그 프레임에 바꾼 값이 같은 프레임에 보인다), 편집 월드에서는 `TickInEditor`의 `OnTick`이다.
  - 원본이 먼저 지워졌으면 사본은 마지막 값으로 남는다. 컴포넌트의 render state가 다시 만들어질 때 놓는다.

**보기 모드.** UE의 `bAlwaysRenderAsText`는 보기 모드가 머티리얼을 바꾸지 못하게 한다. 와이어프레임, Lighting Only, 무작위 색 같은 모드다. 조명만 끄는 Unlit은 머티리얼을 바꾸지 않으므로 상관없다. `MeshComponent`에 `AllowsViewModeOverrides()`(기본 참)를 더하고 렌더 등록이 싣는다. 렌더러는 머티리얼을 바꿔 끼우지 않고 셰이더가 화면의 보기 모드를 보므로, 이 표시가 GPU까지 가야 한다. 그 부분은 Rendering이 가상 그림자 단계 뒤에 만든다. 그때까지 보기 모드는 글자에도 그대로 적용된다(18.12절 선행 3).

### 18.6 글꼴 읽기

- 등록된 동안 `ComponentAssetLoader`로 글꼴을 요청한다(새 slot `ComponentTextFontAssetSlot`). 페이지 텍스처는 Font가 Hard로 쥐므로 함께 온다.
- 준비 통지가 `PrebakedFontMetrics`를 담은 `TextFontShared`(`ComponentAssetShared`)를 만들고, 같은 글꼴의 컴포넌트들이 나눠 가진다. 페이지 머티리얼을 만드는 TX3부터는 페이지의 `AssetId`도 담는다.
- 에디터에서 글꼴을 다시 저장하면 새 판의 통지가 온다. 새 사본으로 다시 놓는다. 글꼴과 페이지는 다른 패키지라 두 새 판은 다른 프레임에 보일 수 있다. 새 문자 표는 읽는 대로 쓰고, 새 텍스처는 장치에 올린 뒤에 보인다. 편집기에서 글꼴을 다시 구운 직후 몇 프레임 동안 글자가 어긋나 보일 수 있고 저절로 맞는다. 쿠킹한 게임에는 새 판이 없다.
- 글꼴을 읽는 동안에는 그리지 않는다. 바꾸는 동안에는 앞 글꼴로 그린다.
- 글꼴이 없음, OnDemand, 검사(`ValidateFont`)가 거부하는 값이면 그리지 않는다. OnDemand와 거부는 Warning을 한 번 남긴다. UE는 OnDemand를 말없이 그리지 않는다.
- 전용 서버도 글꼴을 읽는다. 크기 함수를 게임 코드가 부를 수 있다. 메시와 머티리얼은 만들지 않는다. 텍스처 쿠킹은 서버 프로파일을 따로 다루지 않아 페이지도 보통 텍스처로 쿠킹된다. 실제로 열리는지는 엔진 글꼴을 서버 프로파일로 쿠킹하는 TX4가 확인한다.

### 18.7 문구와 언어

- **게임·Tryout 월드**는 기본 공급자의 문맥으로 푼다. **편집·Preview 월드**는 원문 문맥(`TextContextSnapshot::Source()`)으로 푼다. 편집기의 기본 공급자는 편집기 UI의 언어라서, 그것으로 풀면 레벨의 글자가 편집기 언어로 바뀌고 프로젝트의 번역은 거기에 없다. 게임 미리보기 언어는 Tryout에만 적용한다([현지화](../Localization/README.ko.md) 8.4절).
- `TextRenderSubsystem`이 매 프레임 기본 공급자에게 문맥을 물어 쥐고, `Revision()`이 바뀌면 그 월드의 글자를 낡은 것으로 표시한다. 공급자의 알림을 구독하지 않는다. 공급자는 설치한 범위 안에서만 유효하고(`TextContext.h`) Tryout은 프레임마다 그 범위를 열고 닫는다. `EngineAssetsSubsystem`과 같은 방식이다.
- 크기 함수와 메시 만들기는 subsystem이 쥔 문맥을 쓴다. 그래서 Tryout의 프레임 밖에서 크기를 물어도 언어가 섞이지 않는다.
- 다시 풀어 배치에 쓴 글과 같으면 배치의 판을 올리지 않는다. `FromValue`·`Invariant`로 만든 글이 그렇다.
- 빈 글(`Text::IsEmpty()`)은 풀지 않고 그리지 않는다. 풀거나 놓지 못하면 Warning을 고쳐질 때까지 한 번 남기고 그리지 않는다.

### 18.8 엔진 콘텐츠

| 에셋 | 내용 | UE |
|---|---|---|
| `/Engine/Fonts/RobotoDistanceField` | Roboto를 거리장으로 구운 Prebaked 글꼴(U+0000–U+00FF) | `/Engine/EngineFonts/RobotoDistanceField` |
| `/Engine/Materials/M_TextOpaque` | Masked, Unlit. `FontSampleParameter`의 A를 마스크로, 정점 색을 색으로 쓴다. 기본값 | `DefaultTextMaterialOpaque` |
| `/Engine/Materials/M_TextTranslucent` | Translucent, Unlit. 거리장의 경계를 화면 미분 폭으로 부드럽게 한다 | `DefaultTextMaterialTranslucent` |

- 슬롯 0에 머티리얼을 정하지 않으면 `M_TextOpaque`로 그린다. 컴포넌트에 저장하지 않고 `MeshSlotMaterial`이 고정 id(`EngineTextMaterialId`)를 준다. 그래서 비운 칸과 정하지 않은 칸이 같다.
- `M_TextTranslucent`의 불투명도는 `saturate((A - 0.5) ÷ max(|ddx A| + |ddy A|, 0.0001) + 0.5)`에 정점 색의 알파를 곱한 값이다. 이 값은 표면 노드(`Material.SurfaceFromShadingModel`, Unlit)의 Opacity에 연결한다. Surface를 연결한 출력 노드의 Opacity는 AlphaComposite에서만 쓰여서, 거기에 연결하면 Translucent에서는 경고와 함께 버려지고 글자가 불투명하게 그려진다.
- 소스는 `Engine/SourceArt/Materials/`에 있고 임포트 명령은 파일 첫머리에 적었다.
- `M_TextTranslucent`는 사용자가 골라 쓰는 에셋이라 필수 목록에 없고, 가리키는 에셋이 없으면 쿠킹에도 들지 않는다. 그래서 두 머티리얼의 셰이더는 EngineTests의 `MaterialCook_EngineTextMaterialsCompile`이 PC의 네 형식으로 컴파일해 본다. 소스만 고치고 다시 임포트하지 않으면 `MaterialCook_EngineTextMaterialAssets`가 실패한다.
- Unlit은 이 설계의 결정이다. UE 머티리얼의 설정은 에셋이 소스 저장소에 없어 확인하지 못했다.
- 거리장 페이지와 마스크 페이지 모두 A가 0.5인 곳이 글자의 경계다(16.3절). 그래서 `M_TextOpaque`는 어느 글꼴에도 맞는다.
- 한글처럼 기본 글꼴에 없는 문자는 U+007F의 칸으로 보인다. 프로젝트가 그 문자를 구운 글꼴을 골라야 한다.
- **`RobotoDistanceField`와 `M_TextOpaque`는 엔진의 필수 목록(`EngineContent.json5`)에 넣는다.** 실행 중에 코드로만 만든 글자는 이 둘을 참조하는 패키지가 없어 쿠킹에서 빠진다. 월드 위젯의 머티리얼과 같은 까닭이다. `M_TextTranslucent`는 기본값이 아니므로 넣지 않는다.

### 18.9 편집기

- 놓기 목록에 "Text Render"가 나온다. UE처럼 All에만 있다(놓을 수 있는 Actor는 저절로 나온다). 새 Actor의 글은 "Text"다.
- `text`는 여러 줄 칸이고 문구 편집(키, 번역 상태)은 다른 `Text` 필드와 같다.
- 글꼴 칸은 `Font`만 고른다. 고른 글꼴이 OnDemand면 칸 아래에 "On demand fonts are not drawn by text render components. Choose a prebaked font."를 보인다. `ValidateFont`가 거부하는 글꼴이면 "This font has invalid data and is not drawn. Bake it again in the font editor."를 보인다. 자세한 까닭은 로그에 있다. 여럿을 골랐으면 하나만 그래도 보이고, 둘이 섞이면 OnDemand의 글이 먼저다.
- 배치는 모듈 `EditorFont`의 `TextRenderDetails`가 `TextRenderComponent`에 건다. 판정은 컴포넌트의 `FontState()`(읽지 않음, 그릴 수 있음, OnDemand, 잘못된 값)다. 글꼴은 나중에 읽히고 편집 월드의 Details는 문서가 바뀔 때만 값을 다시 읽으므로, `TextRenderSubsystem::FontStateChanged()`가 글꼴을 바꿨거나 읽었을 때 알리고 보일 글이 달라지면 보기를 다시 짓는다. 이 알림은 에디터 데이터 빌드에만 있다. 새 글꼴을 읽는 동안에는 상태를 모르므로 글이 없다.
- 컴포넌트가 경고를 넣는 저장 검사 목록(UE의 map check)은 아직 없고, 생기면 같은 함수를 쓴다. `World/LevelSaveChecks.h`는 걸리면 저장이 실패하는 구조 검사라 여기에 넣지 않는다.
- 머티리얼은 다른 메시와 같은 `overrideMaterials` 칸이다. 슬롯 overlay는 숨긴다(`HideFields`). 비었을 때 기본 머티리얼을 보이는 Materials 칸은 엔진의 어느 메시에도 아직 없다. 생기면 이 컴포넌트도 `MeshComponent`의 것을 그대로 쓴다.
- 클래스 아이콘은 SVG `ClassIcons/TextRenderActor`이고 컴포넌트도 함께 쓴다. 뷰포트 아이콘 `S_TextRenderActor`도 같은 모양의 SVG에서 만든다(RocksStrata [45장](../RocksStrata/45-EditorActorIcons.ko.md)). UE처럼 글자가 보일 때도 그린다.

### 18.10 UE와 다른 점(결함을 고침)

1. **크기의 기준을 저장하지 않는다.** UE의 디테일 창에는 글꼴이 바뀔 때 `InvDefaultSize`를 다시 셈하는 코드가 없다. 옛 글꼴의 값이 남아 `WorldSize`가 틀린 크기가 된다.
2. **줄 높이가 글의 내용에 따라 바뀌지 않는다.** UE의 줄 높이는 그 줄에 든 칸의 최댓값이다. Windows 임포터는 윤곽이 없는 공백의 칸에 줄 전체 높이를 넣고(`TTFontImport.cpp` 1190–1238) 다른 글자에는 잉크 높이를 넣는다. 그래서 "10"과 "1 0"은 높이가 다르고, 가운데나 아래로 맞춘 글자가 내용이 바뀔 때 위아래로 움직인다. 빈 줄에는 배율도 곱하지 않는다. 여기서는 UE에서 공백이 든 줄의 높이를 모든 줄에 쓴다. 첫 줄이 빈 글의 `QuadTop`도 줄 높이만큼 내려간다(UE는 0).
3. **사용자의 런타임 머티리얼로도 모든 페이지를 그린다.** UE는 사용자의 머티리얼에 페이지 0을 써넣고 모든 글자를 그것으로 그린다. 페이지가 둘 이상이면 틀린 글자가 나오고, 두 컴포넌트가 다른 글꼴로 나눠 쓰면 서로 덮는다.
4. `\r\n`을 줄바꿈 하나로 읽는다. UE는 `\r`을 문자로 다룬다.
5. **한 축만 음수인 배율도 앞에서 보인다.** UE는 면이 뒤집혀 한 면 머티리얼이 앞에서 보이지 않고, 폭이나 높이를 0으로 셈해 정렬도 되지 않는다.

### 18.11 단계와 시험

| 단계 | 내용 | 시험 |
|---|---|---|
| TX1 | `Font/PrebakedTextLayout`(편집기의 것을 옮김) | 줄바꿈 넷과 끝의 줄바꿈, 줄바꿈 없음, 정렬 셋, 간격(음수, 줄 높이가 0이 되는 값), 배율(0·음수·유한하지 않음), 빈 줄과 공백 줄의 높이, 없는 문자, 제어 문자 앞뒤의 커닝, 잘못된 칸, 높이가 0인 글꼴, UTF-8 오류, 넘침, 할당 실패. 편집기의 시험은 이 시험으로 옮긴다 |
| TX2 | 모듈, 컴포넌트, `TextRenderActor`, 글꼴 읽기, 경계 | 정점·UV·삼각형의 방향, 뒤집기 셋, 세로 정렬 넷, 페이지가 오가는 글의 구간 순서, 값만 바꾸는 길과 **같은 글자 수로 페이지나 글꼴이 바뀔 때 새 메시**, 크기를 먼저 물은 뒤의 메시, 빈 글에서 글이 생김, 경계가 따라옴, 시작 전 기다림과 실패, 기본값, 저장 왕복, 되돌리기, 유한하지 않은 저장 값, OnDemand·거부·읽는 중·새 판, 글꼴을 읽기 전에 저장한 상자가 읽은 뒤의 상자와 같음, 글자가 든 prefab을 레벨에 놓고 저장해도 override가 생기지 않음 |
| TX3 | 페이지 머티리얼(TX3a: 저장소의 페이지 값과 나눠 쓰기, TX3b: 렌더 쪽 해석 — 선행 1 뒤)과 언어(TX2에서 구현) | `SetFontPage`(부모를 읽는 중에 넣기, 부모의 새 판에서 파라미터가 늘고 줄기, 이름 값과 겹치기, 텍스처 사용 수가 0으로 돌아오기), 나눠 쓰기와 놓기(숨김·등록 해제), 글꼴 파라미터 둘과 없음, 런타임 머티리얼의 값 따라가기(일시정지·편집 월드·원본이 먼저 지워짐·Warning 한 번), `SetRuntimeMaterial` 뒤 `SetTextMaterial`, Preview World, 언어 전환, 편집기 언어가 원문이 아닐 때의 편집 월드, 같은 글이면 다시 만들지 않음 |
| TX4 | 엔진 콘텐츠와 편집기, Sandbox 장면 | 놓기·편집·알림, 화면 확인, 장면(색 페이지·거리장·한글 글꼴·겹치는 반투명 글자·`alwaysRenderAsText`), 쿠킹한 게임에서 코드로 만든 글자, 서버 프로파일로 쿠킹한 글꼴의 크기 |

TX1은 구현했다(2027-01-01). 시험 13개를 따로 링크한 실행 파일로 돌려 통과했고, EngineTests로는 아직 돌리지 않았다. TX2는 컴포넌트와 Actor, subsystem, 글꼴 읽기까지 썼다. 글꼴을 읽기 전의 경계(TX2b, 선행 4)도 넣었다. TX3a는 저장소의 페이지 값과 나눠 쓰기까지 썼다. TX3b는 렌더 쪽 사본이 그 값을 글꼴 파라미터에 넣는 부분을 썼다. TX4는 편집기 몫(18.9절)과 기본 글꼴을 썼다. 단계 리뷰 뒤에 Details 시험이 진짜 세부 보기의 행과 다시 저장한 글꼴도 보게 했다. 글자 머티리얼 둘(소스와 임포트한 에셋)과 슬롯 0의 기본값(`EngineTextMaterialId`)을 넣었고, 셰이더 컴파일과 화면 확인, 서버 프로파일 확인이 남았다. Sandbox 장면은 코드와 에셋 소스까지 썼다(2027-01-02, 컴파일과 임포트 전).

**Sandbox 장면 `--showcase world-text`**(`WorldTextShowcase.cpp`). 글자는 모두 코드로 만들고 에셋은 쿠킹한 것을 쓴다. 노출을 고정하고 하늘이 없다.

| 글자 | 보는 것 |
|---|---|
| "World Text 123", 작은 영문 한 줄 | 기본 글꼴(거리장)과 기본 머티리얼(Masked)의 큰 글자와 작은 글자 |
| "Color Page" | 색과 그림자가 든 페이지(`F_ColorPage`). 머티리얼 `M_TextColorPage`가 페이지의 RGB와 A를 쓴다 |
| 한글 두 줄, 오른쪽 정렬 | 작은 페이지 여럿으로 나뉜 한글(`F_Korean`). 한 줄의 글자가 여러 페이지에서 온다 |
| "Slanted edge" | 비스듬히 볼 때 `M_TextTranslucent`의 경계. 그 머티리얼의 인스턴스로 그린다. 필수 목록에 없어 참조하는 에셋이 있어야 쿠킹된다 |
| "BLENDED" 둘과 뒤의 "OPAQUE OPAQUE" | 겹치는 반투명 글자의 순서와 섞임 |
| "Count 90"부터 | 실행 중에 바뀌는 글. 99에서 100이 될 때 메시를 새로 만든다 |

`alwaysRenderAsText`는 선행 3 뒤에 이 장면에 더한다. 에셋은 `TestContent/Sources/WorldText`의 `make_world_text.py`(소스)와 `import_world_text.sh`(임포트)가 만든다. 임포트와 쿠킹 뒤에 이렇게 본다.

```text
Sandbox --engine --window --showcase world-text --frames 600 --capture world-text.png --capture-after-scene-ready 30
```

### 18.12 선행

| 번호 | 필요한 것 | 맡은 쪽 |
|---|---|---|
| 선행 1 | 머티리얼 노드 `FontSampleParameter`와 `MaterialParameterInfo::isFont`(머티리얼 6.15절 — 트렁크에 있다, 2027-01-01) | Materials |
| 선행 2 | `RuntimeMaterialStore::SetFontPage`와 렌더 쪽 해석(18.5절) | UI가 구현하고 Rendering이 리뷰 |
| 선행 3 | 보기 모드가 바꾸지 않는 프리미티브 표시. 없어도 TX2–TX4를 할 수 있다 | `AllowsViewModeOverrides`와 등록은 UI, `RenderInstanceDesc`부터 셰이더까지는 Rendering |
| 선행 4 | `ComponentAssetBoundsSource`가 타입의 사본을 돌려줌(18.5절 "경계") | UI가 구현하고 Components가 리뷰 |

새 slot을 더하며 `ComponentAssetSlots.h`의 겹친 값도 바로잡았다. `ComponentPoseRetargetAssetSlot`이 `ComponentVirtualTextureAssetSlot`과 같았다(쓰는 컴포넌트가 달라 문제는 없었다). 지금은 `ComponentVirtualTextureAssetSlot + 1`이고, 글꼴은 `ComponentControlRigAssetSlot + 1`이다.

### 18.13 결정

| 번호 | 결정 | 고른 것 | 버린 것 |
|---|---|---|---|
| FD48 | 모듈 | 새 `WorldText`(서버도 링크) | WorldIntegration(글꼴 의존이 번짐), GameFonts(ClientOnly) |
| FD49 | 기반 클래스와 머티리얼 자리 | `MeshComponent`, 슬롯 0 하나 | `PrimitiveComponent`에서 새 렌더 등록 길을 만듦, `textMaterial` 필드를 따로 둠(override가 가림) |
| FD50 | 페이지 머티리얼 | 월드 subsystem이 (부모, 페이지 텍스처)로 나눠 줌, 참조 수로 놓음 | 컴포넌트마다 만듦(글자 수만큼 늘어남), 글꼴의 판을 열쇠에 넣음(텍스처가 같아 얻는 것이 없음), UE의 주기 정리 |
| FD51 | 글꼴 파라미터에 값 넣기 | 저장소의 "모든 글꼴 파라미터" 값, 파라미터 테이블의 `isFont`로 정함 | 컴포넌트가 머티리얼을 읽어 목록을 물음, 파라미터 이름을 약속함 |
| FD52 | 줄 높이와 크기의 기준 | 글꼴 높이 하나(모든 줄이 같음) | UE의 줄마다 다른 높이(내용에 따라 글자가 움직임) |
| FD53 | 구간의 순서 | 글자 순서(UE와 같음) | 페이지로 모음(겹친 반투명 글자의 순서가 달라짐) |
| FD54 | 글꼴을 읽기 전의 경계 | 경계 접점이 글꼴의 문자 표를 돌려줌 | 마지막 크기를 저장 필드에 둠(prefab에 override가 생기고 낡은 값이 남음) |
| FD55 | 페이지 값과 이름 값이 겹침 | 이름으로 넣은 쪽 | 페이지 값(UE는 뒤에 쓴 쪽) |
