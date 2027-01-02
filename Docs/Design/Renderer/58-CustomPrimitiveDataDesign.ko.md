# 렌더러(Renderer) 설계 — 58. custom primitive data 설계(ME7d3b)

[목차](README.ko.md)

## 58. custom primitive data 설계(2027-01-01, 개정 936)

`PrimitiveComponent`가 가진 float 36개([엔진 런타임 24.3.11](../EngineRuntime/24-ComponentData/24.3-Primitives.ko.md))를 머티리얼이 번호로 읽게 한다. 머티리얼 에디터의 탭은 [13.6절](../MaterialEditor/13-GraphToolsAndTabs.ko.md) ME7d3이고, 이 장은 장면 데이터와 셰이더 공급, 이름으로 값을 넣는 함수, 라이트 베이킹을 정한다.

### 58.1 근거(UE 5.8)와 목표

- **값.** primitive마다 float4 9개를 GPU Scene의 primitive 데이터에 둔다(`SceneData.ush` `CustomPrimitiveData[NUM_CUSTOM_PRIMITIVE_DATA]`).
- **갱신.** `UPrimitiveComponent::MarkRenderStateDirty` 대신 `FScene::UpdateCustomPrimitiveData`가 값만 바꾸고 GPU Scene 갱신을 표시한다. 프록시를 다시 만들지 않는다.
- **이름.** `UPrimitiveComponent::SetScalarParameterForCustomPrimitiveData`가 머티리얼 슬롯을 차례로 보고 그 파라미터가 있는 첫 머티리얼의 번호를 쓴다.
- **UE에 없는 것.** 이전 프레임의 값이 없어, 값이 WPO를 움직이면 velocity가 틀린다. 값이 바뀌어도 그림자 캐시와 런타임 가상 텍스처를 다시 그리지 않는다.

목표: 값을 매 프레임 바꾸어도 렌더 상태를 다시 만들지 않고, 그 값으로 움직인 WPO의 velocity가 맞고, 값이 모양을 바꾸는 머티리얼의 그림자가 낡지 않는다. 값이 없는 물체는 메모리도 셰이더 비용도 늘지 않는다.

### 58.2 장면으로 보내는 값(RenderData)

- `RenderInstanceDesc::customPrimitiveData`(`Span<const float>`, packet이 가진 메모리). 처음 값이다.
- `SceneChangeList::customPrimitiveDataUpdates`의 `RenderCustomPrimitiveDataUpdate{id, values}`. 값 전체를 바꾼다. 적용 순서는 스플라인 메시 갱신 뒤, 경계 갱신 앞이다. 같은 packet에서 더한 인스턴스에 와도 되고, 같은 물체에 여러 번 오면 마지막이 이긴다. 그리는 장면이 바뀐 것으로 센다(`HasDrawnSceneChanges` — 경로 추적의 누적이 다시 시작한다).
- 지형은 `TerrainRenderDesc::customPrimitiveData`(`Span<const float>`)로 처음 값을 보내고, 바뀐 값은 `SceneChangeList::terrainCustomPrimitiveDataUpdates`로 보낸다. 지형의 값 교체는 행의 revision을 올려 그림자 페이지를 모두 다시 그리므로 쓰지 않는다. 편집 선택 표시(`terrainEditorFlagUpdates`)와 같은 까닭이다. 렌더러의 테이블은 값을 행이 가진 자료에 복사하고 desc의 Span을 비운다.
- 이종 볼륨은 `RenderHeterogeneousVolumeDesc::customPrimitiveData`에 float4 9개를 값으로 담는다. 테이블이 desc를 그대로 복사해 가지므로 packet의 메모리를 가리키면 안 된다. 갱신은 이미 있는 desc 교체를 쓴다.
- 렌더러가 받을 때 비유한 값은 0이 되고 36개 뒤는 버린다. 계약 위반이 아니다: 편집과 에셋 읽기가 그런 값을 거르지 않는다(WE-D8).

### 58.3 GPU 배치

값은 인스턴스 묶음과 스플라인 메시가 쓰는 `InstanceCustomData` 버퍼(55.3·56.3절)에 같은 구간 할당기로 둔다. 메시 pass와 광선 머티리얼 pass가 이미 묶은 버퍼라 새 자리가 없다. 볼륨 안개의 voxel화 pass만 이 버퍼를 그래프에 선언하지 않으므로 CPD3에서 더한다.

- 물체 하나의 구간은 지금 값 `e`개와 이전 프레임 값 `e`개의 float4다. `e = ⌈수 ÷ 4⌉`이고 1–9다. 모자란 칸은 0이다.
- 구간의 첫 원소 + 1을 행의 `GpuSceneBoundsPadFloat4.w`에, `e`를 표시 비트 9–12(`GpuSceneInstanceCustomDataShift`, 4 bit)에 적는다. 값이 없으면 둘 다 0이다. 첫 원소는 할당기의 상한(2^24)으로 float가 정확히 담는다.
- 행을 싸는 자리마다 쓴다: 보통 행, 인스턴스 묶음의 모든 자리, 지형 행(바깥 행). 묶음의 자리들은 구간 하나를 같이 가리킨다. 라이트맵 행은 배치가 달라 쓰지 않는다.
- `e`가 커지면 새 구간을 얻고 옛 구간을 격리한다(다른 구간과 같은 규칙). 줄면 구간을 그대로 쓰고 남은 칸을 0으로 채운다. 지금 값과 이전 값이 모두 0개가 되면 놓는다.
- 버퍼가 가득 차 새 구간을 얻지 못하면 Error를 한 번 남기고(`groupTablesFull_`) 프레임마다 다시 얻는다. 그동안 가진 구간에 들어가는 값으로 그리고 나머지는 0이다. 스플라인 메시처럼 숨기지 않는다: 값이 0인 물체는 뜻이 있는 그림이지만 곧은 스플라인 메시는 아니다. 그런 물체가 든 그림은 캐시에 담지 않는다(`HasAllRows`).
- 값만 바뀌면 그 구간을 올린다. 구간이 바뀐 인스턴스 묶음만 모든 자리의 행을 다시 올린다. 묶음이 아닌 행은 하나뿐이라 늘 함께 올린다.
- 지형 행은 이전 변환도 지금 것이므로 이전 값도 지금 값이다.

### 58.4 이전 값과 velocity

스플라인 메시(56.4절)와 같은 규칙이다. 프레임의 첫 갱신에서 지금 값이 이전 값이 되고, 다음 프레임에 새 갱신이 없으면 이전 값을 지금 값에 맞춘다. 새 인스턴스와 이어지지 않는 이동(`ResetSceneVelocity`)은 이전 값도 지금 값으로 둔다.

WPO를 쓰는 행은 변환이 그대로여도 이미 velocity를 쓴다(`WorldOffsetWritesVelocity`). 값이 바뀐 것만으로 velocity에 들어가는 행을 늘리지 않는다: 픽셀 색만 바뀌면 움직인 것이 아니다.

### 58.5 셰이더 공급

- `GpuSceneInstance`에 첫 원소 + 1과 `e`를 더한다. `Scene/CustomPrimitiveDataRead.rsh`가 번호로 읽는다. 원소 번호가 `e` 이상이면 버퍼를 읽지 않고 0이다.
- `CustomPrimitiveData1(i)`는 float 하나, `CustomPrimitiveData4(i)`는 i부터 네 개다. 번호가 상수라 4의 배수면 원소 하나, 아니면 둘을 읽는다. 36을 넘는 성분은 0이다.
- 정점의 이전 프레임 평가(`MaterialPassPrevious…`)는 구간의 뒤쪽 절반을 읽는다. 머티리얼 문맥의 두 값을 이전 값이 있는 것으로 바꾼다(`MaterialContextValueTable`). 번역 결과가 달라지므로 `MaterialTranslationRuleVersion`을 올리고 `MaterialContext.rsh`를 다시 만든다.
- 인스턴스 묶음은 primitive 전체의 값이다(UE와 같다). 자리마다의 값은 `PerInstanceCustomData`다.
- 물체 행이 없는 pass는 0이다: decal, 라이트 함수, 후처리, render target 그리기, 볼륨 구름. 공급이 `MATERIAL_SUPPLY_OBJECT_ROW`를 0으로 정의해 버퍼를 읽는 코드를 만들지 않는다. 볼륨 구름의 공급은 물체 값 자체를 주지 않으므로(PRIMITIVE 없음) 정의 없이도 0이다.
- 이종 볼륨은 GPU Scene 행이 없다. 자기 상수에 `hvCustomPrimitiveData[9]`를 더해 읽는다. 이전 값은 쓰는 곳이 없다.
- 값을 읽지 않는 머티리얼의 컴파일 결과는 바뀌지 않는다. 공급 원문이 바뀌므로 셰이더 키는 모두 바뀐다.

### 58.6 값이 바뀌면 다시 하는 일

| 소비자 | 처리 |
|---|---|
| GPU Scene | 그 구간만 올린다(58.3절) |
| 그림자 캐시, 가상 그림자 페이지 | 깊이가 머티리얼을 읽는 행(`DepthUsesMaterial` — Masked, WPO, 반투명)과 변위를 쓰는 머티리얼이 있는 행만 `MarkRowShape(Vertices)`로 다시 그린다. `shadowCacheBehavior`가 `Rigid`나 `Static`이면 가상 그림자 페이지는 스킨 정점과 같이 다시 그리지 않는다. 불투명한 행은 그림자가 그대로다 |
| 런타임 가상 텍스처 | 그리는 행이면 그 자리의 페이지를 다시 그린다. 갱신이 행을 바뀐 목록(`virtualTextureRows_.Touch`)에 넣고, 값의 해시가 행의 내용 서명에 든다 |
| VCT voxel | 갱신이 행을 dirty 목록에 넣고, 값의 해시가 행의 머티리얼 키에 들어 그 행의 페이지를 다시 voxel화한다. 값을 프레임마다 바꾸는 행은 프레임마다 페이지 예산을 쓴다(CPD7에서 잰다) |
| Radia 카드 | 바로 다시 찍지 않는다. 카드의 주기적 갱신이 따라온다(UE Lumen과 같다) |
| 경로 추적 | 누적을 다시 시작한다(58.2절) |
| 광선의 마스크·투과 테이블 | 그대로다. 테이블은 (메시, 구획, 머티리얼)마다 하나라 값으로 마스크를 바꾸는 물체들은 광선에서 한 물체의 모양을 같이 쓰고, 바뀐 값은 순환이 따라온다. 인스턴스마다 다른 마스크의 일반 한계다([RayScene 8.2.4절](../RayScene/08-HitMaterials.ko.md)) |
| 지형 | 행의 revision은 올리지 않는다(거리장과 카드까지 다시 만들게 된다). 값의 해시가 그림자 서명(`TerrainShadowMaterialRevision`, 깊이가 머티리얼을 읽는 지형만), 가상 텍스처 서명, voxel의 머티리얼 값, 정점을 미는 지형의 광선 모양에 든다. `shadowCacheBehavior`가 `Rigid`나 `Static`이면 가상 그림자 페이지는 그대로다 |
| 거리장, HZB, culling, 정렬 | 값을 읽지 않는다. WPO가 커지는 몫은 머티리얼이 선언한 최대 변위다 |

행의 그리기 항목과 묶음은 바뀌지 않는다. 값이 다른 물체도 같은 묶음으로 그린다.

### 58.7 컴포넌트

- `PrimitiveComponent`의 실행 중 setter는 `MarkRenderStateDirtyIfPresent` 대신 protected virtual `OnCustomPrimitiveDataChanged()`를 부른다. 기본 구현은 렌더 상태를 다시 만든다. 파생 타입이 값만 보내는 길로 바꾼다.

| 타입 | 처리 |
|---|---|
| 메시 계열(`MeshComponent`) | `RenderSceneSubsystem::MarkCustomPrimitiveDataDirty(RenderPrimitiveId)` |
| `EffectComponent` | `PlumeSceneBridge::MarkCustomPrimitiveDataDirty(handle)`가 그 효과의 프리미티브를 표시한다 |
| `TerrainComponent` | 지형 값 갱신(`terrainCustomPrimitiveDataUpdates`) |
| `HeterogeneousVolumeComponent` | `ResendRenderValues` |

- packet을 만들 때 표시한 프리미티브마다 컴포넌트의 지금 값(`CustomPrimitiveData()`)을 읽어 갱신 하나로 보낸다. 같은 packet에서 더하는 프리미티브는 추가에 값이 들어 있으므로 갱신을 보내지 않는다. 거부된 packet은 표시를 되돌려 다음에 다시 보낸다.
- 메시를 바꾸는 동안에는 화면에 보이는 행(`RowOf`)으로 한 번만 보낸다. 교체는 추가가 아니라 `RenderInstanceMeshUpdate`라 값을 싣지 않는다. 아직 보내지 못한 표시는 교체를 마칠 때 스플라인의 표시와 같이 새 프리미티브가 물려받는다.
- Polyte로 그리는 지형은 여러 component가 인스턴스 하나다. 묶음의 component 값이 모두 같으면 그 값을 Polyte 메시에 옮긴다. 다르면 표현할 수 없으므로 0으로 그리고 지형마다 Warning을 한 번 남긴다. component들이 하나씩 바뀌는 중간을 다르다고 보지 않도록 다음 Tick에 한 번 옮긴다. UE는 Nanite 지형에 값을 옮기지 않는다.
- Details에서 고친 값과 실행 취소는 지금처럼 `EditEffect::Render`다. 편집은 프레임마다 일어나지 않고, 되돌리기가 보는 길을 하나로 둔다.

**이름으로 넣는 함수**(`MeshComponent`):

| 함수 | UE |
|---|---|
| `CustomPrimitiveDataIndexForScalar(Name)`, `…ForVector(Name)` | `GetCustomPrimitiveDataIndexForScalarParameter`, `…VectorParameter` |
| `SetScalarForCustomPrimitiveData(Name, float)`, `SetVectorForCustomPrimitiveData(Name, LinearColor)` | `SetScalarParameterForCustomPrimitiveData`, `SetVectorParameterForCustomPrimitiveData` |
| `SetScalarForDefaultCustomPrimitiveData`, `SetVectorForDefaultCustomPrimitiveData` | `SetScalarParameterForDefaultCustomPrimitiveData`, `…Vector…` |

- 머티리얼 슬롯을 0번부터 보고, 그 이름과 종류의 파라미터가 custom primitive data를 읽는 첫 슬롯의 번호를 쓴다(쿠킹이 적은 `MaterialParameterInfo::primitiveDataIndex`).
- 머티리얼을 아직 읽지 못해 답을 모르면 `NotReady`다. 그런 파라미터가 없으면 `NotFound`이고 값은 그대로다. UE는 아무 일도 하지 않고 돌아온다.
- 값을 자주 바꾸는 코드는 번호를 한 번 찾아 두고 `SetCustomPrimitiveData`를 쓴다.

### 58.8 라이트 베이킹(Ignis)

런타임이 값을 읽으면 굽기도 같은 값을 읽어야 구운 빛과 화면의 색이 같다. `BakeSupplyInstance`에 컴포넌트의 지금 값 36개를 더하고, 머티리얼 표면 캐시의 키에 그 머티리얼이 읽는 값을 넣는다. 처리기의 version Guid는 그대로 둔다: 값을 읽는 표면은 키가 길어져 옛 결과와 만나지 않고, 나머지 표면은 결과가 같으므로 모두 다시 평가할 까닭이 없다. 읽는 번호는 번역을 훑을 때 모은다(`BakeMaterialScan::customPrimitiveData`). sky 재질도 같은 값을 읽는다. 구름은 물체가 없어 0이다. 값을 읽지 않는 머티리얼의 키에는 넣지 않는다: 값만 다른 물체들이 표면 하나를 같이 쓴다. 굽기를 건너뛸지는 표면 키가 아니라 레벨 지문이 정하므로(`ExtractFingerprints`의 `WriteInstance`), 머티리얼이 읽는 값을 그 section의 digest 옆에도 쓴다. 읽지 않으면 쓰지 않아 이미 구운 레벨의 지문이 그대로다. 구운 뒤 바뀐 값은 구운 빛에 없다(UE와 같다).

### 58.9 단계, 결정, 시험

| 단계 | 내용 |
|---|---|
| CPD1 | RenderData와 `RenderScene`(58.2·58.4·58.6절) |
| CPD2 | GPU 배치(58.3절) |
| CPD3 | 셰이더 공급(58.5절)과 이종 볼륨의 상수, 안개 voxel화 pass의 선언 |
| CPD4 | 컴포넌트, `RenderSceneSubsystem`, 이름 함수, Plume(58.7절) |
| CPD5 | 지형과 이종 볼륨의 컴포넌트 |
| CPD6 | 라이트 베이킹(58.8절) |
| CPD7 | 머티리얼 에디터 미리보기의 캡처, Sandbox 장면 `CP` |

| ID | 결정 | 근거 |
|---|---|---|
| MRD65 | 값을 custom data 버퍼의 가변 구간에 둔다 | 행에 고정 칸을 두면(UE) 모든 행이 이전 값까지 288 byte 커진다. 행은 208 byte다. 새 버퍼는 모든 메시 pass의 자리를 하나 더 쓴다(MRD48) |
| MRD66 | 첫 원소는 `BoundsPad.w`, 수는 표시 비트에 둔다 | 행이 커지지 않는다. 수를 알아야 적게 쓴 물체의 뒤 번호가 0이다 |
| MRD67 | 이전 프레임의 값을 둔다 | 값으로 흔드는 식생의 velocity가 틀리면 TSR이 번진다. UE에는 없다 |
| MRD68 | 깊이가 머티리얼을 읽는 행만 그림자를 다시 그린다 | 색만 바꾸는 값이 그림자 캐시를 깨면 값을 자주 바꾸는 장면이 느려진다. UE는 다시 그리지 않아 낡은 그림자가 남는다 |
| MRD69 | 물체 행이 없는 pass는 0이다 | UE도 그 pass의 primitive 데이터는 빈 값이다 |

시험:
1. RenderScene: 추가와 갱신의 값, 같은 packet의 추가 뒤 갱신, 마지막 값, 비유한 값과 37번째 값, 이전 값이 다음 프레임에 맞음, 순간 이동, 죽은 id의 위반, 그림자 무효화가 Masked·WPO·변위 행에만 있음, 가상 텍스처 서명과 voxel 키가 값을 따름, 할당 실패.
2. GPU 배치: 구간의 내용(지금과 이전), 행의 번호와 비트, 값 없는 행은 0, 커질 때 옮김과 격리, 줄 때 0으로 채움, 모두 지우면 놓음, 묶음의 모든 자리가 같은 구간, 값만 바뀌면 행을 올리지 않음, 가득 참과 기다림, 지형 행, 버퍼가 늘 때 옮겨 온 행과 그 프레임에 바뀐 값.
3. 셰이더: 셰이더 모델마다 정점·픽셀·compute에서 두 값을 읽는 머티리얼의 컴파일, 이전 프레임 평가가 뒤쪽 절반을 읽음, 행 없는 pass가 버퍼를 묶지 않음, 번호 33–35의 Vector.
4. World: 값 바꿈이 프리미티브를 다시 만들지 않음, 같은 프레임의 여러 번은 갱신 하나, 거부된 packet, 메시 교체 중의 앞 프리미티브, 타입마다의 길, 이름 함수의 슬롯 순서와 종류와 오류 둘.
5. Ignis: 값이 다르면 표면이 다르고, 읽지 않는 머티리얼은 표면을 같이 쓴다. 굽기와 런타임의 값이 같다. 읽는 값만 바꾸면 레벨이 최신이 아니고, 읽지 않는 값을 바꾸면 최신이다.
6. Sandbox 장면 `CP`: 값으로 칠한 메시와 상수로 칠한 메시의 색, 값으로 민 WPO와 상수로 민 WPO의 깊이·그림자·velocity가 같다. 보통 메시, 인스턴스 묶음, 스플라인, Polyte, 스킨 메시, 지형, 이종 볼륨, 안개 안의 Volume 머티리얼을 놓는다.
   - 견주는 그림: 상수로 칠한 머티리얼을 쓰고, 값이 미는 만큼 변환을 옮긴 물체를 같은 프레임마다 그린다. 값으로 민 움직임은 변환의 움직임과 같아야 하므로 velocity도 견준다. WPO가 있는 물체는 멈춰 있어도 velocity를 쓰고 기준의 물체는 움직인 프레임에만 쓰므로 메시와 Polyte의 velocity는 (3)만 견주고, (2)와 (4)에서는 움직인 화소가 없는지 본다.
   - 색은 1–3번, 미는 높이는 6번에 둔다. 색이 원소 둘에 걸치고, 쓰지 않는 번호에는 다른 수를 넣어 번호가 어긋나면 드러난다.
   - 프레임: (1) 추가, (2) 그대로, (3) 높이를 바꿈, (4) 색을 바꿈, (5) 카메라를 옮김. 표면은 (4)부터 상수와 같은 색이고 그 앞은 달라야 한다. 안개와 이종 볼륨은 앞 프레임의 이력을 섞으므로 거꾸로 (3)까지 같고 (5)에서 달라야 한다((4)에는 새 색이 조금만 섞인다).
   - 부분 여섯을 따로 그린다: 메시들(보통, 묶음, 스플라인, 스킨), Polyte, 지형, 이종 볼륨, 안개 안의 Volume 머티리얼, 광선이 맞은 메시(보통, 스플라인, 스킨의 확산색과 정점 변위. 광선을 쏘는 장치의 Deferred). Polyte와 이종 볼륨은 Deferred에서만 그린다. 지형을 옮기는 것은 값 교체라 velocity가 없어 (3)의 velocity는 견주지 않는다.
7. 머티리얼 에디터: 미리보기의 자기 검사가 값을 켠 그림과 끈 그림이 다르고, 끄면 처음 그림으로 돌아오는지 본다.
