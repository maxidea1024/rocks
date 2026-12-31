# 12. 대체 머티리얼(Polyte Override Material)

머티리얼이나 머티리얼 인스턴스는 Polyte로 그릴 때만 쓸 다른 머티리얼을 지정할 수 있다. UE의 Nanite Override Material이다. 예를 들어 원래 머티리얼은 반투명 잎이고, 대체 머티리얼은 Masked 잎이다. Polyte를 그리는 화면은 Masked 잎을 Polyte로 그리고, 그 밖의 화면은 반투명 잎을 대체 메시로 그린다.

상태: 구현(PYD89). 값과 쿠킹, 가져오기, 편집기(PY17a), 렌더러(PY17b), 게임 쪽(PY17c)은 단위 시험을 통과했다. Sandbox 장면 PO(PY17d)는 WARP에서 통과했고 실제 GPU에서는 아직 돌리지 않았다.

## 12.1 값과 찾는 규칙

| 자리 | 필드 | 뜻 |
|---|---|---|
| `Material` | `SoftObjectRef<MaterialBase> virtualizedGeometryOverride` | null이면 대체가 없다 |
| `MaterialInstance` | `bool overrideVirtualizedGeometry`, `SoftObjectRef<MaterialBase> virtualizedGeometryOverride` | 앞이 참이면 자기 값(null이면 대체 없음 — 부모의 대체도 끊는다), 거짓이면 부모의 값 |

찾는 함수는 `ResolveMaterialPolyteOverride(registry, access, material)`이다. 규칙과 오류는 `ResolveMaterialSubsurfaceProfileOverride`와 같고, 루트 머티리얼에도 값이 있는 것만 다르다(UE `UMaterialInstance::GetNaniteOverride`, `MaterialInstance.cpp:2196`).

- 대체는 **한 번만** 따라간다. 대체 머티리얼에 다시 대체가 있어도 보지 않는다(UE `FStaticMeshComponentHelper::GetMaterial`). 그래서 서로를 가리켜도 돌지 않는다. 자기 자신을 가리키면 대체가 없는 것과 같다.
- 런타임 머티리얼은 부모 에셋의 대체를 쓴다. 파라미터 값은 대체 머티리얼에 옮기지 않는다(UE와 같다).

**참조는 Soft다.** 전의 형식 `MaterialAssetReference`는 id 값일 뿐이라 의존으로 남지 않는다. 값을 넣어도 대체 머티리얼이 쿠킹되지 않는다. UE는 hard 참조이지만 Polyte를 지원하지 않는 플랫폼에는 저장하지 않는다. Rocks는 Soft로 두고 필요한 물체가 있을 때만 올린다. 그래서 Polyte를 쓰지 않는 기기는 대체 머티리얼과 그 텍스처를 메모리에 올리지 않는다.

**쿠킹.** 쿠킹은 Soft 참조를 기본으로 따라가지 않는다(`CookSettings::cookSoftReferences`의 기본은 거짓). 그래서 머티리얼과 인스턴스의 쿠킹 처리기가 `ClassifyCookDependency`로 답한다. 대상 프로필이 Polyte를 켰으면 `Follow`, 껐으면 `Default`다. 두 타입의 Soft 참조는 대체 머티리얼뿐이라 간선의 종류만 보면 된다. 두 타입에 다른 Soft 참조를 더할 때는 이 답을 다시 정한다. Polyte를 끈 대상의 패키지에는 대체 머티리얼이 들어가지 않는다. UE도 Nanite를 지원하지 않는 플랫폼에는 저장하지 않는다.

저장소에 이 값을 가진 에셋은 없다. 형식을 바꾸는 변환은 두지 않는다.

## 12.2 무엇으로 그리는가

| 그리는 길 | 머티리얼 |
|---|---|
| Polyte로 그리는 모든 pass(깊이, 속도, base, 그림자, custom depth, 선택) | 대체 머티리얼. 없는 섹션은 원래 머티리얼 |
| Radia 카드, voxel화 | 대체를 쓰는 물체(아래)면 대체 머티리얼. Polyte로 찍든 대체 메시로 찍든 같다 |
| 대체 메시(Forward+, Wireframe, Polyte를 끈 view) | 원래 머티리얼 |
| 광선 추적 | 원래 머티리얼. 대체 메시로 만들기 때문이다(UE의 Nanite 프록시도 대체 LOD에는 원래 머티리얼을 쓴다 — `NaniteResources.cpp:1533`) |

- **섹션 하나만 대체가 있을 때.** 대체가 없는 섹션은 원래 머티리얼을 쓴다.
- **판정(1.3절 5).** 섹션마다 실제로 쓸 머티리얼로 본다. 원래 머티리얼이 반투명이어도 대체가 Opaque이면 Polyte로 그린다. 반대로 대체가 반투명이면 인스턴스 전체를 대체 메시와 원래 머티리얼로 그린다. Masked 허용, 변위, 화소 애니메이션도 같은 머티리얼로 본다.
- **준비되지 않은 대체.** 로드나 셰이더를 기다리는 동안 Polyte 판정은 거짓이다. 그동안 대체 메시를 원래 머티리얼로 그린다. 엔진 기본 머티리얼로 바꾸지 않는다. 사라지는 프레임도 없다.
- **쓸 수 없는 대체.** 로드하지 못했으면 대체가 없는 것으로 보고 Warning을 한 번 낸다. 셰이더를 만들지 못했으면 대체 메시로 그리고 Warning을 한 번 낸다. UE는 기본 머티리얼로 그린다. Rocks는 멀쩡한 원래 머티리얼이 있으므로 그것을 쓴다.
- **그림자.** Polyte로 그리는 그림자는 대체 머티리얼의 마스크를, 대체 메시로 그리는 그림자는 원래 머티리얼의 마스크를 쓴다. 두 마스크가 다르면 그림자 모양도 다르다. 그 프레임에 Deferred view가 하나라도 있으면 그림자는 Polyte로 그린다(`AnyViewDrawsPolyte`). 그래서 Deferred view와 Forward+ view를 함께 그리는 프레임에는 Forward+ view의 물체가 대체 머티리얼 모양의 그림자를 받는다. 그림자를 view마다 따로 그리지 않는 한 피할 수 없고, UE에는 두 경로를 함께 그리는 일이 없다.
- **대체를 쓰는 물체.** 거리장, Radia 카드, voxel은 view마다 있지 않고 장면에 하나다. 그래서 view를 보지 않는 판정 `UsesPolyteOverride(row)`로 정한다. 다음이 모두 맞으면 참이다. (1) 대체 목록이 적용된다(12.3절). (2) 그 목록으로 본 판정이 Polyte로 그릴 수 있음이다. (3) 모든 섹션의 머티리얼에 Polyte 셰이더가 있다. (4) Masked이면 `render.polyte.allow_masked`가 켜졌거나 인스턴스가 강제한다. 참이면 거리장에 넣는지(`HasDistanceFieldMaterials`)와 카드·voxel의 머티리얼을 대체 목록으로 정한다. 메시 페이지가 아직 올라오지 않았거나 이번 프레임에 Deferred view가 없어도 값이 같다. Deferred view와 Forward+ view를 프레임마다 번갈아 그려도 한 물체의 카드에 두 머티리얼이 섞이지 않는다. 대신 Forward+ view만 그리는 장면에서도 간접광은 대체 머티리얼의 색이다.
- **bounds.** `UsesPolyteOverride(row)`이면 WPO 한도와 변위 길이는 두 목록 가운데 큰 값이다. 어느 쪽으로 그릴지는 view마다 정하기 때문이다. WPO 한도 0은 제한 없음이므로 가장 큰 값이다. 쓰지 못하는 대체는 어느 view도 그리지 않으므로 세지 않는다.
- **끄기.** `render.polyte.material_overrides`(기본 1, UE `r.Nanite.MaterialOverrides`)를 끄면 모두 원래 머티리얼로 판정하고 그린다. `render.polyte.enabled`를 끄거나 기기가 Polyte를 그리지 못해도 같다.

## 12.3 렌더러로 보내는 길

`polyteSectionMaterials`는 섹션 순서의 `RenderMaterialId` 목록이다. **비면 대체가 없다**(전과 같다). 비지 않으면 섹션 수와 같고, null인 칸은 원래 머티리얼을 쓴다. 수가 다르거나 살아 있지 않은 id면 그 명령은 `sectionMaterials`와 같은 규칙으로 거부된다.

| 들어오는 길 | 대체 목록 | 이유 |
|---|---|---|
| `RenderInstanceDesc` | 받는다 | |
| `RenderInstanceMeshUpdate` | 받는다 | 새 메시의 섹션에 맞춰 통째로 바꾼다 |
| `RenderInstanceMeshPrepare` | 받지 않는다 | 광선 장면의 BLAS와 불투명도 테이블을 미리 만드는 요청이고, 광선은 원래 머티리얼을 쓴다. 대체 머티리얼은 게임이 준비될 때까지 기다린다(12.4절 3). 파이프라인을 미리 만드는 일은 PipelinePrewarm의 몫이다 |
| `RenderMaterialAssignment` | `polyteMaterial` 칸 하나 | 섹션의 머티리얼을 바꾸면 그 섹션의 대체도 함께 바뀐다. null이면 대체가 없다 |
| `RenderInstanceIndirectMesh` | 받지 않는다 | 그리는 메시가 Polyte이면 간접 메시를 쓰지 않는다. 쓰는 때는 대체 메시로 그리는 물체다 |
| 가상 텍스처 LOD(`RenderVirtualTextureLods`) | 받지 않는다 | 가상 텍스처에는 보통 메시로 그린다 |
| 지형의 Polyte 메시(`RenderInstancePolyteOnly`) | 받지 않는다. 주면 명령을 거부한다 | 지형 행의 머티리얼과 견주어 고른다(지형 16.6절). 대체를 넣으려면 두 쪽을 함께 바꿔야 한다. 12.6절에 남긴다 |

`RenderScene`의 한 행은 대체 목록과 Polyte용 그리기 항목을 따로 가진다. 모든 칸이 null인 목록은 빈 목록과 같다.

**목록이 적용되는 때.** 목록이 있고, 그리는 메시에 Polyte가 있고, 인스턴스가 Polyte를 끄지 않았고(`RenderInstanceNoPolyte`), 장면의 대체 설정이 켜져 있을 때다. 스킨 메시는 `render.polyte.skinned`도 켜져 있어야 한다. 적용되지 않는 목록은 사용자 수만 세고, 나머지는 목록이 없는 것과 같다.

1. `PolyteDrawItems(row)`는 대체 목록이 적용되면 그 목록으로 만든 깊이 항목과 `BasePass` 항목이고, 아니면 `DrawItems(row)`다. `PolyteSectionTable`은 이 함수만 읽는다. Polyte의 다른 pass는 모두 그 표의 상태와 bin을 읽으므로 따로 고치지 않는다.
2. `PolyteMaterialsOf(row)`는 12.2절의 판정이다. 대체가 있는 섹션은 머티리얼의 판정이 Draw가 아니거나 보통 메시 셰이더가 없으면 `Unsupported`다. 보통 메시 셰이더까지 보는 까닭은 Polyte로 찍지 않는 프레임에 카드와 voxel을 대체 메시와 대체 머티리얼로 찍기 때문이다. Polyte 셰이더가 없으면 전과 같이 `PolyteSectionTable`이 대체 메시로 보내고 알린다.
3. 머티리얼 사용자 수는 두 목록을 모두 센다. 목록을 바꿀 때는 새 것을 센 뒤에 옛 것을 놓는다.
4. 머티리얼이 바뀐 행을 찾을 때(`ApplyMaterialChanges`) 적용되는 대체 목록도 본다. 대체 머티리얼의 셰이더가 늦게 준비되는 일도 이 길로 온다.
5. 보통 메시의 항목과 `SectionStates`는 원래 목록으로만 만든다. `WaitingSections`와 `MissingDefaultSections`는 대체를 세지 않는다. 원래 머티리얼로 그릴 수 있기 때문이다.
6. `IndirectDrawItems(row)`(카드와 voxel화)는 `UsesPolyteOverride(row)`이면 `PolyteDrawItems(row)`다. 간접 메시를 쓰는 행은 전과 같다.

### 12.3.1 Polyte로 그린 행을 다른 pass에서 빼기

지금 렌더러는 Polyte 행에 반투명 항목이 없다고 본다. 원래 머티리얼이 반투명이고 대체가 Opaque이면 그렇지 않다. 그대로 두면 Polyte로 불투명하게 그린 위에 반투명을 또 그린다. 규칙은 하나다.

**어떤 view가 Polyte로 그리는 행은 그 view의 모든 머티리얼 pass에서 빠진다.** 그 view의 대체 메시 목록은 `RenderViewResult::MeshRows()`다. Polyte로 그리지 않는 view에서는 `VisibleDrawRows()`와 같다.

| 읽는 곳 | 지금 | 고친 뒤 |
|---|---|---|
| `PositionDepth`, `MaterialDepth`, `BasePass`, `Sky`, velocity 셋 | `MeshRows` | 그대로 |
| `Translucent`, `Distortion`, `TranslucentVelocity`, `RadiaFrontLayer`, `SingleLayerWater` | `VisibleDrawRows` | `MeshRows` |
| `VolumetricFogVoxelize` | `VisibleDrawRows` | `MeshRows`. 원래 머티리얼이 Volume 영역이어도 대체로 그리면 안개에 넣지 않는다 |
| `Wireframe`, 라이트맵 밀도 보기 | `VisibleDrawRows` | 그대로. 이 view는 Polyte로 그리지 않는다 |
| custom depth, hit proxy(반투명 포함), 선택 | `SplitListRows` | 그대로. Polyte로 그리는 행을 이미 뺀다 |
| 물체별 반투명 그림자(`HasTranslucentDraw`) | view의 `visibleRows` | view의 `MeshRows`. Forward+ view에만 반투명으로 보이는 물체는 그 view 때문에 그림자 하나를 갖는다 |
| 구운 그림자 mask를 화소마다 읽는지(`ReadsMaskEverywhere`) | `DrawItems` | view가 Polyte로 그리는 행이면 `PolyteDrawItems`. 답이 view마다 다를 수 있다. 한 view라도 거짓이면 그 물체를 받는 물체로 넣는다 |
| 폴리곤 묶음을 만드는 곳(`InstanceBatches`) | `DrawItems` | 그대로. 부르는 쪽이 준 행만 본다 |
| 광선 장면(`RaySceneInstances`, `RendererGpuRayDeform`), 가상 텍스처 | `SectionMaterials`, `SectionStates` | 그대로. 원래 머티리얼이다 |

경로 추적 view와 하늘만 그리는 view는 Polyte 행을 나누지 않으므로 원래 머티리얼로 그린다.

### 12.3.2 행마다 하나인 값

| 값 | 두 목록에서 고르는 법 | 이유 |
|---|---|---|
| WPO 한도, 변위 길이 | `UsesPolyteOverride`이면 큰 쪽, 아니면 원래 | 어느 쪽으로 그릴지 view마다 다르다 |
| WPO 켜짐(`WorldOffsetActive`), 화소 애니메이션 | `UsesPolyteOverride`이면 한쪽이라도 켜질 때 켜짐, 아니면 원래 | 속도를 쓰고 그림자 캐시에서 움직이는 물체로 나눈다. 필요 없는 쪽이 켜지면 0인 속도를 쓸 뿐이다 |
| 광선 장면이 보는 WPO 켜짐 | 원래 목록만 | 광선은 원래 머티리얼을 쓴다. 대체의 WPO 때문에 물체가 광선 장면에서 빠지면 안 된다. 따로 가진다(`RayWorldOffsetActive`) |
| 거리장 포함 | `UsesPolyteOverride`이면 대체, 아니면 원래 | 12.2절 |
| Polyte 판정(`PolyteMaterialsOf`) | 대체 목록이 적용되면 대체, 아니면 원래 | 12.2절 |

### 12.3.3 값이 바뀔 때

- **비교.** `RebuildDrawItems`는 WPO 한도, 변위 길이, WPO 켜짐, 거리장 포함, Polyte 판정과 `UsesPolyteOverride`를 견준다. 화소 애니메이션과 광선 장면의 WPO 켜짐은 프레임마다 읽으므로 견주지 않는다. 하나라도 바뀌면 전과 같이 bounds를 다시 계산하고 `MarkShapeDirty`로 GPU Scene 항목을 다시 올린다. 거리장 장면은 바뀐 행 목록을 보므로 넣고 빼는 일도 여기서 따라온다.
- **찍어 둔 표면.** 대체 목록을 다시 만들면 `IndirectStamp`가 오른다. 카드와 voxel은 이 번호로 다시 찍는다.
- **그림자 캐시.** `MaterialRevision`은 대체 목록의 머티리얼이 바뀌어도 오른다.
- **설정.** `Renderer`는 장면을 적용할 때 `SetViewDistanceScale` 옆에서 `RenderScene::SetPolyteOverrideRules`를 부른다. 값은 셋이다. 대체를 쓰는가(Polyte를 그릴 수 있고 `render.polyte.enabled`와 `render.polyte.material_overrides`가 켜졌다), Masked를 Polyte로 그리는가, 스킨 메시를 Polyte로 그리는가다. 뒤의 둘을 빼면 Polyte로 그리지 않는 물체의 카드가 대체 머티리얼로 남는다. 값이 바뀐 장면은 이어지는 `ApplyMaterialChanges`에서 **대체 목록이 있는 행만** 구조가 바뀐 것으로 보고 다시 만든다. 다른 장면은 자기 차례에 바뀐다.

## 12.4 게임 쪽(WorldIntegration)

1. `MaterialRenderInfo::polyteOverride`는 12.1절로 찾은 에셋 id다. 머티리얼이 준비되면 채운다. 자기 자신을 가리키면 null이다. 런타임 머티리얼은 부모의 값을 물려받고, 부모의 새 판이 값을 바꾸면 그것을 받은 프레임에 다시 고른다.
2. 물체를 준비할 때 원래 머티리얼이 모두 준비된 뒤에 대체를 잡는다. 다음이 모두 맞을 때만이다. 메시가 에셋이고 Polyte 데이터가 있다. 컴포넌트가 Polyte를 끄지 않았고 Polyte로만 그리는 지형 메시도 아니다. 렌더러가 대체를 쓸 수 있다고 답했다(아래 8). 스킨 메시는 렌더러가 스킨 메시를 Polyte로 그릴 때만이다.
3. **대체를 기다리느라 물체를 늦추지 않는다.** 처음 그리는 물체는 원래 머티리얼만으로 추가하고, 대체가 준비되면 그 섹션의 `RenderMaterialAssignment`를 보낸다. 준비에는 셰이더도 든다. 셰이더 없는 대체를 보내면 렌더러는 컴파일하는 동안 대체 메시로 바꿔 그린다. 그리고 있는 물체의 대체가 다른 것으로 바뀌면, 새 것이 준비될 때까지 앞의 대체를 쓴다. 옛 모습을 대신하는 물체는 지금 규칙대로 대체의 셰이더와 텍스처까지 기다린다. 다만 교체를 보내기 직전에 대체가 바뀌면 앞의 대체로 교체하고, 새 것은 배정으로 보낸다.
4. **놓는 차례.** 대체가 다른 것으로 바뀌면 새 배정이 받아들여진 뒤에 옛 대체를 놓는다. 먼저 놓으면 렌더러의 행이 없는 머티리얼을 가리킨다.
5. 텍스처 스트리밍은 대체 머티리얼의 텍스처도 이 물체가 쓰는 것으로 센다. UV 밀도는 같은 섹션의 것이다. 원래 머티리얼의 텍스처도 계속 센다. 둘 가운데 무엇으로 그리는지가 view마다 다르기 때문이다. bounds의 여유도 큰 쪽이다.
6. 스킨 메시의 Polyte 판정(8.1.1절)과 LOD 미리 올리기도 대체 머티리얼로 본다. 막은 것(`SkinnedPolyteBlocker`)은 컴포넌트가 쓰는 원래 머티리얼과 그 대체를 함께 잡는다. 원래 머티리얼을 놓으면 대체가 무엇인지 알 수 없기 때문이다. 로드하지 못한 대체도 잡는다. 놓으면 로드하지 못했다는 것을 잊고, 막은 것을 풀어 LOD 0을 다시 올리고 또 막는 일을 되풀이한다. 아직 준비되지 않은 대체는 막지 않는 것으로 보고, LOD 0을 미리 올릴 때 함께 기다린다.
7. 편집기에서 머티리얼을 저장해 대체가 바뀌거나 실패했던 대체가 살아나면, 그 머티리얼을 쓰는 물체의 대체를 다시 고른다. 인스턴스를 새로 만들지 않고 배정만 보낸다.
8. `RenderPolyteUse::usesOverrides`는 렌더러가 대체를 쓰는가다(장치, `render.polyte.enabled`, `render.polyte.material_overrides`). 답이 아직 없으면 쓴다고 본다. 답이 거짓으로 바뀌면 대체를 놓고, 참으로 바뀌면 다시 잡는다.
9. 실행 중 만든 메시는 Polyte가 없으므로 대체를 찾지 않는다.
10. 로드하지 못한 대체는 없는 것으로 본다. Warning은 머티리얼 캐시가 로드에 실패할 때 낸다. 물체가 잡고 있는 동안에는 다시 저장할 때만 다시 로드한다.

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
| WorldIntegration | 대체가 늦게 준비되면 추가 뒤에 배정 하나만 간다. 옛 모습을 대신하면 대체까지 기다린다. 대체를 바꾸면 새 배정이 받아들여진 뒤에 옛 것을 놓는다. 거부된 packet은 다시 보낸다. 실패한 대체, 자기 자신, Polyte가 없는 메시, Polyte를 끈 컴포넌트, 렌더러의 답이 거짓일 때. 실패한 대체가 살아난다. 텍스처 쓰임에 두 머티리얼이 모두 있다. 스킨 메시의 LOD 0을 대체로 판정하고 미리 올린다. 런타임 머티리얼이 부모의 대체를 물려받는다 |
| MaterialCook | 값이 있어도 쿠킹되고 경고가 없다. 대체 머티리얼이 Soft 의존에 있다. 대상 프로필이 Polyte를 켰을 때만 따라간다 |
| UnrealExchange | 머티리얼과 인스턴스의 값, 켜고 끈 인스턴스 |
| RenderScene | 빈 목록은 전과 같다. 반투명과 Opaque를 바꿔 넣은 판정 네 가지. 준비 전과 후. 섹션 하나만 대체. bounds는 큰 쪽. 두 목록의 사용자 수(같은 머티리얼이 양쪽에 있을 때 포함). 메시 교체. 섹션 배정. 거부되는 목록(수, 죽은 id, 입자, 지형). Masked와 스킨 설정, `RenderInstanceNoPolyte`를 켜고 끄기. 설정을 끄고 켜면 대체 목록이 있는 행만 다시 만들고, 다른 행은 그대로다. 대체가 늦게 준비되면 판정, bounds, 거리장 포함, GPU Scene 항목이 함께 바뀌고 카드 번호가 오른다. 대체만 WPO가 켜져 있어도 광선 장면의 값은 꺼짐이다 |
| Renderer | 반투명 원본과 Opaque 대체인 물체가 Deferred view의 `Translucent`, `Distortion`, `TranslucentVelocity`, 앞층 반사 묶음과 반투명 그림자에 없고, Forward+ view에는 있다. 물과 Volume 영역 원본도 같다. 두 view를 함께, 번갈아 그린다 |
| 거리장·카드 | 대체가 준비되기 전과 후, 설정을 끈 뒤의 포함 여부. Deferred view가 없는 프레임에도 카드 항목이 대체 머티리얼이다. 두 view를 번갈아 그려도 다시 찍지 않는다 |
| PolyteSectionTable | bin과 양면, 변위, 머티리얼 래스터 비트가 대체 머티리얼의 것이다 |
| Sandbox 장면 PO(`MaterialScenePolyteOverride`) | 장면 PY의 두 구와 벽을 Deferred view와 Forward+ view로 그린다. 왼쪽 구는 반투명을 불투명으로, 오른쪽 구의 위 반구는 Masked를 불투명으로 대신하고 아래 반구에는 대체가 없다. 같은 장면을 원래 머티리얼만, 대체 머티리얼만, 둘 다 주고 그려 그림끼리 견준다. 둘 다 준 그림은 Deferred에서 대체만 준 것과, Forward+에서 원래 것만 준 것과 같다. 설정을 끄면 둘 다 원래 것과 같다. 원래와 대체의 그림이 다른 것도 확인한다. 두 view를 함께 그리는 프레임에는 그림자가 하나라(12.2절) 그림자는 경로마다 따로 그려 본다 |
