# 12. 대체 머티리얼(Polyte Override Material)

머티리얼이나 머티리얼 인스턴스는 Polyte로 그릴 때만 쓸 다른 머티리얼을 지정할 수 있다. UE의 Nanite Override Material이다. 예를 들어 원래 머티리얼은 반투명 잎이고, 대체 머티리얼은 Masked 잎이다. Polyte를 그리는 화면은 Masked 잎을 Polyte로 그리고, 그 밖의 화면은 반투명 잎을 대체 메시로 그린다.

상태: 설계(PYD89). 구현은 PY17이다.

## 12.1 값과 찾는 규칙

| 자리 | 필드 | 뜻 |
|---|---|---|
| `Material` | `SoftObjectRef<MaterialBase> virtualizedGeometryOverride` | null이면 대체가 없다 |
| `MaterialInstance` | `bool overrideVirtualizedGeometry`, `SoftObjectRef<MaterialBase> virtualizedGeometryOverride` | 앞이 참이면 자기 값(null이면 대체 없음 — 부모의 대체도 끊는다), 거짓이면 부모의 값 |

찾는 함수는 `ResolveMaterialPolyteOverride(registry, access, material)`이다. 규칙과 오류는 `ResolveMaterialSubsurfaceProfileOverride`와 같고, 루트 머티리얼에도 값이 있는 것만 다르다(UE `UMaterialInstance::GetNaniteOverride`, `MaterialInstance.cpp:2196`).

- 대체는 **한 번만** 따라간다. 대체 머티리얼에 다시 대체가 있어도 보지 않는다(UE `FStaticMeshComponentHelper::GetMaterial`). 그래서 서로를 가리켜도 돌지 않는다. 자기 자신을 가리키면 대체가 없는 것과 같다.
- 런타임 머티리얼은 부모 에셋의 대체를 쓴다. 파라미터 값은 대체 머티리얼에 옮기지 않는다(UE와 같다).

**참조는 Soft다.** 전의 형식 `MaterialAssetReference`는 id 값일 뿐이라 의존으로 남지 않는다. 값을 넣어도 대체 머티리얼이 쿠킹되지 않는다. UE는 hard 참조이지만 Polyte를 지원하지 않는 플랫폼에는 저장하지 않는다. Rocks는 Soft로 두고 필요한 물체가 있을 때만 올린다. 그래서 Polyte를 쓰지 않는 기기는 대체 머티리얼과 그 텍스처를 메모리에 올리지 않는다. 남는 차이는 하나다. Polyte를 끈 대상 프로필의 패키지에도 대체 머티리얼이 들어간다.

저장소에 이 값을 가진 에셋은 없다. 형식을 바꾸는 변환은 두지 않는다.

## 12.2 무엇으로 그리는가

| 그리는 길 | 머티리얼 |
|---|---|
| Polyte로 그리는 모든 pass(깊이, 속도, base, 그림자, custom depth, 선택, Radia 카드) | 대체 머티리얼. 없는 섹션은 원래 머티리얼 |
| 대체 메시(Forward+, Wireframe, Polyte를 끈 view) | 원래 머티리얼 |
| 광선 추적 | 원래 머티리얼. 대체 메시로 만들기 때문이다(UE의 Nanite 프록시도 대체 LOD에는 원래 머티리얼을 쓴다 — `NaniteResources.cpp:1533`) |

- **섹션 하나만 대체가 있을 때.** 대체가 없는 섹션은 원래 머티리얼을 쓴다.
- **판정(1.3절 5).** 섹션마다 실제로 쓸 머티리얼로 본다. 원래 머티리얼이 반투명이어도 대체가 Opaque이면 Polyte로 그린다. 반대로 대체가 반투명이면 인스턴스 전체를 대체 메시와 원래 머티리얼로 그린다. Masked 허용, 변위, 화소 애니메이션도 같은 머티리얼로 본다.
- **준비되지 않은 대체.** 로드나 셰이더를 기다리는 동안 Polyte 판정은 거짓이다. 그동안 대체 메시를 원래 머티리얼로 그린다. 엔진 기본 머티리얼로 바꾸지 않는다. 사라지는 프레임도 없다.
- **쓸 수 없는 대체.** 로드하지 못했으면 대체가 없는 것으로 보고 Warning을 한 번 낸다. 셰이더를 만들지 못했으면 대체 메시로 그리고 Warning을 한 번 낸다. UE는 기본 머티리얼로 그린다. Rocks는 멀쩡한 원래 머티리얼이 있으므로 그것을 쓴다.
- **그림자.** Polyte로 그리는 그림자는 대체 머티리얼의 마스크를, 대체 메시로 그리는 그림자는 원래 머티리얼의 마스크를 쓴다. 두 마스크가 다르면 그림자 모양도 다르다. 그 프레임에 Deferred view가 하나라도 있으면 그림자는 Polyte로 그린다(`AnyViewDrawsPolyte`). 그래서 Deferred view와 Forward+ view를 함께 그리는 프레임에는 Forward+ view의 물체가 대체 머티리얼 모양의 그림자를 받는다. 그림자를 view마다 따로 그리지 않는 한 피할 수 없고, UE에는 두 경로를 함께 그리는 일이 없다.
- **거리장과 voxel.** 거리장에 넣는지(`HasDistanceFieldMaterials`)는 장면에 하나인 값이다. Polyte로 그릴 수 있는 인스턴스는 대체 목록으로, 아니면 원래 목록으로 정한다.
- **bounds.** WPO 한도와 변위 길이는 두 목록 가운데 큰 값이다. 어느 쪽으로 그릴지는 view마다 정하기 때문이다.
- **끄기.** `render.polyte.material_overrides`(기본 1, UE `r.Nanite.MaterialOverrides`)를 끄면 모두 원래 머티리얼로 판정하고 그린다.

## 12.3 렌더러로 보내는 길

`polyteSectionMaterials`는 섹션 순서의 `RenderMaterialId` 목록이다. **비면 대체가 없다**(전과 같다). 비지 않으면 섹션 수와 같고, null인 칸은 원래 머티리얼을 쓴다. 수가 다르거나 살아 있지 않은 id면 그 명령은 `sectionMaterials`와 같은 규칙으로 거부된다.

| 들어오는 길 | 대체 목록 | 이유 |
|---|---|---|
| `RenderInstanceDesc` | 받는다 | |
| `RenderInstanceMeshUpdate` | 받는다 | 새 메시의 섹션에 맞춰 통째로 바꾼다 |
| `RenderInstanceMeshPrepare` | 받는다 | 대체 머티리얼의 파이프라인도 미리 만든다. 빠지면 메시를 바꾼 직후 Polyte로 그리지 못한다 |
| `RenderMaterialAssignment` | `polyteMaterial` 칸 하나 | 섹션의 머티리얼을 바꾸면 그 섹션의 대체도 함께 바뀐다. null이면 대체가 없다 |
| `RenderInstanceIndirectMesh` | 받지 않는다 | 그리는 메시가 Polyte이면 간접 메시를 쓰지 않는다. 쓰는 때는 대체 메시로 그리는 물체다 |
| 가상 텍스처 LOD(`RenderVirtualTextureLods`) | 받지 않는다 | 가상 텍스처에는 보통 메시로 그린다 |
| 지형의 Polyte 메시(`RenderInstancePolyteOnly`) | 받지 않는다 | 지형 행의 머티리얼과 견주어 고른다(지형 16.6절). 대체를 넣으려면 두 쪽을 함께 바꿔야 한다. 12.6절에 남긴다 |

`RenderScene`의 한 행은 대체 목록과 Polyte용 그리기 항목을 따로 가진다.

1. `PolyteDrawItems(row)`는 대체 목록이 있으면 그 목록으로 만든 `BasePass`와 `MaterialDepth` 항목이고, 없으면 `DrawItems(row)`다. `PolyteSectionTable`은 이 함수만 읽는다. Polyte의 다른 pass는 모두 그 표의 상태와 bin을 읽으므로 따로 고치지 않는다.
2. `PolyteMaterialsOf(row)`는 12.2절의 판정이다. 대체가 있는 섹션은 머티리얼의 판정이 Draw가 아니면 `Unsupported`다.
3. 머티리얼 사용자 수는 두 목록을 모두 센다. 목록을 바꿀 때는 새 것을 센 뒤에 옛 것을 놓는다.
4. 머티리얼이 바뀐 행을 찾을 때(`ApplyMaterialChanges`) 대체 목록도 본다.
5. 보통 메시의 항목과 `SectionStates`는 원래 목록으로만 만든다. `WaitingSections`와 `MissingDefaultSections`는 대체를 세지 않는다. 원래 머티리얼로 그릴 수 있기 때문이다.

## 12.4 게임 쪽(WorldIntegration)

1. `MaterialRenderInfo::polyteOverride`는 12.1절로 찾은 에셋 id다. 머티리얼이 준비되면 채운다.
2. 물체를 준비할 때 원래 머티리얼이 모두 준비된 뒤에 대체를 잡는다. 메시에 Polyte 데이터가 있고 컴포넌트가 Polyte를 끄지 않았고 렌더러가 Polyte를 그릴 수 있을 때만이다.
3. **대체를 기다리느라 물체를 늦추지 않는다.** 처음 그리는 물체는 원래 머티리얼만으로 추가하고, 대체가 준비되면 대체 목록을 보낸다. 옛 모습을 대신하는 물체는 지금 규칙대로 대체까지 기다린다.
4. 텍스처 스트리밍은 대체 머티리얼의 텍스처도 이 물체가 쓰는 것으로 센다. UV 밀도는 같은 섹션의 것이다. 원래 머티리얼의 텍스처도 계속 센다. 둘 가운데 무엇으로 그리는지가 view마다 다르기 때문이다.
5. 스킨 메시의 Polyte 판정(8.1.1절)과 LOD 미리 올리기도 대체 머티리얼로 본다. 막은 머티리얼(`SkinnedPolyteBlocker`)에는 실제로 막은 쪽을 적는다.
6. 편집기에서 머티리얼을 저장해 대체가 바뀌면, 그 머티리얼을 쓰는 물체를 다시 준비한다.
7. 실행 중 만든 메시는 Polyte가 없으므로 대체를 찾지 않는다.

## 12.5 쿠킹, 가져오기, 편집기

- 쿠킹은 이 값을 더는 막지 않는다(`CollectUsedPrerequisites`에서 뺀다). `MPQ-VirtualizedGeometry`는 충족된 선행으로 옮긴다. 셰이더와 번역 키는 바뀌지 않는다.
- UE 가져오기는 `NaniteOverrideMaterial`을 경고하는 대신 이 필드로 옮긴다. 인스턴스는 `bEnableOverride`도 옮긴다.
- 편집기의 행과 조작은 그대로다(MaterialEditor 15장). 저장하는 형식만 바뀐다.

## 12.6 남기는 것

| 항목 | 맡는 곳 |
|---|---|
| 지형의 Polyte 메시에 대체 적용 | Terrain과 함께 정한다 |
| 라이트맵 굽기. UE Lightmass는 Nanite로 그릴 물체를 대체 머티리얼로 굽는다(`Lightmass.cpp:1803`이 부르는 `GetMaterial`) | Ignis와 함께 정한다. 그 전에는 원래 머티리얼로 굽는다 |
| 런타임 머티리얼의 대체를 코드로 바꾸기(UE `UMaterialInstanceDynamic::SetNaniteOverride`) | 쓰는 곳이 생기면 |
| 컴포넌트의 머티리얼 목록에 대체 머티리얼 보이기(UE `MaterialList.cpp:343`) | Strata |

## 12.7 시험

| 시험 | 보는 것 |
|---|---|
| Material | 루트, 인스턴스의 자기 값, 없음으로 끊기, 부모로 내려가기, 끊긴 부모, 고리, 다른 타입. 저장과 로드, Soft 의존 |
| MaterialCook | 값이 있어도 쿠킹되고 경고가 없다. 대체 머티리얼이 의존에 있다 |
| UnrealExchange | 머티리얼과 인스턴스의 값, 켜고 끈 인스턴스 |
| RenderScene | 빈 목록은 전과 같다. 반투명과 Opaque를 바꿔 넣은 판정 네 가지. 준비 전과 후. 섹션 하나만 대체. bounds는 큰 쪽. 두 목록의 사용자 수(같은 머티리얼이 양쪽에 있을 때 포함). 메시 교체와 준비 요청. 섹션 배정. 설정을 끄고 켜기 |
| PolyteSectionTable | bin과 양면, 변위, 머티리얼 래스터 비트가 대체 머티리얼의 것이다 |
| WorldIntegration | 잡는 조건, 대체를 기다리는 동안에도 그림, 텍스처 쓰임, 다시 저장, 스킨 메시 판정과 막은 머티리얼, 런타임 머티리얼 |
| Sandbox 장면 | 같은 물체를 Deferred view와 Forward+ view로 그린다. 앞은 대체 머티리얼의 색, 뒤는 원래 머티리얼의 색이다. 설정을 끄면 둘 다 원래 색이다. 그림자 하나는 두 마스크가 다른 물체로 본다 |
