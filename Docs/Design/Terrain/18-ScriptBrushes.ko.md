# 지형 — 18. 스크립트 brush(TN15s)

[지형 설계](README.ko.md)의 일부. 앞 장: [17. render target](17-RenderTargets.ko.md). Sparks로 render target에 그리는 함수는 [Render target 텍스처 13장](../RenderTargetTexture/07-Sparks.ko.md), 편집 World에서 스크립트를 부르는 구간은 [ScriptRuntime 55장](../ScriptRuntime/55-EI13.ko.md)이다. 상태: 설계 확정(교차 검증 반영 — 18.13절), s1–s5 작성(아직 빌드하지 않음).

## 18.1 하는 일

Sparks 클래스 하나가 지형의 높이와 weight를 GPU로 바꾼다. 레벨에 brush Actor를 놓으면 그 brush가 붙은 edit layer까지 병합한 값을 받아, 머티리얼로 그린 결과를 돌려준다. 결과는 그 위의 layer와 함께 병합되어 레벨에 저장된다. 게임은 저장된 결과만 읽는다.

UE의 `ALandscapeBlueprintBrushBase`에 대응한다. UE의 "Blueprint 사용자 도구"는 이 brush를 놓는 도구 하나뿐이다(`LandscapeEdModeBPCustomTools.cpp`). 그래서 1.2절의 "스크립트 brush·사용자 도구"는 이 장이 모두다.

```
class RaiseBrush : TerrainBrush {
    var Strength: float = 500.0;             // cm
    var Paint: DynamicMaterial? = null;
    var InputTarget: RenderTarget? = null;
    var OutputTarget: RenderTarget? = null;

    override fn ReceiveRenderLayer(layer: TerrainBrushLayer): Result<void> {
        if (Paint == null) {
            Paint = World.Rendering.CreateMaterial(Asset("/Game/Terrain/M_RaiseBrush"));
        }
        InputTarget = Input();
        OutputTarget = Output();
        Paint?.SetRenderTarget("Input", InputTarget);
        Paint?.SetScalar("Strength", Strength);
        OutputTarget?.Draw(Paint);
    }
}
```

`Input()`과 `Output()`은 유지 자원을 준다. Sparks는 유지 자원을 자기 필드에 담은 뒤에만 쓰게 하므로(S0902, S0905) 필드를 거친다.

## 18.2 확인한 UE 5.8 사실

1. **부르는 함수.** `Initialize(지형 변환, 크기, render target 크기)`는 셋 가운데 하나가 바뀌면 다시 부른다. `RenderLayer(값)`은 높이에 한 번, 바꿀 칠 layer마다 한 번 부른다. 값은 영역의 변환, 크기, 지금까지의 결과(`CombinedResult`), 대상 종류, layer 이름이다. 함수는 결과가 든 render target을 돌려준다.
2. **돌려주지 않으면** 앞 결과가 그대로 간다. 크기가 다르면 Warning을 남기고 앞 결과를 쓴다.
3. **영역.** 기본은 지형 전체다(`FInputWorldArea::CreateInfinite`). C++만 좁힐 수 있다. 무엇이 바뀌든 지형 전체를 다시 그린다. render target의 변은 2의 거듭제곱으로 올린다(`bUsePowerOfTwoRenderTarget`의 기본이 참).
4. **값의 모양.** 높이는 R과 G에 8 bit씩 나눠 담고, weight는 R이다.
5. **무엇을 바꾸는가.** `AffectHeightmap`, `AffectWeightmap`, `AffectVisibilityLayer`와 `AffectedWeightmapLayers`다. 셋 다 거짓이 기본이다. `CanAffectWeightmapLayer`는 재정의할 수 있다.
6. **layer의 상태.** 숨긴 layer의 brush는 돌지 않는다. 높이 alpha가 0이면 높이를, weight alpha가 0 이하면 weight를 그리지 않는다(`ULandscapeEditLayerBase::GetEnabledTargetTypeMask`, `FLandscapeLayer::GetEditLayerRendererStates`). 그 밖의 alpha는 brush의 결과에 걸지 않는다.
7. **다시 그리는 때.** 속성 편집(`UpdateOnPropertyChange`), 보임 바꾸기, 목록의 변경은 곧바로 전체 갱신이다. 옮기기, undo, 스크립트의 `RequestLandscapeUpdate`는 충돌을 뺀 갱신을 먼저 하고, 5프레임(`landscape.BrushFramePadding`)이 조용하면 전체 갱신을 한 번 더 한다.
8. **기다림.** 그리기 전에 brush가 선언한 에셋(`GetBlueprintRenderDependencies`)의 로드와 셰이더 컴파일을 기다린다.
9. **에디터에서 돈다.** `Tick`이 편집 화면에서도 돌고 Blueprint의 `ReceiveTick`을 부른다. Actor는 에디터 전용이고(`bIsEditorOnlyActor`) 지형과 같은 레벨에 놓인다. World Partition 레벨에서 brush가 있으면 모든 proxy를 로드한다(`LandscapeEdit.cpp:5215-5252`).
10. **보임은 저장하지 않는다**(`Transient`).
11. **화면.** Manage 모드의 Blueprint Brush 도구에서 클래스를 고르고 지형을 누르면 놓인다. 놓은 뒤 고른 클래스는 비워지고 Actor가 선택된다. 바꾸는 종류가 없는 클래스는 아무 일도 일어나지 않는다. 도구를 나가면 선택을 푼다. "Edit Layer Blueprint Brushes" 목록의 줄은 눈, 이름, 토글 셋(높이, weight, 구멍)이다. 줄을 누르면 도구를 바꾸고 Actor를 고른다. 끌어서 순서를 바꾸고, edit layer 목록의 줄에 놓으면 그 layer로 옮긴다. 오른쪽 단추 메뉴는 Show Only Selected, Hide/Show Selected, Duplicate, Remove다. Duplicate는 지금 고른 layer의 끝에 붙인다. Remove는 목록에서만 빼고 Actor는 남긴다. edit layer 메뉴의 Assign Existing Brush가 붙지 않은 brush를 붙인다.
12. **합치기.** 위나 아래 layer에 brush가 있으면 화면이 Collapse를 거절한다. Collapse All은 brush의 결과를 굽고 목록에서 모두 뺀다. 숨긴 brush는 굽지 않고 뺀다.

## 18.3 결정

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| TND59 | brush의 결과를 CPU로 읽어 **component마다 저장**한다. 병합은 저장한 결과를 layer 하나처럼 넣고 GPU를 기다리지 않는다 | 병합, 저장, 충돌, 쿠킹이 모두 CPU의 정점 값을 쓴다(TND9). GPU가 없는 명령줄도 같은 값을 다시 만든다. brush 하나가 실패해도 다른 편집이 막히지 않는다 |
| TND60 | brush가 자기 지형, edit layer, 순서를 가진다. layer에는 목록이 없다 | 패치와 같다(15.4절). 지우기, 복제, undo가 저절로 맞고 "빈 brush" 줄이 생기지 않는다 |
| TND61 | 받는 render target과 돌려줄 render target을 엔진이 만들고, 부르기 전에 입력을 출력에 복사한다 | 크기나 형식이 다른 render target이 생길 수 없다. 그리지 않거나 일부만 덮는 머티리얼도 나머지가 앞 값 그대로다 |
| TND62 | 높이는 지형 원점에서 잰 로컬 높이(cm)를 R32Float에, weight는 0–1을 R8에 담는다 | 머티리얼이 나눠 담은 값을 풀고 다시 묶지 않는다. 16 bit 높이가 float에서 그대로 왕복한다 |
| TND63 | `TerrainBrush`는 `EditorOnly` 클래스다. RMC2607을 고쳐, `ScriptExtensible`을 스스로 적은 `EditorOnly` 클래스는 Sparks의 기반이 될 수 있게 한다 | `EditorOnly` 클래스는 게임 빌드에도 등록되고(필드와 함수만 빠진다) 쿠킹이 인스턴스를 뺀다. Sparks 파생은 그 표시를 물려받는다. 새 표시를 만들면 인스턴스를 거르는 서른 곳을 모두 고쳐야 한다 |
| TND64 | 낡은 결과는 **임시 값**으로 쓰고 낡음을 표시한다. 쿠킹은 낡은 결과를 거절한다 | 붓을 누르는 동안 지형이 붓을 따라온다. 덜 끝난 땅이 게임에 들어가지 않는다 |
| TND65 | 저장한 결과에 brush의 상태 해시와 입력의 해시를 함께 적어, 다시 그려야 하는지를 그것으로 판정한다 | 명령줄이나 다른 자리에서 바뀐 것도 안다. 레벨을 여는 것만으로 다시 그리지 않는다 |
| TND66 | 보임을 저장한다 | 저장된 땅과 brush의 상태가 어긋나지 않는다 |
| TND68 | brush가 바꾸는 종류의 기본은 높이 하나다. 다른 종류를 바꾸는 클래스는 처음 놓일 때 한 번 불리는 `ReceivePlaced`에서 정한다 | Sparks에는 물려받은 필드의 기본값을 다시 정하는 문법이 없다. UE의 기본(모두 끔)이면 놓을 수 있는 클래스를 만들 길이 없다 |
| TND67 | weight 병합에 섞기 방식 `Replace`를 더한다 | 16 bit로 쌓은 앞 값을 8 bit로 읽고 돌려받는다. brush가 바꾸지 않은 정점의 아래 자리가 사라지면 brush를 놓기만 해도 값이 달라진다 |

## 18.4 `TerrainBrush`

`Terrain` 모듈의 추상 Actor다. `ROCKS_CLASS(Abstract, EditorOnly, ScriptExtensible)`다.

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `affectHeight`, `affectWeights`, `affectVisibility` | 참, 거짓, 거짓 | 바꾸는 대상 종류(TND68) |
| `affectedLayers` | 비어 있음 | `affectWeights`일 때 바꾸는 칠 layer의 이름 |
| `updateOnPropertyChange` | 참 | 거짓이면 스크립트 필드를 고쳐도 다시 그리지 않는다. `RequestUpdate`를 불러야 한다 |
| `isBrushVisible` | 참 | 거짓이면 지형을 바꾸지 않는다 |
| `terrain`, `editLayer`, `order` | 비어 있음, 0, 0 | 붙은 지형(`SoftEntityId`), edit layer의 GUID, 그 layer 안의 순서 |
| `isPlaced` | 거짓 | 놓을 때의 설정을 했다. 화면에 보이지 않는다 |

| 함수 | Sparks | 뜻 |
| --- | --- | --- |
| `RenderLayer(layer)` | `ReceiveRenderLayer` | 대상 종류 하나를 그린다 |
| `Initialize(area)` | `ReceiveInitialize` | 영역이 바뀌면 `RenderLayer`보다 먼저 부른다. 기본은 아무 일도 하지 않는다 |
| `EditorTick(seconds)` | `ReceiveEditorTick` | 편집 화면을 그리는 프레임마다 부른다. 기본은 아무 일도 하지 않는다 |
| `OnPlaced()` | `ReceivePlaced` | 처음 놓일 때 한 번 부른다. 복사본에는 부르지 않는다. 기본은 아무 일도 하지 않는다 |
| `RequestUpdate()` | `ScriptCallable` | 다음 프레임에 다시 그린다 |
| `Input()`, `Output()` | host 함수(18.8절) | `RenderLayer` 안에서만 값이 있다. C++은 `InputTarget()`과 `OutputTarget()`이 `RenderTargetRef`를 준다 |

`TerrainBrushArea`는 `toWorld`(정점 좌표 → world), `sizeX`, `sizeY`(정점 수)다. `TerrainBrushLayer`는 `area`, 대상 종류(`Height`, `Weight`, `Visibility`), 칠 layer 이름이다. 둘 다 `ScriptType` struct다.

- **fault를 아는 법.** Sparks가 재정의한 함수에서 fault가 나면 대리가 C++ 본문을 부르고 끝난다. 그래서 Sparks용 함수(`Receive*`)를 C++용 가상 함수와 나누고, 재정의가 있을 때만 부른다(`QueryScriptOverride`). `Receive*`의 C++ 본문은 `DependencyFailed`를 돌려준다. 네 함수 모두 `Result<void>`다. `AbilityTargetActor`와 같은 방식이다.
- **texel과 정점.** texel (i, j)의 가운데가 정점 `지형의 최소 정점 + (i, j)`다. render target의 변은 정점 수 그대로다. `toWorld`는 (i, j, 로컬 높이 cm / scale.Z)를 world로 옮긴다. 17.5절과 같은 방향이다.
- **높이의 값** h(cm) = (v − 32768) / 128 · |scale.Z|이다. 되돌릴 때는 v = round(h · 128 / |scale.Z|) + 32768을 0–65535로 자른다. 음수 scale.Z도 크기만 쓴다. 로컬 위쪽이 늘 커지는 쪽이다. scale.Z가 0인 지형의 brush는 돌리지 않고 알린다.
- **빈 칸**(component가 없는 정점)의 입력은 높이 0 cm, weight 0이다. 그 자리의 결과는 버린다.
- **같은 레벨.** brush는 지형의 주인 Actor와 같은 레벨에 있어야 한다. 다르면 붙이지 않고 알린다(18.9절). region이 다른 레벨에 있는 component도 brush의 영역에 든다.
- **유효한 brush**: 보이고, 지형과 layer가 있고, layer가 brush를 받고(`SupportsScriptBrushes`), layer가 보이고, 대상 종류가 하나라도 켜져 있다. 종류마다의 alpha 규칙은 UE와 같다: 높이 alpha가 0이면 높이를, weight alpha가 0 이하면 weight를 그리지 않는다. 구멍은 alpha를 보지 않는다. 그 밖의 alpha는 결과에 걸지 않는다.

## 18.5 병합

**단(stage).** 유효한 brush가 있는 edit layer 하나가 단 하나다. 단의 입력은 그 layer 자신의 데이터까지 병합한 값이고, 출력은 그 layer의 마지막 brush의 결과다.

**저장하는 값.** `TerrainMergedData::brushStages`는 component마다 단의 행 배열이다. 패치의 행(`patches`)과 다른 배열이다. 패치의 판정은 모르는 `key`의 행을 지워진 패치로 보기 때문이다. 순서는 layer의 GUID다.

| `TerrainBrushStageData` | 뜻 |
| --- | --- |
| `layer` | edit layer GUID |
| `heightState`, `weightState` | 그 종류의 결과를 만든 brush들의 상태 해시(18.7절). 0이면 그 종류를 그리지 않는 단이다 |
| `heightInput` | 결과를 만든 이 component의 입력 높이의 해시 |
| `heights` | 출력 높이. 입력과 모두 같으면 비운다 |
| `weights` | 바꾸는 칠 layer마다 `layerInfo`, 입력의 해시, 출력 8 bit. 입력과 모두 같으면 평면을 비운다. 구멍도 여기에 든다 |
| `staleInputs` | 입력이 달라져 낡은 종류. 병합이 적고 푼다 |
| `staleStates` | brush가 달라져 낡은 종류. 에디터가 적고 푼다(18.7절). `staleInputs`와 따로 저장한다. 합치면 다시 연 뒤 에디터가 상태가 같은 것만 보고 입력이 낡은 것까지 푼다 |

**병합이 넣는 값.** 단은 그 layer 바로 뒤의 layer 하나다. 입력을 만들어 해시를 견준다.

1. 행의 입력 해시와 같으면 저장한 출력이다. 평면이 비었으면 입력 그대로다.
2. 다르면 **임시 값**이다: `자르기(출력 + 지금 입력 − 그때 입력)`. 그때 입력은 이번 세션에서 만든 단만 메모리에 있다. 없으면(레벨을 새로 열었다) 출력을 그대로 쓴다.
3. 행이 없으면(한 번도 성공하지 못했다) 입력 그대로다.

2와 3은 그 종류를 낡은 것으로 표시한다(`staleInputs`). 병합은 단이 없어진 행의 그 종류를 지우고, 단의 행이 없으면 만든다. 단이 생기거나 없어진 것은 `TerrainBrushStageSet::CompareRows`가 알고, 그때의 병합은 `TerrainEditorBrushes`(s3)가 예약한다. 임시 값은 brush가 앞 결과에 더하는 모양이면 맞는 값과 같고, 그 밖에는 몇 프레임 뒤 맞는 값으로 바뀐다.

- **높이**는 단의 값이 다음 layer의 앞 값이 된다. 정수 그대로다.
- **weight**는 섞기 방식 `Replace`다. 앞 값 p(16 bit)를 8 bit로 반올림한 것과 출력 byte가 같으면 p를 그대로 두고, 다르면 출력 · 257이다. Premultiplied 묶음의 합에 들지 않는다. 이 단이 바꾸지 않는 칠 layer는 `Excluded`다. 구멍 평면은 지금 방식에 관계없이 더하기로 병합하는데, `Replace`와 `Excluded`는 구멍에서도 그 뜻대로 한다.
- 단의 입력은 병합과 같은 코드로 만든다. 높이는 `MergeHeights`, weight는 `MergeUnfinishedWeights`다. 아래에 단이 있으면 그 단의 값이 들어 있다. brush가 받는 weight가 8 bit이므로 입력의 해시도 8 bit로 낸다.
- 한 layer의 brush 여럿은 GPU에서 이어진다. CPU를 거치는 것은 단마다 한 번이다.

**합성 읽기**는 끝을 둘로 나눈다(`TerrainCombinedEnd`). "layer L의 데이터까지"(`LayerData`)는 L의 단을 넣지 않고, "layer L까지"(`LayerResult`)는 넣는다.

| 읽는 곳 | 끝 |
| --- | --- |
| 조각과 칠 도구가 보는 값(`ReadCombinedHeights`에 고른 layer) | 고른 layer의 데이터까지 |
| 도구가 쓰기 전에 빼는 아래 값(`TerrainLayerHeights`) | 바로 아래 layer까지 |
| 패치가 읽는 앞 값(`ReadTerrainPatchBase`) | 패치의 layer 바로 아래까지 |
| 단의 입력 | 그 layer의 데이터까지 |
| Collapse All, 내보내기의 합친 값 | 모두 |

셋째 줄까지는 `NotReady`가 없다. 저장한 값이나 임시 값을 그대로 읽는다.

**메모리와 파일.** 저장하는 평면은 바뀐 component뿐이고 정점마다 높이 2 byte, 칠 layer마다 1 byte다. 4033 × 4033 전체를 바꾸는 단 하나와 칠 layer 넷이면 압축 전 98 MB다. 도는 동안에는 그때 입력이 같은 크기만큼 더 든다. 지형 모드를 나가고 낡은 단이 없으면 그때 입력을 놓는다. 편집 데이터에만 있고 쿠킹한 지형에는 없다.

## 18.6 그리는 차례

`TerrainEditorBrushes`가 단 하나씩 돌린다. `TerrainEditorMerge`가 쥔다. 도는 동안 셸에 프레임을 요청한다. 읽기의 결과를 기다리는 동안에도 요청한다. 셸은 render target의 읽기가 남은 것을 모른다.

1. **고르기.** 가장 아래의 낡은 단을 고른다. 실패한 단은 상태가 바뀔 때까지 건너뛴다. 지형이 여럿이면 돌아가며 한다. 열린 Transaction이 있으면 시작하지 않는다.
2. **입력.** 종류마다 지형 전체의 입력을 만들고 component마다의 해시와 brush의 상태를 함께 쥔다.
3. **묶음 하나로 요청한다.** 아래를 한 프레임에 모두 줄에 넣는다. 대상(높이, 칠 layer마다)마다 되풀이한다.
   1. 입력 render target에 올린다.
   2. brush마다: 입력을 출력에 복사하고, `EditorScriptScope` 안에서 `RenderLayer`를 부르고, 입력과 출력을 맞바꾼다. 영역이 바뀌었으면 `Initialize`가 먼저다. 이 대상을 바꾸지 않는 brush는 부르지 않는다.
   3. 마지막 결과를 읽는다.
4. **기다리기.** 묶음이 끝나면 첫 오류와 함께 알림이 온다. 셰이더 컴파일과 텍스처 로드는 그리기 줄이 이미 기다린다.
5. **넣기.** Transaction이 없는 프레임에, 기록하지 않는 구간에서 한다(병합의 결과와 같다 — 5.7절). 견주고 행을 쓰고, 값이 달라진 component의 병합을 예약한다.

`RenderTargetScene`에 **묶음**을 더한다: `BeginGroup()`과 `EndGroup(done)`. 그 사이에 부른 올리기, 복사, 그리기, 지우기, 읽기는 모두 부른 순서로 줄에 선다. 지금은 `Upload`가 줄에 그리기가 있으면 `Busy`이고 `Read`는 그리기보다 앞설 수 있다. 묶음 밖의 동작은 바꾸지 않는다. `done`은 묶음의 요청이 모두 끝나면 첫 오류를 준다. 줄에 넣지 못하고 곧바로 거절된 그리기도 오류로 센다. 이미 묶음 안이면 `BeginGroup`은 `Busy`다. render target은 높이와 weight에 한 쌍씩이면 되고, 앞 대상의 읽기가 줄에서 끝난 뒤 다시 쓴다.

- **결과가 온 때.**
  - 단의 brush가 더해지거나 없어지거나 순서가 바뀌었으면 버리고 다시 돈다. undo로 지운 brush의 결과가 들어가지 않는다.
  - brush는 같고 상태만 바뀌었으면 부른 때의 상태로 넣는다. 넣은 프레임에 바로 낡음을 적는다(그 프레임에 저장해도 쿠킹이 거절한다). 낡은 채이므로 이어서 다시 돈다. 버리면 `EditorTick`에서 프레임마다 옮기는 brush의 결과가 영영 들어가지 않는다.
  - 입력만 바뀌었으면 넣는다. 행이 자기 입력의 해시를 가지므로 낡은 component는 그대로 낡았고, 다음에 다시 돈다. 프레임마다 `RequestUpdate`를 부르는 brush도 결과가 들어간다.
  - 다른 component의 입력만 바뀌었어도 지형 전체를 다시 그린다. brush가 이웃 정점을 읽을 수 있다. 그래서 단이 낡았는지는 단 전체로 본다.
- **붓을 누르는 동안.** 병합은 임시 값으로 프레임마다 따라온다. 손을 떼면 단이 돌고 맞는 값이 된다. brush나 지형을 gizmo로 끄는 동안도 같다: 놓은 뒤에 돈다.
- **위의 단.** 아래 단의 값이 바뀌면 위 단의 입력 해시가 달라져 저절로 낡는다. 결과가 같으면 거기서 멈춘다.
- **실패.** fault, 거절된 그리기, `Input()`에 그리기, NaN이나 무한대, 읽기 실패는 단의 실패다. 앞의 좋은 결과가 남고 낡음도 남는다. brush의 이름과 까닭을 한 번 알린다. brush의 상태가 바뀌거나, 갱신을 요청받거나, 프로그램을 다시 불러오면 다시 해 본다. 입력만 바뀐 것으로는 다시 하지 않는다. 장치를 잃어 버려진 묶음은 알리지 않고 다시 한다. 세 번 다시 해도 잃으면 연결을 새로 이을 때까지 기다린다. 패치의 텍스처를 기다리는 것처럼 입력을 만들지 못한 단은 그 텍스처나 병합이 바뀌면 다시 한다.
- **실패를 거두는 때.** brush를 되돌려 앞의 결과가 다시 맞으면 실패도 목록에서 사라진다. 다시 그리는 동안에는 남아 있고, 성공하거나 사용자가 다시 해 보게 하면 없어진다. 같은 brush가 같은 까닭으로 또 실패한 것은, 그 사이에 성공하거나 사용자가 다시 해 보게 하지 않았으면 알리지 않는다. 입력을 만들지 못하는 단은 병합마다, 스스로 바뀌는 brush는 프레임마다 다시 해 본다. 상태를 읽지 못한 지형도 갱신을 요청받으면 다시 읽는다.
- **막힌 병합.** 이미 예약한 병합은 다시 예약하지 않는다. 막히거나 실패한 병합의 예약은 남아 있다.
- **저장.** 낡은 종류를 행에 적는다(18.5절 `staleInputs`, `staleStates`). 다시 열면 이어서 돈다. 맞는 값이 되면 레벨이 바뀐 것으로 표시된다.
- **쿠킹**은 낡은 행이 있는 지형을 남은 병합처럼 거절한다(`TerrainComponentDataCooker`). 까닭에 "에디터에서 레벨을 열어 brush가 끝난 뒤 저장하라"와 layer의 GUID를 적는다. 쿠킹은 brush의 상태를 다시 계산하지 않는다. 스크립트가 돌아야 알 수 있는 값이 있어서다.
- **GPU가 없으면**(명령줄, 셸이 떨어짐) 돌리지 않는다. 저장한 값과 임시 값으로 병합하고 낡음을 남긴다.
- **높이의 형식.** 섞기를 받는 R32Float가 없는 장치에서는 단이 실패이고 까닭을 알린다. 지형의 한 변이 render target의 상한보다 커도 같다.
- **render target의 메모리.** 8129² 높이 한 쌍은 529 MB다. 단이 도는 동안만 있다. 스크립트의 필드와 머티리얼의 값도 사용자로 남으므로, 놓기 전에 1×1로 줄인다. 그 뒤에 스크립트가 옛 값에 그려도 결과에 들지 않는다.
- **걸린 시간.** 결과를 넣은 단마다 `TerrainEditorBrushes::LastRun()`과 Debug 로그에 구간별 시간을 적는다: 준비(아래 layer를 합침), 입력(픽셀로 바꿈), 기록(render target 만들기와 brush 부르기), 그리기(묶음을 보낸 때부터 알림까지 — 올리기, 복사, 그리기, 읽기), 넣기. 병합의 시간은 병합을 처리한 로그에 적는다.

## 18.7 다시 그리는 때

**상태 해시**는 단의 brush들을 순서대로 넣은 것이다. brush 하나는 형식의 버전, 클래스의 `TypeId`와 코드의 해시, 지형과 brush의 world 변환, 지형의 정점 범위, 바꾸는 칠 layer(푼 `AssetId`), 그리고 `updateOnPropertyChange`가 참이면 저장되는 필드의 값이다. 높이와 weight의 해시는 그 종류를 바꾸는 brush만 넣는다. 필드의 값은 저장 직렬화(`EncodeObjectRecord`)의 byte이고, 객체 참조는 그 객체의 GUID로 적는다. 보임, 붙임, 이름, 폴더처럼 결과에 들지 않는 Actor의 필드는 뺀다. 유지 자원처럼 저장하지 않는 필드는 애초에 들지 않는다.

**코드의 해시**는 클래스가 선언된 Sparks 모듈과 그 모듈이 직접, 또는 거쳐서 import하는 모듈의 모든 함수 본문 해시(`BytecodeFunction::bodyHash`)다. 도우미 함수를 고쳐도 다시 그린다. 본문 해시에는 위치와 주석이 들지 않으므로 주석만 고치면 그대로다. C++ 파생은 `TerrainBrush::CodeVersion()`이 준 수다.

- `updateOnPropertyChange`가 거짓이어도 변환과 코드는 든다.
- 프레임마다 견준다. 행의 상태와 다르면 그 종류가 낡았다. 옮기기, 필드 편집, 지우기, undo, 순서 바꾸기, 보임이 모두 이 판정으로 처리된다. 유효한 brush가 없어진 layer의 행은 병합이 지운다.
- 해시는 brush가 있는 지형에서만 프레임마다 낸다. component의 행은 해시나 지형, layer, 병합의 번호가 달라졌을 때만 견준다. 편집 기록에 남지 않는 변화(스크립트가 바꾼 값)가 있어 문서의 변경 번호로는 건너뛸 수 없다.
- brush가 가진 컴포넌트의 저장되는 값도 필드의 값이다. brush의 자리와 이름은 빼고 따로 넣는다.
- 코드의 해시는 `TerrainBrushCodeSource`가 준다. 에디터는 `TerrainBrushScripts`가 구현한다: 묶인 Sparks runtime의 `ScriptRuntime::ClassCodeHash`를 클래스마다 기억하고, 프로그램을 다시 불러오면 잊는다. import는 모듈의 문자열 표에 `<경로>:`로 적힌 이름으로 찾는다. 문장 안의 같은 글자도 import로 볼 수 있지만 그때는 한 번 더 그릴 뿐이다.
- `RenderLayer` 안에서 부른 `RequestUpdate`는 그 결과에 든 것으로 본다. 아니면 부를 때마다 다시 돈다.
- **내용으로 알 수 없는 것**은 요청으로 한다: 스크립트의 `RequestUpdate()`, 목록 메뉴의 Update, 콘솔 명령 `terrain.update_brushes`. 요청은 저장하지 않는다. 결과가 같으면 레벨도 바뀌지 않는다.
- **프로그램을 다시 불러오면** 코드의 해시가 달라진 brush만 낡는다. 실패한 단은 모두 다시 해 본다. `ScriptWorldSubsystem::Session()`과 `ScriptRuntime::ReloadCount()`를 견주어 안다. host를 새로 만들기도 하므로 번호만 보지 않는다. 다시 불러오면 저장하지 않는 필드가 처음 값일 수 있으므로 모든 brush의 `Initialize`부터 다시 부른다.
- brush가 읽는 머티리얼이나 텍스처를 고치면 저절로 알지 못한다(UE와 같다). Update를 쓴다.
- **`EditorTick`**은 `EditorScriptScope` 안에서 편집 World가 그려지는 프레임마다 부른다. 다른 Actor를 따라가는 brush가 여기서 자리를 견주고 `RequestUpdate()`를 부른다. fault가 난 brush의 `EditorTick`은 프로그램을 다시 불러오거나 `terrain.update_brushes`를 부를 때까지 부르지 않는다. 열린 Transaction이나 진행 중인 편집이 있는 프레임에는 부르지 않는다. 그때는 단도 돌지 않으므로 놓은 뒤에 불러도 결과가 같다. 지나간 시간은 다음 부름이 받는다.
- **스스로 바꾸는 brush.** 필드나 자리를 `RenderLayer`와 `EditorTick`이 바꾸면 편집 기록에 남지 않는다(EI13a 13a-D6). 상태 해시는 부른 뒤에 다시 내서 행에 적는다. 부른 뒤의 상태가 다음 판정의 기준이므로 한 번 바꾸고 마는 brush는 더 돌지 않는다. 부를 때마다 바꾸는 brush도 그 까닭으로는 돌지 않는다. 한 종류만 그린 부름이 다른 종류의 상태까지 바꾸면 다음에는 둘을 함께 그린다. 따로 그리면 서로를 번갈아 낡게 해 끝나지 않는다. `EditorTick`에서 프레임마다 저장하는 값을 바꾸는 brush는 멈출 때까지 돈다. 결과는 도는 대로 들어간다(18.6절). 그동안 낡은 채이므로 쿠킹할 수 없다. 저장하지 않는 필드를 바꾸는 것은 상태에 들지 않는다.

## 18.8 Sparks

새 모듈 `ScriptTerrain`이 `TerrainBrush`에 host 함수 둘을 넣는다(`extends: "TerrainBrush"`): `Input(): RenderTarget?`, `Output(): RenderTarget?`. 둘 다 유지 자원을 주므로 `effects: ["acquire"]`다. 받는 객체는 `ScriptStreamingBridge`처럼 `call.Refs()[0]`에서 푼다. `ScriptRenderingBridge`가 이미 있는 render target을 유지 자원으로 감싸는 공개 함수 `HoldTarget(ref)`를 준다.

- 값 하나가 사용자 하나이므로 스크립트가 필드에 담아 두어도 안전하다. 다음 부름에서는 다른 render target일 수 있다. 부름이 끝난 뒤 그린 것은 결과에 들지 않는다.
- `RenderLayer` 밖에서 부르면 Warning과 null이다.
- `Input()`에 그리면 Warning을 남기고 그 단은 실패다. 묶음이 도는 동안 입력을 대상으로 한 그리기와 지우기를 거절한다.
- `ScriptProgramHost`가 다른 bridge와 함께 넣는다. 게임에서는 두 함수가 늘 null이다.
- **RMC2607의 새 규칙:** `EditorOnly` 클래스가 `ScriptExtensible`을 스스로 적으면 노출한다. `ScriptType`만 적거나 상속으로만 닿은 `EditorOnly` 클래스는 지금대로다(오류, 또는 조용히 숨음). 노출한 클래스의 필드, 함수, 접근자, 이벤트도 노출할 수 있다(지금은 주인이 `EditorOnly`면 모두 거절한다). `EditorOnly` 필드와 함수는 여전히 노출하지 않는다. 게임 빌드에 없기 때문이다. descriptor를 읽는 쪽의 검사(`ModuleDescriptor`)도 같은 규칙이다.
- 게임 빌드의 Sparks 프로그램에는 brush 클래스의 코드가 남는다. 인스턴스가 없으므로 돌지 않는다. brush 스크립트의 `Asset(...)`이 가리키는 에셋은 쿠킹에 든다. 원하지 않으면 필드로 두고 레벨의 Actor에서 고른다. 그 참조는 Actor와 함께 빠진다.

## 18.9 붙이기와 검사

- **놓을 때.** 새로 생긴 brush는 Transaction을 닫기 전에 붙인다(15.7절 "처음 붙이기"와 같은 자리). 지형 모드에서는 고른 edit layer, 그 밖에서는 지형의 첫 표준 layer다. 지형을 고르지 않았으면 brush와 같은 레벨에서, 원점 아래에 component가 있는 지형을 먼저 고른다. 고른 layer가 brush를 받지 않으면 붙이지 않는다. `order`는 그 layer의 가장 큰 값 + 1이다. 붙이기 전에 `EditorScriptScope`를 열고 `OnPlaced`를 부른다. 스크립트가 바꾼 자기 필드는 따로 기록하지 않아도 놓은 Transaction에 든다: 만들기의 undo는 없애기 직전의 저장 필드를 담고 redo는 그 값으로 객체를 다시 만든다. 저장하지 않는 필드는 redo 뒤 처음 값이고 `OnPlaced`도 다시 부르지 않는다. 실패하면 Warning을 남기고 놓는다.
- **목록의 Duplicate**는 지금 고른 layer의 끝에 붙인다(UE와 같다). 보통의 복제와 붙여넣기는 원본의 지형과 layer에 붙이고 맨 뒤에 둔다. 다른 레벨이면 놓을 때와 같다.
- **떼기.** 메뉴의 Remove는 `terrain`과 `editLayer`를 비운다. Actor는 남는다. 뗀 brush의 복사본도 떼인 채다.
- **지형을 바꾸면**(Inspector) `editLayer`가 같은 편집에서 따라간다: 지금 layer가 새 지형에 있으면 그대로, 아니면 brush를 받는 첫 layer, 비우면 0이다.
- **차례를 바꾸면** 그 layer의 `order`를 0부터 다시 매긴다. `order`가 같으면 `BrushKey` 순이다. 잠긴 layer에서는 거절한다(UE의 끌기와 같다).
- **늘 로드한다.** brush는 가까울 때만 로드하는 Actor가 될 수 없다(UE `bIsSpatiallyLoaded = false`, `CanChangeIsSpatiallyLoadedFlag`).
- **Collapse.** 위나 아래 layer에 붙은 brush가 있으면 거절한다. 글은 UE와 같다. 조작 함수도 거절한다.
- **Collapse All.** 단의 값까지 합쳐 바닥에 굽고, 그 지형의 brush를 모두 뗀다. 낡은 단이 있으면 거절하고 까닭을 보인다(`BrushesUpdating`). 고친 뒤 아직 병합하지 않아 행이 모르는 낡음도 합치면서 찾아 거절한다. 실패하는 brush는 숨기거나 떼면 된다. 숨긴 brush가 있으면 굽지 않고 뗀다는 것을 확인 창에서 알린다.
- **Resize, component 더하기와 빼기, region 바꾸기.** brush는 새 지형의 같은 layer에 다시 붙는다(15.3절의 패치와 같다). 옛 행은 옮기지 않는다. 새 component는 행이 없으므로 brush가 다시 돌 때까지 입력 그대로다. 낡은 단이나 실패한 단이 있는 채 Resize하면 brush가 만든 모양을 잃을 수 있어 거절한다(`TerrainResizeRefusal::BrushesUpdating`). 마지막 병합이 적은 낡음으로 본다. 그 뒤의 편집은 brush가 새 지형에서 다시 돌며 따라간다.
- **레벨을 옮기거나 지형을 지우면** brush는 붙지 않은 것이 되고 알린다.

| 문제 | 알림 |
| --- | --- |
| 붙지 않았다 | "This brush is not assigned to a terrain edit layer." |
| 지형이나 layer가 없다, layer가 brush를 받지 않는다 | 까닭과 함께 |
| 지형과 레벨이 다르다 | 지형의 레벨로 옮기라고 알린다 |
| 바꾸는 종류가 없다 | 도구(18.10절)는 까닭을 보이고 놓지 않는다. UE는 아무 말 없이 놓지 않는다. 다른 길로 놓으면 Warning을 남기고 붙인다. `ReceivePlaced` 뒤에 본다. 뒤에 껐으면 알리지 않는다 |
| 지형에 없는 칠 layer 이름 | 그 이름만 건너뛰고 알린다 |
| 스크립트 fault, 그리기 실패, 읽기 실패 | brush의 이름과 까닭. 앞 결과가 남아 있음을 함께 알린다 |

알림은 지형 모드의 알림 자리(15.11절)에 하나로 모으고, 까닭마다 로그에 한 번 남긴다.

## 18.10 화면

자리와 순서는 UE 그대로다. 이름은 "Script Brush"다.

### 18.10.1 도구

- `ScriptBrush`는 Manage 탭의 끝이다. 칸은 brush 클래스 하나(`ClassRef<TerrainBrush>`, 추상이 아닌 파생)다. 사용자 설정에 저장하지 않는다.
- 클래스를 고르고 지형을 왼쪽으로 누르면 그 자리에 Actor를 만든다. 지형의 주인과 같은 레벨이고, 회전은 0, 이름은 "<지형>_<클래스>"다. 그 brush를 고르고 클래스 칸을 비운다. undo 하나다.
- 클래스가 비었거나 누른 곳에 지형이 없으면 누름은 보통의 선택이다. 그래서 놓은 brush를 눌러 고를 수 있다. 클래스를 고른 동안은 모드가 누름을 gizmo보다 먼저 받는다. gizmo 위를 눌러도 새 brush를 놓는다.
- `ReceivePlaced`를 부른 뒤에도 바꾸는 종류가 없으면 만든 것을 되돌리고 까닭을 보인다.
- 고른 layer가 brush를 받지 않거나, 잠겼거나, 숨었으면 칸을 끄고 까닭을 보인다(UE `CanEditLayer`). 고른 클래스가 있으면 비울 수 있게 켜 둔다. 레벨을 고칠 수 없을 때는 늘 끈다. 패널에서 이 칸의 묶음은 "Script Brush"다.
- brush만 골랐을 때 레벨의 이동 gizmo를 쓴다. 지형이 함께 선택되어 있으면 쓰지 않는다. 이 도구에서 Delete 같은 편집 명령은 레벨 편집기의 것이다.
- brush는 Mirror와 Splines를 뺀 모든 도구에서 고를 수 있다. 도구를 나가면 brush의 선택을 푼다.

### 18.10.2 목록

"Edit Layer Script Brushes"는 고른 edit layer의 brush를 그리는 차례로 보인다. 맨 위가 처음 그리는 brush다. edit layer 목록이 보이는 도구에서 그 아래에 있다. brush를 받지 않는 layer면 까닭 하나만 보인다. 받는데 brush가 없으면 없다는 안내를 보인다.

| 칸 | 하는 일 |
| --- | --- |
| 눈 | 보임 |
| 이름 | Actor의 이름 |
| 상태 | 갱신 중(그리는 중이거나 차례를 기다림), 실패, 막힘(같은 layer의 다른 brush가 실패해 단 전체가 앞 결과로 남음), 없는 칠 layer를 가리킴. 맞으면 비어 있다. 실패의 툴팁은 까닭과 "앞 결과가 남아 있음"이다. 숨긴 brush는 상태가 없다 |
| 토글 셋 | 높이, 칠 layer, 구멍을 바꾸는지 |

- 줄을 누르면 `ScriptBrush` 도구가 되고 그 brush만 선택된다. 선택된 brush의 줄이 강조된다.
- 끌면 차례가 바뀐다. edit layer 목록의 줄에 놓으면 그 layer의 끝으로 옮기고 그 layer를 고른다. 같은 layer나 brush를 받지 않는 layer에는 놓을 수 없다. 잠긴 layer의 brush는 끌 수 없고, 잠긴 layer에 놓을 수도 없다.
- 메뉴는 Show Only Selected, Hide Selected나 Show Selected, Update, Duplicate, Remove다. 메뉴를 연 줄 하나에 듣는다. Update는 그 brush가 있는 단을 다시 그리고, 실패해 멈춘 것도 다시 해 본다. 저장할 것이 없으므로 undo에 남지 않는다.
- Duplicate는 Actor를 통째로 복제한다(하위 객체 포함). 편집기의 Actor 복제 기능 위에 만든다.
- edit layer 목록의 메뉴에는 Brushes 묶음이 있다. Assign Existing Brush의 하위 메뉴에 같은 레벨의 붙지 않은 brush가 나온다. 붙은 곳의 지형이나 layer가 사라진 brush도 든다. 붙일 것이 없거나 layer가 받지 않으면 꺼진 "None" 하나고 툴팁이 까닭이다.

잠긴 layer에서는 놓기, 붙이기, 차례 바꾸기, 떼기를 거절하고 까닭을 보인다. 보임과 토글, Update는 된다. UE는 목록의 끌기만 막는다. Rocks는 layer가 가진 brush의 목록을 바꾸는 도구와 패널의 조작을 모두 막는다. Inspector의 필드 편집은 막지 않는다.

토글은 목록의 값이 아니라 brush의 지금 값을 뒤집는다. Show Only는 고른 layer가 아니라 그 brush의 layer에 듣는다. 하지 못한 까닭은 도구, 지형, layer를 바꾸거나 잠금을 바꾸면 없어진다.

### 18.10.3 Inspector

`TerrainBrush`의 배치는 이렇다. `editLayer`는 고른 brush 모두가 가리키는 지형에서 brush를 받는 layer의 목록이다(15.11절의 패치 행과 같다). `order`는 보이지 않는다. "Settings" 묶음에 `Update Terrain` 단추를 둔다. 편집 World 밖(prefab 원형)에서는 단추가 꺼진다.

### 18.10.4 알림

지형 모드의 알림 자리(15.11절)에서 패치의 알림 아래에 상자 하나를 둔다. 여럿이면 앞의 것을 보인다.

1. 고른 지형의 brush를 읽지 못함(`TerrainError`). 이때 줄은 모두 실패다.
2. 실패한 단: 실패가 하나면 brush의 이름과 까닭, 여럿이면 수. 앞 결과가 남아 있음을 함께 알린다.
3. 단 하나가 1초 넘게 걸림(첫 셰이더 컴파일): "Updating script brushes".
4. 붙지 않은 brush의 수.

모드는 `TerrainEditorBrushes`의 상태 번호(`StatusSerial`)와 지금 시각으로 패널을 다시 읽을 때를 정한다. 시험은 시각을 준다. 상태는 레벨이나 입력이 그대로인 채 바뀌므로 `TerrainEditorWorldService`가 프레임마다 견줘 `SetOnBrushStatusChanged`의 콜백을 부르고, 모듈이 편집 모드에 갱신을 청한다.

## 18.11 만드는 것과 단계

| 단계 | 내용 | 모듈 |
| --- | --- | --- |
| TN15s1 | RMC2607의 규칙, `TerrainBrush`와 struct, 등록, 붙이기와 검사, 순서와 떼기의 조작 | MetaCompiler, Terrain, TerrainTools |
| TN15s2 | `TerrainBrushStageData`와 저장(편집 데이터의 새 버전), `Replace`, 병합과 임시 값, 합성 읽기의 끝, Collapse와 Collapse All, 쿠킹의 거절 | Terrain, TerrainTools |
| TN15s3 | `RenderTargetScene`의 묶음, 상태 해시, `TerrainEditorBrushes`(18.6절), 콘솔 명령 | WorldIntegration, TerrainTools, TerrainEditor |
| TN15s4 | `ScriptTerrain`, `HoldTarget`, 프로그램을 다시 불러올 때, `EditorTick` | ScriptRendering, ScriptTerrain, ScriptGame, TerrainEditor |
| TN15s5 | 18.10절 | TerrainEditor |
| TN15s6 | 예제 brush와 머티리얼(TestContentTerrain), 측정, 화면 확인 | TestContentTerrain |

GPU 접점은 가상 클래스 `TerrainBrushRenderer`이고 s3에 둔다. s3의 시험은 메모리 구현으로 돈다. s2에는 그리는 쪽이 없다: 시험이 `StoreTerrainBrushHeights`와 `StoreTerrainBrushWeights`로 결과를 적는다. s2만 있으면 brush가 있는 지형은 Resize와 Collapse All을 할 수 없으므로 s3과 함께 push한다.

측정(s6): 2017², 4033² 지형에서 brush 하나의 갱신 시간을 18.6절의 구간과 병합으로 나눠 잰다. 묶음 안의 올리기와 읽기는 따로 알 수 없으므로 아무것도 그리지 않는 brush의 시간으로 본다. 그 시간을 뺀 나머지가 그리기다. 레벨 파일이 커지는 크기도 잰다. 늦음이 눈에 띄면 바뀐 사각형만 그리는 길(UE의 `FInputWorldArea`처럼 brush가 읽는 여백을 스스로 밝힌다)을 더한다. `TerrainBrushArea`가 이미 영역을 받으므로 스크립트는 바뀌지 않는다.

## 18.12 시험

| 항목 | 단언 |
| --- | --- |
| 값 | 65536개 높이가 cm와 왕복해 그대로(scale.Z가 100, 37.5, 음수, 1/128), weight 256개, 빈 칸 |
| 클래스 | `EditorOnly`와 `ScriptExtensible`을 함께 적은 클래스가 schema에 나옴, `ScriptType`만 적으면 RMC2607, 노출 필드의 규칙, 레벨과 prefab 쿠킹이 Sparks 파생의 인스턴스를 뺌 |
| 붙이기 | 고른 layer, 받지 않는 layer, 복제 둘, 다른 레벨, 떼기, Collapse 거절, 낡은 채 Collapse All과 Resize 거절, undo 한 번 |
| 병합 | 아무것도 그리지 않는 brush의 결과가 brush가 없을 때와 16 bit까지 같음(높이, 칠 layer, 구멍, Premultiplied 묶음), 바꾸지 않는 칠 layer가 그대로, 숨긴 layer와 alpha 0, 아래와 위에 단이 있음, 한 layer의 brush 둘의 차례 |
| 임시 값 | 그때 입력이 있을 때와 없을 때, 자르기, 행이 없을 때, 맞는 값이 온 뒤 임시 값이 남지 않음 |
| 합성 읽기 | 표의 줄마다 끝이 맞음, brush가 있는 layer와 그 위 layer에서 조각을 되풀이해도 값이 흐르지 않음 |
| 낡음 | 옮기기, 필드, undo, 순서, 보임, 코드 바꾸기, 저장하고 다시 열면 그리지 않음, 패치의 행과 섞이지 않음 |
| 진행 | 그리기 거절과 실패, 읽기 실패, NaN, 도는 동안 입력이 바뀜, 도는 동안 brush의 상태가 바뀜(undo 포함), brush와 지형과 레벨이 사라짐, 셸이 떨어짐, 장치를 잃음, Tryout 시작, 지형 둘 가운데 하나가 실패 |
| 묶음 | 올리기, 복사, 그리기, 읽기의 순서, 거절된 요청의 오류가 `done`에 옴, 겹친 묶음, 취소, 묶음 밖의 동작이 그대로 |
| 저장과 쿠킹 | 낡은 채 저장하면 쿠킹이 거절, 다시 열어 끝나면 받음, 명령줄 병합이 같은 값 |
| Sparks | `RenderLayer`의 값, `Input`과 `Output`이 밖에서 null, 세 함수의 fault, `EditorTick`과 `RequestUpdate`, 스스로 값을 바꾸는 brush가 멈춤, 다시 불러오기, host를 새로 만듦 |
| 화면 | 도구로 놓기, 목록의 모든 조작을 실제 UI로, 산맥에 놓은 예제 brush의 앞뒤 화면 |

## 18.13 교차 검증에서 바뀐 것

초안을 셋이 따로 보았다: 같은 요구로 만든 독립 설계, 반례 찾기, UE와 Rocks의 사실 확인.

| 초안 | 바꾼 것 | 까닭 |
| --- | --- | --- |
| 결과가 올 때까지 그 종류의 병합을 막는다 | 결과를 저장하고 임시 값으로 병합한다(TND59, TND64) | 실패한 brush 하나가 지형의 모든 편집을 막는다. 레벨을 새로 열면 막힌 채 시작하고, 명령줄에서는 풀 길이 없다 |
| 패치의 행과 한 배열 | 다른 배열 | 패치의 판정이 brush의 행을 지워진 패치로 보고 지운다 |
| weight를 AlphaBlend로 넣는다 | `Replace`(TND67) | 8 bit를 거치면서 brush를 놓기만 해도 값이 달라진다. 구멍은 섞기 방식을 보지 않는다 |
| 결과에 layer의 alpha를 건다 | 0일 때 끄는 것만 한다 | UE와 같게 한다. 반쯤 섞는 것은 brush의 머티리얼이 할 수 있다 |
| `WaitDraws` | 묶음 | 그리기만 기다려서는 올리기가 `Busy`이고 읽기가 앞설 수 있다. 거절된 그리기가 "그리지 않음"으로 보인다 |
| 그리지 않으면 앞 결과를 쓴다 | 부르기 전에 복사한다 | 일부만 덮거나 반투명한 머티리얼의 나머지가 비어 있다 |
| 새 클래스 표시 `EditorOnlyInstances` | RMC2607을 좁게 푼다(TND63) | `EditorOnly` 클래스는 게임 빌드에도 등록된다. 새 표시는 거르는 곳을 하나만 빠뜨려도 게임에 들어간다 |
| 예제가 `Input()`의 값을 바로 넘긴다 | 필드를 거친다 | Sparks가 거절한다 |
| 프로그램을 다시 불러오면 모든 brush를 그린다 | 코드가 바뀐 클래스만 | 상관없는 스크립트를 고칠 때마다 지형 전체를 다시 그린다 |
