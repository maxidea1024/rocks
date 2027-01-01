# 1. 범위와 UE 대조

## 1.1 하는 일

1. 스트리밍을 켠 레벨에서, 셀마다 그 셀의 정적인 물체를 대신할 메시를 미리 만든다(굽기).
2. 만든 것을 더 크고 더 멀리 읽는 격자에 담아 쿠킹한다.
3. 게임에서 셀이 내려가 있는 동안 그 셀의 대신을 그린다. 바꾸는 순간에 빈 곳이 보이지 않게 한다.
4. 여러 단계를 만든다. 첫 단계의 결과를 소스로 삼아 더 먼 단계를 굽는다.

## 1.2 용어

| 용어 | 뜻 |
|---|---|
| 소스 셀 | 대신할 대상인 셀이다. 첫 단계는 보통 셀, 다음 단계는 앞 단계의 HLOD 셀이다 |
| 보통 셀, 보통 격자 | HLOD가 아닌 스트리밍 셀과 격자다 |
| 소스 상자 | HLOD Actor 하나의 소스 Actor들의 bounds를 합한 상자다. 격자의 칸 상자가 아니다(2D 격자의 칸은 Z가 끝이 없다) |
| HLOD Actor | 소스 셀 하나와 HLOD 층 하나의 대신이다(`HlodActor`) |
| HLOD 층 | 어떻게 만들지를 담은 에셋이다(`HlodLayerAsset`). 월드 층(`WorldLayerAsset`)과는 다르다 |
| HLOD 격자 | HLOD Actor를 담는 스트리밍 격자다. 보통 격자마다, 단계마다 따로 있다 |
| 단계 | HLOD의 단계다. 0부터 센다. 단계 n의 소스는 단계 n − 1의 결과다 |
| 칸 높이 | 스트리밍 격자 하나 안의 계층이다(`hierarchyLevel`). 단계와 다른 것이다. 큰 물체는 높은 칸에 든다 |
| 굽기 | 소스를 읽어 HLOD Actor와 그 에셋을 만드는 일이다. 쿠킹과 따로 한다 |
| 가시 거리 | 단계의 대신이 보이기 시작하는 가장 가까운 거리(cm)다. 소스 격자의 로드 범위와 같다 |

## 1.3 UE 이름 대응

| UE 5.8 | Rocks |
|---|---|
| `AWorldPartitionHLOD` | `HlodActor` |
| `UHLODLayer` | `HlodLayerAsset` |
| `UHLODBuilder`, `UHLODBuilderSettings` | `HlodBuilder`, 층 에셋의 설정 struct |
| `EHLODLayerType::Instancing` | `HlodLayerKind::Instances` |
| `EHLODLayerType::MeshMerge` | `HlodLayerKind::Merge` |
| `EHLODLayerType::MeshSimplify` | `HlodLayerKind::Simplify` |
| `EHLODLayerType::MeshApproximate` | `HlodLayerKind::Wrap` |
| `EHLODLayerType::Custom` | `HlodLayerKind::Custom` |
| `EHLODLayerType::CustomHLODActor` | 없음(1.5절) |
| `FRuntimePartitionHLODSetup` | `HlodGridSettings` |
| `UWorldPartition::DefaultHLODLayer` | `WorldStreamingSettings::defaultHlodLayer` |
| `AActor::HLODLayer`, `bEnableAutoLODGeneration` | `Actor`의 `hlodLayer`, `includeInHlod` |
| `UPrimitiveComponent::bEnableAutoLODGeneration`, `HLODBatchingPolicy` | `PrimitiveComponent`의 `includeInHlod`, `hlodBatching` |
| `UHLODInstancedStaticMeshComponent` | `HlodInstancedStaticMeshComponent` |
| `UHLODInstancedSkinnedMeshComponent` | `HlodInstancedSkinnedMeshComponent`(7.2절 — 뒤 단계) |
| `UWorldPartitionHLODRuntimeSubsystem` | `HlodSubsystem` |
| `UWorldPartitionHLODsBuilder`(`WorldPartitionBuilderCommandlet`이 돌린다) | `bake-hlod` 명령 |
| `ULandscapeMeshProxyComponent` | `TerrainMeshProxyComponent`(TN14) |
| `wp.Runtime.HLOD` 콘솔 명령 | CVar `hlod.enabled` |
| `wp.Runtime.HLOD.Warmup*` | `hlod.transition.*` |

## 1.4 지금 있는 것과 없는 것

있어서 그대로 쓰는 것:

| 있는 것 | 쓰는 곳 |
|---|---|
| 월드 스트리밍의 셀 나누기(`BuildStreamingPartition`)와 셀 표, 런타임 판정·준비·편입 | 쿠킹(5장), 런타임(6장) |
| `ListLevelStreamingOwners` — 편집 World의 Actor가 쿠킹하면 들어갈 셀 번호 | 굽기의 소스 모으기(3.2절) |
| `LevelMeshBatching`의 `GroupMeshes` — 그리는 설정이 같은 메시 묶기 | 인스턴스 빌더(4.2절) |
| `MeshReduction`의 `SimplifyMesh`(meshoptimizer) | 줄이기·감싸기 빌더 |
| Ignis의 CPU 머티리얼 평가기(`BakeMaterialEvaluator`) | 머티리얼 굽기(4.6절) |
| 텍스처 원본 에셋 쓰기 | 결과 저장(3.6절) |
| Ignis의 게시 규칙(새 이름으로 쓰고 자료 파일 하나로 확정, 원본 없는 소유 기록) | 결과 저장(3.6절) |
| `RenderSceneSubsystem::PrimitiveReadiness` | 전환(6.3절)의 바탕 |
| `TextureGroup::HierarchicalLOD`(텍스처 스트리밍이 예산에서 깎지 않음) | 결과 텍스처 |
| `Material.ProxyBakePassSwitch` 노드 | 굽기용 입력을 따로 주는 머티리얼 |
| 텍스처 mip의 alpha 차지 비율 보존(`doScaleMipsForAlphaCoverage`) | masked 결과 텍스처(4.6.2절) |

있지만 그 모듈의 Private에 있어 공개 헤더로 내놓아야 하는 것(8.4절 R4·R8): `GroupMeshes`(`LevelMeshBatching`), `StaticMeshDraft`·`WriteStaticMeshDraft`(`EditorProceduralMesh`), `LayoutLightmapUvs`(`MeshTools`), 레벨 굽기 잠금(`Ignis`).

없어서 이 일에서 만드는 것:

| 없는 것 | 만드는 단계 |
|---|---|
| 평가기를 다른 모듈이 쓸 수 있는 자리와 metallic·roughness·specular·AO 채널 | HL5(Ignis와 나눔) |
| 새 UV를 펴는 도구(지금 `LayoutLightmapUvs`는 있는 chart를 배치만 한다) | HL5 |
| 삼각형 모음을 닫힌 껍데기로 감싸는 도구(voxel 재메시) | HL6 |
| 셀을 내리기 전에 물어보는 자리 | HL3 |
| 장면에 있지만 그리지 않는 렌더 대기 상태, 지형까지 답하는 준비 질의 | HL3(Rendering과 나눔) |

## 1.5 빼는 것

| 항목 | 까닭 |
|---|---|
| 스트리밍하지 않는 레벨의 HLOD(UE `ALODActor`, `FHierarchicalSimplification`, `HierarchicalLODSetup`) | UE에서도 파티션 월드가 대신하는 옛 기능이다. 모든 셀이 늘 올라와 있는 레벨은 인스턴스 LOD와 Polyte가 먼 거리를 맡는다 |
| `CustomHLODActor`(사람이 놓은 Actor를 HLOD로 쓰기), 독립 HLOD(`AWorldPartitionStandaloneHLOD`) | 요구가 없다. 필요해지면 사람이 놓은 Actor를 소스 셀과 잇는 편집 도구가 같은 런타임을 쓴다 |
| 파괴를 반영하는 HLOD(`HLODModifierMeshDestruction`) | 파괴 시스템이 없다. 게임 중에 바뀐 셀은 내려가면 처음 모습의 대신이 보인다(UE 기본과 같다). 셀을 다시 올리면 처음 상태로 돌아가는 지금 규칙과도 맞는다. 부순 것을 기억하는 게임은 그 물체의 `includeInHlod`를 끈다 |
| 소스 셀에 이어지는 다른 층(`LinkedLayer`) | UE에서 층의 종류가 `CustomHLODActor`일 때만 쓰는 칸이고, 그 종류를 빼기 때문이다 |
| 여러 기계로 나눠 굽기(`DistributedBuild`, `BuildManifest`) | 중앙 빌드 기계가 없다. `--cell`로 나눠 구울 수 있다(3.7절) |
| HLOD의 광선 추적 먼 장면(`bForceRayTracingFarField`) | Rocks의 광선 장면에는 먼 장면 층이 아직 없다([광선 장면](../RayScene/01-BasisDecisions.ko.md) 1장). 7.7절에 이을 자리를 적는다 |
| 텍스처 스트리밍 빌드 자료(`TextureStreamingBuildDataComponent`) | Actor마다의 스트리밍 텍스처 목록(에디터 전용)이고 HLOD 생성과 무관하다. 카탈로그 CR36에서 떼어 텍스처 스트리밍 쪽 항목으로 옮긴다(8.4절) |

## 1.6 모듈

| 모듈 | 자리 | 내용 |
|---|---|---|
| `Hlod` | `Engine/Source/Runtime/Hlod` | `HlodLayerAsset`, `HlodActor`, `HlodInstancedStaticMeshComponent`, `HlodSubsystem` |
| `LevelAssets`(기존) | `Engine/Source/Runtime/LevelAssets` | `LevelHlodData`, `StreamingCellRecord::hlodSources`, `LevelAsset`의 새 칸. 쿠킹이 `Hlod`를 몰라도 되게 여기 둔다 |
| `LevelAssetsEditor`(기존) | `Engine/Source/Developer` | HLOD 셀 나누기(5장), Tryout |
| `WorldStreaming`(기존) | `Engine/Source/Runtime/WorldStreaming` | 셀 내리기 미루기(6.4절), HLOD 격자 |
| `HlodBuildInterface` | `Engine/Source/Developer` | 빌더와 소스 변환의 계약 타입과 등록 표(4.1절). 모듈이 표를 호스트 서비스로 내놓는다(`MeshTools`의 읽기 목록과 같다) |
| `HlodBuild` | `Engine/Plugins/Editor/HlodBuilder/Source/HlodBuild` | 소스 모으기, 빌더, key, 게시, `bake-hlod` 명령 |
| `HlodEditor` | `Engine/Plugins/Editor/HlodBuilder/Source/HlodEditor` | `bake-hlod` 명령의 등록과 띄우기, Build 메뉴, 보기, 층 에셋 화면 |
| `MaterialEvaluation` | `Engine/Source/Developer` | Ignis에서 떼어 낸 CPU 머티리얼 평가기(8.4절 요청 R1) |
| `MeshTools`(기존) | `Engine/Source/Developer` | UV 펴기, 껍데기 감싸기 |

- 굽는 도구는 플러그인이다. UE도 `WorldPartitionHLODUtilities`라는 에디터 플러그인이다. 플러그인을 꺼도 이미 구운 레벨은 쿠킹되고 돈다. 결과는 보통 메시·텍스처·Actor이고, 쿠킹이 쓰는 것은 모두 엔진 모듈에 있다.
- `Hlod`는 게임·에디터·서버 타깃에 모두 든다. 전용 서버는 HLOD 셀을 읽지 않고 `HlodSubsystem`도 만들지 않는다(7.5절).
- `HlodBuild`는 지형이나 식생을 모른다. 그쪽 모듈이 자기 빌더, 소스 변환, 땅 높이 조회를 `HlodBuildInterface`의 표에 등록한다(4.1절). 엔진 모듈은 플러그인에 기댈 수 없으므로(BD39) 계약은 엔진에 둔다.
