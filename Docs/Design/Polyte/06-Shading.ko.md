# 6. 셰이딩과 렌더러 연결

## 6.1 내보내기

visibility buffer에서 다음을 만든다. 모두 전체 화면 픽셀 pass다. 스텐실과 bin 번호는 PY7에서 넣는다. 보통 메시의 스텐실도 base pass가 쓰기 때문이다.

| 출력 | 내용 |
|---|---|
| 장면 깊이 | 깊이 값. 보통 메시와 깊이 시험을 함께 한다 |
| 스텐실 | 보통 메시와 같은 비트(decal 받기, 조명 채널 등) |
| velocity | 인스턴스의 이전 변환으로 픽셀마다 계산. 움직이지 않은 인스턴스는 쓰지 않는다(보통 경로와 같은 규칙). WPO가 있는 cluster는 이전 프레임 WPO도 계산한다 |
| 셰이딩 bin 번호 | 픽셀이 속한 섹션 머티리얼의 bin(16비트) + 플래그 |

### 6.1.1 깊이

`PolyteDepthExportPixel`이 `SV_Depth`로 쓴다. 빈 픽셀은 버린다. 깊이 시험은 GreaterEqual이므로 Main 뒤와 Post 뒤에 같은 pass를 두 번 돌려도 된다. 그 뒤의 보통 depth prepass와 base pass는 지우지 않고 이어 그린다. prepass를 끈 view도 Polyte 깊이는 base pass보다 먼저 있어야 하므로 이 pass는 그대로 돈다. 그때 culling은 가림을 보지 않는다(이전 HZB의 조건이 prepass다).

### 6.1.2 velocity

보통 velocity pass가 만든 대상에 이어 쓴다. `PolyteVelocityExportPixel`은 visibility buffer의 깊이를 `SV_Depth`로 내고 GreaterEqual로 시험해, 보통 메시에 가린 픽셀을 건드리지 않는다.

어느 인스턴스가 velocity를 쓰는지는 보통 경로와 같은 CPU 판정이다(움직임, 화소 애니메이션, WPO, 화면에서 너무 작은 물체 빼기). 결과를 culling 후보의 첫 word에 플래그로 싣고, 그 word는 보이는 cluster까지 그대로 간다. 픽셀은 5.6.1절의 무게중심 좌표로 local 위치를 되찾아 현재와 이전 변환을 곱하고 `EncodeSceneVelocity`로 적는다. UE는 깊이에서 world 위치를 되찾아 역변환을 곱하지만, 변환의 역행렬을 GPU Scene에 두지 않아도 되고 한 축을 누른 물체에서도 맞는 이 방식을 쓴다.

머티리얼이 velocity를 바꾸는 bin은 그 뒤에 머티리얼 셰이더로 한 번 더 쓴다(PY8). WPO(이전 프레임 WPO가 필요하다), pixel depth offset, temporal 반응성, motion vector offset이 그렇다. Masked뿐이면 필요 없다. 래스터가 이미 버렸고 위치는 고정 기능과 같다.

- 셰이더는 보통 메시의 `VelocityMaterialVertex`·`VelocityMaterialPixel`을 정점 입력 `Polyte`로 컴파일한 것이고, 6.2.2절의 타일 목록으로 bin마다 그린다(PYD33). 깊이 대상은 머티리얼 깊이이고 Equal이다. 위의 네 가지를 쓰지 않는 머티리얼에는 컴파일하지 않는다(`PolyteMaterialVelocityNeeded`).
- 섹션의 화소 애니메이션 표시는 보통 메시처럼 그리기 플래그로 준다.
- 이전 위치도 세 정점에서 구해 보간한다. pixel depth offset은 다시 계산하지 않고 visibility buffer의 깊이를 쓴다.
- culling 후보의 velocity 플래그가 없는 인스턴스의 픽셀은 버린다. 그래서 쓰는 인스턴스의 규칙은 한 곳이다.
- pass는 둘이다. offset을 내지 않는 bin은 `Velocity.PolyteMaterials`가 velocity 하나에, motion vector offset을 내는 bin은 `MotionVectorOffset.Polyte`가 velocity와 offset 대상 둘에 쓴다. 보통 메시에 그런 묶음이 없어도 Polyte에 있으면 offset 대상을 만들고 합치는 pass를 돌린다.
- 타일 목록은 view마다 한 번만 만든다. prepass가 있는 view는 velocity가 base pass보다 앞이므로 velocity pass가 만든 것을 base pass가 이어 쓴다. prepass가 없는 view는 반대다. 어느 쪽이든 불투명 깊이가 끝난 뒤다.

## 6.2 머티리얼 셰이딩

셰이딩은 화면을 8×8 픽셀 타일로 나눠 bin마다 타일 목록을 **픽셀 셰이더**로 그린다. 픽셀 셰이더는 보통 메시의 base pass와 같은 파일, 같은 진입점(`GBufferPixel`, `LayeredGBufferPixel`)이다. 바뀌는 것은 정점 입력뿐이다. 새 정점 입력 타입 `Polyte`의 정점 쪽은 타일 사각형을 내고, 픽셀 쪽은 visibility buffer에서 표면 값을 되찾아 같은 `MaterialInputs`를 채운다.

UE 5.8은 compute로 한다. Rocks는 다르게 한다(PYD26). GBuffer C가 sRGB여서 UAV로 쓰려면 형식을 바꿔 여는 view가 필요하고, quad 이웃 읽기에는 wave 연산 지원이 필요한데 둘 다 엔진에 없다. 픽셀 셰이더로 그리면 Layered 저장, GBuffer D, 보기 모드, holdout, 앞으로 생길 base pass 기능이 모두 그대로 동작하고, 카드 캡처와 머티리얼 가시화도 같은 방법으로 쓴다. compute로 옮기는 것은 나중의 최적화다.

### 6.2.1 셰이딩 bin

bin 하나는 그리기 상태가 같은 픽셀의 묶음이다. 키는 base pass 그리기 항목의 머티리얼과, 픽셀 셰이더의 답을 바꾸는 그리기 플래그 넷(decal 받기, 접촉 그림자, 자기 전용 그림자, holdout), 라이트맵 atlas(없으면 null — Renderer 30.8.1절)다.

- `PolyteShadingBinTable`(장면마다 하나, 섹션 상태 표가 가진다)이 키마다 번호를 주고 쓰는 섹션 수를 센다. 0이 되면 번호를 다시 쓴다. 번호는 1부터 65535까지이고 0은 "셰이딩하지 않음"이다. 넘치면 그 섹션을 가진 행을 대체 메시로 그리고 Warning을 한 번 낸다.
- 번호는 섹션 상태 word의 위 16비트에 둔다(6.3절). 그래서 머티리얼이나 플래그가 바뀌면 그 행의 줄만 다시 올린다. 플래그 변경도 `ChangedSectionRows()`에 넣는다.
- 표는 bin마다 쓰는 행을 세지 않는다. view는 자기 후보 행의 섹션을 훑어 그릴 bin의 bit 집합을 만든다. 화면에 없는 bin도 간접 그리기 하나를 내지만 타일이 0개라 비용이 작다.
- 네 플래그의 판정은 `BasePassDrawStateOf` 하나이고 보통 메시의 묶음도 이것으로 나뉜다.

### 6.2.2 pass

`BasePass.Polyte`는 보통 base pass **뒤에** 돈다. 나머지 다섯(타일 준비)은 view마다 한 번, 타일을 처음 쓰는 pass 앞에서 돈다. prepass가 있고 머티리얼 velocity가 필요하면 velocity 앞, 아니면 `BasePass.Polyte` 앞이다. 어느 쪽이든 그때의 장면 깊이는 최종 깊이이므로 가려진 Polyte 픽셀을 셰이딩하지 않는다. 스텐실이 보통 base pass보다 먼저 서도 된다. 보통 base pass는 그때 스텐실을 지우지 않고 이어 쓴다.

| pass | 종류 | 내용 |
|---|---|---|
| `Polyte.MaterialDepth` | 전체 화면 PS | visibility buffer의 픽셀 → cluster → 섹션 상태 word → bin. `bin / 65536`을 `SV_Depth`로 `D32Float` 임시 텍스처에 쓴다. 비었거나, 보통 메시가 앞에 있거나, bin이 0이면 버린다. 이 값은 float에 정확히 담긴다 |
| `Polyte.TileCount` | compute 8×8 | 타일 안의 서로 다른 bin마다 그 bin의 타일 수를 1 늘린다 |
| `Polyte.TileArgs` | compute 64 | bin마다 목록 자리를 나누고 간접 인자 `{6, 타일 수, 0, 0}`을 쓴다 |
| `Polyte.TileList` | compute 8×8 | 같은 판정을 다시 해 bin의 목록에 타일 좌표를 적는다 |
| `Polyte.Stencil` | 전체 화면 PS | decal을 받는 bin의 픽셀에 장면 스텐실 ReceiveDecal을 세운다. 보통 메시가 base pass에서 쓰는 비트와 같다 |
| `BasePass.Polyte` | raster | 대상은 base pass와 같고 이어 그린다. 깊이는 `MaterialDepth`를 읽기 전용으로 붙이고 비교는 Equal이다. bin마다 간접 그리기 하나이고 사각형의 z가 그 bin의 깊이 값이다. 깊이 시험이 그 bin의 픽셀만 남긴다 |

- 타일 하나에 든 bin은 많아야 픽셀 수만큼이고, bin 하나의 타일은 많아야 모든 타일이다. 목록의 크기는 view 픽셀 수와 타일 수 × bin 수 가운데 작은 쪽이라 넘칠 수 없다. 원소는 타일 x, y를 16비트씩 담은 word다.
- bin마다 상태 word 셋(타일 수, 목록의 시작, 적은 수)을 둔다. bin 0의 시작 자리는 나눠 준 목록의 끝이다(`Shared/PolyteShadingLayout.h`). decal을 받는지는 view의 bin마다 word 하나로 올린다. 받는 bin이 없으면 스텐실 pass를 넣지 않는다.
- 자리 나누기는 bin끼리 순서가 섞여도 되므로 atomic 더하기 하나다. 앞에서부터 합을 구하는 pass가 필요 없다.
- 간접 그리기의 `firstInstance`는 쓰지 않는다. D3D12에서 `SV_InstanceID`에 더해지지 않기 때문이다. 정점 셰이더가 bin 번호(그리기 상수)로 목록 시작을 읽는다.
- 색 대상 하나라도 clear가 필요하면(보통 base pass가 아무것도 그리지 않는 view) 보통 base pass가 먼저 지운다. 이 pass는 늘 Load다.
- GBuffer D·E와 Layered 저장 버퍼를 쓸지 정할 때 Polyte bin의 머티리얼과 라이트맵 atlas도 센다. 화면에 Layered 표면이 Polyte로만 있어도 저장 버퍼가 생긴다. Layered resolve는 이 pass 뒤에 한 번 돈다.
- bin의 머티리얼을 GPU에 준비하지 못하면 그 bin의 픽셀은 셰이딩하지 않고 Error를 낸다. pass 자체를 넣지 못하면 `RendererPolyte::MarkUnavailable`로 다음 프레임부터 대체 메시를 그린다(PYD24).

### 6.2.3 정점 입력 `Polyte`

픽셀 쪽이 하는 일이다.

1. visibility buffer에서 cluster 자리와 삼각형 번호를 읽고, page에서 삼각형의 세 정점(위치, 법선, tangent, UV, 색)을 푼다.
2. 세 정점마다 보통 메시와 같은 중간값과 `EvaluateMaterialVertex`를 계산한다. 정점에서 계산하는 UV와 보간 값(customized UV, Vertex Interpolator)이 보통 메시와 같은 뜻이 된다. 보통 메시 정점 입력의 함수를 그대로 부르므로 식이 둘로 갈리지 않는다.
3. 5.6.1절의 무게중심 좌표와 그 화면 기울기로 모든 보간 값을 세 자리에서 구한다. 이 픽셀 `c`, 오른쪽 이웃 `cx`, 아래 이웃 `cy`다. 이웃의 무게중심 좌표는 `b + ∂b/∂x`처럼 **이 픽셀에서 편 1차식**이다. 그래서 늘 같은 삼각형 위의 점이고, 삼각형이 지평선을 넘는 자리에서도 값이 튀지 않는다.
4. `svPosition`은 타일 사각형의 z가 아니라 표면의 깊이로 바꿔 둔다.
5. 앞면 판정은 visibility buffer를 그릴 때와 같은 식(삼각형의 화면 넓이 부호와 변환의 행렬식)이다. `SV_IsFrontFace`는 타일의 것이라 읽지 않는다.

셰이딩 pass가 하지 않는 일이 둘 있다. Masked의 버림은 래스터가 이미 했으므로 다시 버리지 않는다. pixel depth offset도 래스터가 옮긴 깊이를 남겼으므로 `SV_Depth`를 내지 않는다. 이 pass의 깊이 대상은 머티리얼 깊이라 내면 bin 시험이 깨진다.

**자원.** visibility buffer와 page는 메시 pass의 공용 파라미터가 아니라 `PolyteSurfaceParameters`로 따로 바인딩한다(PYD29). 이름 있는 버퍼 자리 가운데 정적 메시가 쓰지 않는 넷(skin, morph, cloth, 지형)을 page, 보이는 cluster 목록, bin 상태, 타일 목록이 다시 쓴다. Vulkan의 raw 버퍼 상한(셰이더마다 넷) 안에서 픽셀 셰이더와 정점 셰이더가 둘씩 쓴다. 섹션 표(`polyteSections`)와 blue noise(`polyteBlueNoise`)는 voxel(10.7절)이 UV 밀도와 법선 표본에 쓴다. GPU 머티리얼은 보통 pass와 Polyte pass의 자원 표를 하나씩 가진다.

이웃 픽셀의 법선과 반사 벡터는 노멀맵을 다시 읽지 않는다. 정점 법선의 변화를 이 픽셀의 최종 법선에 더해 편다. 이 값은 텍스처 좌표가 반사 벡터나 픽셀 법선에서 나온 때(예: 반사 벡터로 cube 읽기)의 mip을 정하는 데만 쓰인다.

### 6.2.4 기울기

픽셀 셰이더이지만 이웃 픽셀이 다른 삼각형이나 다른 bin일 수 있어 하드웨어의 암묵 미분을 믿을 수 없다. 그래서 생성 원문이 기울기를 직접 계산한다(PYR3, [MaterialSystem 7.9절](../MaterialSystem/07-CodeGeneration.ko.md)). 암묵 샘플의 좌표로 이어지는 값만 `c`, `cx`, `cy` 세 자리에서 계산하고 그 차로 `SampleGrad`를 부른다. `ddx`와 `ddy` 노드도 같은 차다. 연쇄 법칙 식을 연산마다 만드는 UE(`MaterialDerivativeAutogen`)와 달리 차분이라 미분 규칙이 없는 연산이 없다(PYD27).

임의 HLSL 노드가 안에서 직접 부르는 `Sample`과 `ddx`는 하드웨어 미분을 그대로 쓴다. 삼각형 경계에서 mip이 틀릴 수 있다. UE의 Nanite 셰이딩도 같은 제한이 있다.

### 6.2.5 쿠킹과 대체

- `Polyte`는 사용자가 고르는 usage가 아니다. 프로필의 `polyte`가 켜져 있고 최종 usage에 `StaticMesh`나 `SkinnedMesh`가 있으면 쿠커가 더한다. 그래서 프로필을 켜지 않은 프로젝트의 셰이더 수는 그대로다.
- 지형의 Polyte 조합 머티리얼(지형 16.5절)만 usage에 `Polyte`를 직접 담고 `StaticMesh`는 없다. 프로필을 끄면 쿠커가 그 `Polyte`도 뺀다. 렌더러는 `polyteShaders`를 `StaticMesh`와 따로 판정하고, 이런 머티리얼은 `RenderInstancePolyteOnly` 인스턴스만 그린다(개정 30).
- `Polyte` 정점 입력은 GBuffer pass의 셰이더를 컴파일한다. 머티리얼이 필요로 하면 머티리얼 래스터(5.7절)와 velocity(6.1.2절) pass도 컴파일한다. 다른 메시 pass의 것은 만들지 않는다. 64비트 저장 이미지를 지원하는 형식(D3D12, Vulkan)의 불투명과 Masked 표면이다.
- 머티리얼에 이 셰이더가 없으면(프로필을 켜기 전에 쿠킹한 에셋 등) 그 행은 대체 메시로 그린다. 틀린 그림보다 보통 메시가 낫다는 PYD23과 같은 규칙이고 Warning을 머티리얼마다 한 번 낸다.
- 엔진 기본 머티리얼은 프로필과 상관없이 이 형식들에서 늘 `Polyte` 셰이더를 가진다. 머티리얼이 없는 섹션도 셰이딩할 수 있어야 한다. velocity 셰이더도 다른 pass처럼 늘 컴파일한다(쿠킹의 완결 검사 — 기본 머티리얼은 모든 pass의 대체라 빠지는 pass가 없어야 한다). 머티리얼 래스터, 그림자, custom depth·집기·선택 깊이 셰이더는 깊이를 정하는 머티리얼에만 있는 것이라 그 검사에서 뺀다(`ShaderTypeDomainSpecific`). 깊이를 정하지 않는 기본 머티리얼은 고정 기능 래스터가 그린다.
- 프로젝트의 셰이더 라이브러리에 Deferred 경로가 없으면 장치가 지원해도 Polyte를 쓰지 않고 page도 올리지 않는다(PYD30).
- 깊이를 정하는 머티리얼(Masked, WPO, pixel depth offset)은 래스터 셰이더까지, velocity를 바꾸는 머티리얼은 velocity 셰이더까지 있어야 Polyte 셰이더가 있는 것으로 본다. 정적 조명을 쿠킹하는 형식에서는 lit 머티리얼의 라이트맵과 볼륨 정책 base pass도 있어야 한다(Renderer 30.7.13절·30.8.3절). 하나라도 빠지면 대체 메시다.

UE는 GBuffer를 쓰지 않는 픽셀의 압축 상태를 되살리는 FastTileClear를 쓴다. 픽셀 셰이더로 그리면 필요 없다.

## 6.3 섹션 상태

섹션마다 켜고 끄는 상태(숨김, 그림자, 카드 캡처, 외곽선 강조)는 cluster가 아니라 **머티리얼 표**에 둔다. 표는 인스턴스의 프리미티브마다 섹션 수만큼의 줄을 가지고, 한 줄은 래스터 bin 둘(기본, 그림자)과 셰이딩 bin, 플래그다.

| 상태 | 처리 |
|---|---|
| 섹션 숨김(메시 편집기 섹션 끄기, 컴포넌트의 머티리얼 구간 숨김) | 두 래스터 bin 모두 "그리지 않음" |
| `castShadow` 꺼진 섹션 | 그림자 view에서만 숨긴 섹션과 같다(아래 "섹션의 그림자") |
| 카드 캡처 제외(`affectDistanceFieldLighting` 등) | 섹션의 값은 거리장과 카드를 만들 때, 인스턴스의 값은 카드를 놓을 때 본다. 캡처는 보통 메시처럼 가리지 않으므로 표에 상태가 없다 |
| 양면 머티리얼 | 뒷면을 버리지 않는 bit |
| 화소 애니메이션 머티리얼 | velocity에 표시를 쓰는 bit |
| 머티리얼 없음 | 기본 머티리얼의 셰이딩 bin |
| 편집기 섹션 강조·격리(Renderer 49.10절) | 격리는 나머지를 숨긴다. 강조는 외곽선이고, 강조하지 않는 섹션에 `PolyteSectionNotOutlined`를 켜 선택 깊이에서 뺀다 |

표는 `PolyteSectionTable`(typed uint 버퍼, 줄마다 원소 하나 — raw 버퍼는 Vulkan 셰이더마다 넷까지라 아낀다)이고 PY6이 bit 셋, 양면과 숨김과 화소 애니메이션을 넣는다. 위 16비트는 PY7의 셰이딩 bin이고(6.2.1절), 래스터 bin은 같은 번호를 쓴다(PYD32). 줄의 시작은 GPU Scene 항목 `WorldOffset`의 w에 정수값 float로 둔다. 상한은 1,600만 줄이다. 줄을 갖는 것은 메시에 Polyte 데이터가 있는 정적 메시 행뿐이고 `ElementRangeAllocator`로 나눈다. 인스턴스 플래그나 머티리얼 때문에 지금 대체 메시로 그리는 행도 줄을 가진다. 그래서 줄의 자리는 인스턴스가 사는 동안 바뀌지 않는다. 표가 넘치면 그 행은 대체 메시로 그리고 Warning을 한 번 낸다.

장면마다 표가 하나이고 `RendererPolyte`가 가진다. `RenderScene`은 그리기 항목을 다시 만들거나 지운 행을 `ChangedSectionRows()`에 모은다. 렌더러가 GPU Scene 갱신 앞에서 표를 갱신하고 목록을 비운다. 갱신이 실패하면 목록이 남아 다음 프레임에 다시 한다. 줄의 값은 보통 메시의 그리기 항목에서 얻는다: base pass 항목이 컬하지 않으면 양면이고, velocity 항목이 머티리얼을 가지면 화소 애니메이션이다. 두 경로가 같은 판정에서 나오므로 어긋날 수 없다.

PY8 전에는 머티리얼 셰이더로 깊이나 velocity를 그려야 하는 섹션(Masked, WPO, pixel depth offset, temporal 반응성, motion vector offset)이 하나라도 있는 행은 대체 메시로 그린다(PYD23). PY8부터는 섹션 상태의 `PolyteSectionMaterialRaster` bit(보통 메시의 머티리얼 depth 항목이 있는 섹션)가 머티리얼 래스터(5.7절)로 보내고, 그 pass의 셰이더가 없는 머티리얼만 대체 메시로 간다. velocity만 머티리얼이 정하는 섹션은 고정 기능으로 래스터한다.

숨김과 외곽선 bit는 `RenderScene::SectionStates`에서 온다. 숨긴 섹션은 보통 메시의 그리기 항목이 없지만 cluster는 메시 전체에서 고르므로, 표의 `PolyteSectionHidden`이 있어야 빠진다. 외곽선 bit만 바뀐 행도 `ChangedSectionRows()`에 넣는다(그리기 항목과 그림자 캐시는 그대로다).

**섹션의 그림자(개정 92).** 그림자는 래스터 bin을 따로 두지 않는다. `castShadow`를 끈 섹션의 상태에 `PolyteSectionNoShadow`를 켜고, 그림자의 후보(그림자 atlas와 가상 그림자)에는 `PolyteDrawsShadow`를 붙인다. 후보의 bit는 `PolyteDrawsTwoSided`처럼 보이는 cluster까지 그대로 간다. 셰이더는 섹션 상태를 늘 cluster의 bit와 함께 읽는다(`PolyteSectionState`): 둘 다 서 있으면 `PolyteSectionHidden`을 더해 준다. 그래서 고정 기능 칸, 머티리얼 목록, 변위 patch, voxel이 모두 같은 판정으로 빠지고 셰이더 조합도 늘지 않는다. UE Nanite는 그림자 pass에서 `bCastShadow`가 없는 래스터 bin을 건너뛴다(`NaniteCullRaster.cpp:5665`).

**섹션마다의 값.** 줄의 시작 앞에는 섹션마다 word 셋이 거꾸로 있다(`시작 − 1 − 3 × (섹션 + 1)`부터). 처음 둘은 UV 밀도(9.2절)이고 셋째는 변위가 사라지는 깊이(9.4.2절)다.

상태가 바뀌면 그 프리미티브의 줄만 다시 올린다. 메시 데이터와 cluster는 바뀌지 않는다. 대체 메시로 그릴 때와 Polyte로 그릴 때 같은 상태가 같은 결과를 내는 것을 시험한다.

## 6.4 다른 기능

| 기능 | 연결 |
|---|---|
| 그림자 | cascade·spot·cube 면을 view 배열로 한 번에 culling하고 보통 메시와 같은 그림자 atlas에 하드웨어로 그린다(5.8.2절) |
| GBuffer decal·DBuffer | 장면 깊이와 GBuffer에 이미 들어 있으므로 그대로 받는다. DBuffer는 셰이딩 픽셀 셰이더가 보통 메시와 똑같이 읽는다 |
| custom depth·stencil | 켠 인스턴스만 스텐실 (값, mask)마다 view 번호 하나로 골라 하드웨어로 custom depth에 그린다(5.8.3절) |
| 선택·집기 | 보통 메시와 같은 대상에 하드웨어로 그린다(5.8.3절) |
| Radia 카드 캡처 | 페이지마다 view 하나로 골라 머티리얼 셰이더로 캡처 atlas에 바로 그린다(5.8.4절) |
| 거리장·물리·Ignis·내비게이션 | 모두 원래 LOD 0에서 만든다(3.5절). Ignis도 원래 LOD 0을 가림으로 넣는다(PYD12) |
| 정적 조명 | 라이트맵과 볼륨 라이트맵을 모두 읽는다. 라이트맵을 가진 섹션은 atlas마다 bin이 나뉘고(6.2.1절), 라이트맵 UV와 기울기는 page에서 되찾은 삼각형에서 구한다(Renderer 30.8절). 라이트맵이 없는 bin은 볼륨이 켜진 장면에서 볼륨 정책 셰이더로 그린다(Renderer 30.7.13절) |
| 인스턴스 메시(ISM) | 인스턴스마다 GPU Scene 행이 있고 인스턴스 culling이 그 행을 받는다(PYD42). custom data, random, fade는 보통 메시의 묶음과 같은 공급(`MATERIAL_SUPPLY_INSTANCE_GROUP`)을 지난다 |
| 반투명·하늘·안개·구름·후처리 | 장면 깊이만 읽으므로 바뀌는 것이 없다 |
| path tracing·하드웨어 RT | 대체 메시 |
| 장면 캡처, 반사 캡처 | 일반 view와 같다. 캡처 view는 자기 이전 HZB가 없으므로 Main pass만 돈다 |

## 6.5 시각화

`ViewDesc::polyteVisualization`이 종류를 고른다. 후처리 사슬이 톤 매핑과 SMAA 뒤, 다른 가시화 앞에서(`PostChainStage::VisualizePolyte`) visibility buffer를 다시 읽어 색을 칠한다. PY6c가 Triangles, Clusters, Raster Mode를, PY10b가 나머지를 넣는다.

| 종류 | 색 |
|---|---|
| Triangles | cluster 자리, GPU Scene 행, 삼각형 번호의 해시 |
| Clusters | cluster 자리(`PolyteDrawCluster::place`)와 행의 해시 |
| Raster Mode | 소프트웨어 파랑, 하드웨어 주황 |
| Mask | Polyte가 그린 픽셀은 모두 초록 |
| Groups | cluster 머리의 묶음 번호와 행의 해시. 같은 묶음은 함께 자세해지고 거칠어진다 |
| Instances | 행의 해시 |
| Pages | page 자리(`place >> 12`)의 해시 |
| Raster Bins | 고정 기능으로 그린 섹션은 어두운 보라 하나, 머티리얼 래스터(5.7절)는 bin의 해시 |
| Shading Bins | 셰이딩 bin의 해시 |
| Material Count | cluster에 든 섹션 구간 수의 해시 |
| Overdraw | 픽셀을 덮은 삼각형 수 `n`을 `1 − 2^(−0.15 · n)`으로 바꿔 plasma 색 지도에 넣는다 |
| Overview | 화면을 4 × 3으로 나눠 원래 화면과 위의 열한 종류를 함께 보인다 |
| Fallback | 보통 메시로 그린 인스턴스와 그 이유(6.5.2절). UE에 없다 |
| Assembly Parts | 조립 메시의 부품마다 다른 색이다(11장). 조립 메시 자신의 cluster(바탕과, 부품을 합쳐 줄인 단계)는 어두운 파랑, 조립 메시가 아니면 회색이다. UE는 붙임마다 색이 다르다. 여기서는 붙임마다의 색을 Clusters에서 보므로 부품으로 나눈다 |

UE의 Primitives는 넣지 않는다. Rocks의 GPU Scene 행은 프리미티브이자 인스턴스라 Instances와 같은 그림이다. 인스턴스 메시가 들어오면(PYD42) 더한다.

칠하는 규칙은 모든 종류가 같다.

- 출력 픽셀은 가운데가 놓인 render 픽셀 하나를 읽는다. 업스케일러가 있으면 render 픽셀이 그대로 크게 보인다.
- 자리로 색을 정하므로 카메라가 움직여도 같은 cluster는 같은 색이다.
- 음영은 삼각형 면의 기울기다. device 깊이는 면 위에서 화면 좌표에 선형이므로(원근은 `d − M22 ∝ 1/z`) 이웃 픽셀과의 차로 view 공간 법선이 바로 나온다. 양쪽 이웃 가운데 차가 작은 쪽을 써서 윤곽을 건너지 않는다. 음영은 `0.35 + 0.65 · |n.z|`다. Overdraw에는 음영을 주지 않는다. 색이 곧 값이기 때문이다.
- 보통 메시가 앞에 있는 픽셀(장면 깊이가 visibility의 깊이보다 가깝다)과 Polyte가 아닌 픽셀은 원래 색의 1/4이다. 그 view에 Polyte가 하나도 없으면 화면 전체가 그렇다. Overdraw는 가려진 픽셀에도 값을 칠한다. 그린 비용은 가려져도 든다.
- 왼쪽 위에 종류의 이름, 색의 뜻, 통계(6.5.3절)를 쓴다. Overview는 칸마다 이름을 쓴다.
- 후처리를 끈 view, 하늘빛·반사 capture view는 그리지 않는다. 장치가 Polyte를 지원하지 않으면 한 번 알리고 화면을 그대로 둔다. 렌즈 왜곡은 마지막 단이 한다(54.8절의 가시화 규칙).

### 6.5.1 Overdraw

고른 cluster를 모두 한 번 더 그린다. `R16Float` 대상에 삼각형마다 1을 더하고(blend 더하기) 깊이는 보지 않는다. 정점은 하드웨어 래스터와 같은 식이고, 소프트웨어로 그렸던 cluster와 머티리얼 래스터 섹션(변위를 더하지 않은 자리)도 든다. 숨긴 섹션과 버리는 쪽 면은 빠진다. voxel cluster는 맞은 brick마다 1을 더한다(10.8절). Main과 Post를 합친 간접 그리기 인자는 `PolyteRasterArgsCompute`가 같은 버퍼의 셋째 자리에 적는다.

UE는 래스터할 때 원자 연산으로 세므로 모든 래스터 셰이더에 판이 하나씩 더 있다. Rocks는 이 종류를 볼 때만 따로 그린다(PYD46). Masked가 버린 픽셀도 세는 점이 다르다.

### 6.5.2 Fallback

"왜 이 메시는 Polyte가 아닌가"에 답한다. 보이는 보통 메시 행마다 이유 하나를 얻는다(`PolyteRowSource::FallbackOf` — 그릴지 정하는 판정과 같은 함수다).

| 이유 | 1.3절 | 색 |
|---|---|---|
| Polyte를 쓰지 않는 화면(꺼짐, Forward+, Wireframe) | 1, 2 | 회색 |
| 스킨 메시이고 `render.polyte.skinned`가 꺼졌다 | 8.1 | 청록 |
| 메시에 Polyte 데이터가 없다 | 3 | 빨강 |
| 루트 page가 아직 올라오지 않았다 | 3 | 노랑 |
| 컴포넌트가 껐다 | 4 | 파랑 |
| 지원하지 않는 머티리얼이거나 아직 준비되지 않았다 | 5 | 자홍 |
| Masked이고 `render.polyte.allow_masked`가 꺼졌다 | 5 | 주황 |
| 머티리얼에 Polyte 셰이더가 없거나 섹션 표나 bin이 찼다 | 5, 6.2.5 | 흰색 |

픽셀이 어느 보통 메시의 것인지는 화면에 남지 않는다. 그래서 인스턴스의 경계 상자를 그리고, **그 픽셀의 장면 깊이에서 되찾은 자리가 상자 안일 때만** 이유의 색을 원래 색에 섞는다(PYD47). 상자가 겹치면 작은 상자가 이긴다. 큰 것부터 그린다. 상자는 world에서 1 cm와 1%만큼 키워 평평한 메시도 잡는다. 상자 밖으로 나간 WPO와 상자 안에 든 다른 보통 메시의 픽셀은 틀릴 수 있다. Polyte가 그린 픽셀은 Mask와 같은 초록이고, 주 pass에서 숨긴 인스턴스는 세지 않는다. 인스턴스 묶음은 그리는 인스턴스마다 상자 하나이고 수도 인스턴스로 센다. 고른 chunk가 거리의 경계에 걸칠 수 있으므로 인스턴스의 그리기 거리를 하나씩 잰다. GPU Scene 행을 기다리는 인스턴스는 상자 없이 수에만 든다. 왼쪽 위에 이유마다 색과 인스턴스 수를 쓴다.

### 6.5.3 통계

`RendererGpu::PolyteStatisticsNow()`가 마지막으로 읽은 값을 준다. 시각화가 글자로 쓰므로 에디터에서도 같은 값이 보인다.

| 묶음 | 값 |
|---|---|
| culling | 본 인스턴스와 다시 본 인스턴스, 노드, cluster 후보, 보이는 cluster(소프트웨어, 하드웨어), 그 삼각형 수(소프트웨어, 하드웨어), voxel cluster와 brick(10.8절), 변위를 나눈 pass 하나에서 가장 많았던 patch와 작은 삼각형(9.4절), 목록이 넘친 횟수 |
| 스트리밍 | 메시와 준비된 메시, 루트 page, 올라온 스트리밍 page, 요청한 page, 읽는 page, 지금까지 내린 page, 포기한 page, 화질 배율 |

삼각형 수는 보이는 목록에 넣을 때 cluster의 삼각형 수를 더한 카운터 둘이다. 화면이 여럿이면 카운터는 프레임마다 하나씩 돌아가며 읽으므로(5.5.4절) 마지막에 읽은 화면의 값이다. 몇 프레임 늦다.

### 6.5.4 에디터의 보기 메뉴

편집 viewport의 View Modes 메뉴(RocksStrata 37.12절 6)에서 보기 모드 여섯 아래에 Visualization 묶음을 둔다. 하위 메뉴 넷이 **Polyte Visualization**, **Layered Surface Visualization**, **Radia Visualization**, **Distance Field Visualization**이고, 렌더러의 종류를 모두 라디오 항목으로 보인다(UE의 Nanite Visualization·Lumen 하위 메뉴). UE는 거리장 둘을 Show > Visualize의 show flag로 둔다. 모두 화면을 덮는 그림이라 한 번에 하나만 뜻이 있으므로 여기 모은다.

1. 시각화는 보기 모드 하나처럼 고른다(`EditorViewportView::SetVisualization`). 고르면 보기 모드는 Lit이 되고, 보기 모드를 고르면 시각화가 꺼진다. 원근과 직교가 따로 기억하고 저장하지 않는다.
2. 콤보 글은 시각화의 이름이다(UE `GetViewModesSubmenuLabel`).
3. 렌더러에 종류를 더하면 `EditorViewportVisualization.cpp`에도 항목을 더한다. 시험 `EditorViewport_VisualizationMenusListEveryMode`가 빠진 종류를 잡는다.
4. 명령이 아니라 메뉴 항목이므로 단축키가 없다. UE의 명령에도 기본 단축키가 없다.
5. 레벨 viewport와 에셋 미리보기가 같은 메뉴를 쓴다.

### 6.5.5 품질 묶음과 메시 편집기

- 품질 묶음은 두지 않는다(PYD48). 기기에 맞추려면 플랫폼이나 프로젝트의 설정이 `render.polyte.*`를 직접 정한다.
- 메시 편집기의 "Polyte Settings" 칸은 이미 값을 쓰고, 저장하면 쿠킹이 새 설정으로 다시 짓는다. UE처럼 모았다가 한 번에 적용하는 것과 삼각형·정점 수 표시는 MeshEditor 9장의 축소 묶음(MX2c4)과 같은 틀이므로 그 단계가 함께 한다.
