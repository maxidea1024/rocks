# Ignis — 5. 라이트맵 UV·해상도(`LightmapUvLayout`)

[목차](README.ko.md)

## 5. 라이트맵 UV·해상도(`LightmapUvLayout`)

### 5.1 목적

라이트맵은 인스턴스마다 겹치지 않는 UV가 있어야 한다. 이 장은 메시 빌드가 라이트맵 UV를 만드는 방법, 인스턴스의 라이트맵 해상도를 정하는 방법, 굽기 전에 UV를 검사하는 방법을 정한다. UE와 같은 설정 이름과 기본값을 쓴다. 이 설정들은 지금 "보존"(값만 저장) 상태다(`MeshAnimationAssets/04-CommonSettings.ko.md`, `Runtime/Mesh/Public/Mesh/MeshBuildSettings.h`). Ignis가 이 설정의 소비자다.

### 5.2 설정(이미 있는 필드)

| 필드(Rocks) | UE | 기본 | 뜻 |
| --- | --- | --- | --- |
| `MeshBuildSettings.generateLightmapUVs` | `FMeshBuildSettings::bGenerateLightmapUVs` | true | 빌드가 라이트맵 UV를 만든다 |
| `MeshBuildSettings.minLightmapResolution` | `MinLightmapResolution` | 64 | 배치(packing) 기준 해상도 |
| `MeshBuildSettings.srcLightmapIndex` | `SrcLightmapIndex` | 0 | chart를 찾을 원본 UV 채널 |
| `MeshBuildSettings.dstLightmapIndex` | `DstLightmapIndex` | 1 | 결과를 쓸 UV 채널 |
| `StaticMesh.lightMapResolution` | `UStaticMesh::LightMapResolution` | 4(코드 기본 — 임포트도 4, 14.7.3절) | 인스턴스 라이트맵 한 변 |
| `StaticMesh.lightMapCoordinateIndex` | `LightMapCoordinateIndex` | 0(임포트가 dst로 맞춤) | 라이트맵이 읽는 UV 채널 |
| `StaticMeshComponent.overrideLightMapRes`·`overriddenLightMapRes` | `bOverrideLightMapRes`·`OverriddenLightMapRes` | false·64 | 인스턴스별 해상도 |

- 임포트는 `lightMapResolution`을 쓰지 않는다(UE Interchange와 같다 — 생성자 값 4. 64는 옛 FBX 경로 `ED/Fbx/FbxStaticMeshImport.cpp:1866`의 값). 메시 LOD 그룹이 생기면 그룹 기본 해상도를 쓰고 4의 배수로 올린다(UE `EN/Private/StaticMesh.cpp:3305–3306, 5639`). 임포트는 `lightMapCoordinateIndex`를 결과 채널(`dstLightmapIndex`)로 맞춘다(14.7.3절).
- 임포트·쿠킹·굽기 추출이 UE `EnforceLightmapRestrictions`(`EN/Private/StaticMesh.cpp:9731`)와 같이 `lightMapResolution` ≥ 4, `lightMapCoordinateIndex` < (LOD 전부의 UV 채널 수, 최대 4)로 맞춘다. `generateLightmapUVs`가 참이면 채널 수에 `dstLightmapIndex + 1`을 넣어 센다. 쿠킹·추출은 빌드한 LOD의 채널 수를 센다(UE render data 경로). 값을 바꾸면 경고 `LightmapSettingAdjusted`를 남긴다(조용한 변경 금지 — 14.7.3절).

### 5.3 UV 생성(`LightmapUvLayout`, MeshTools)

UE `FLayoutUV`(`MUC/Private/LayoutUV.cpp`, `MUC/Public/LayoutUV.h`)와 같은 알고리즘을 MeshTools에 자체 구현한다. 판은 UE `ELightmapUVVersion::Latest`(= `ScaleByEdgesLength`, 10)에 해당하는 규칙 하나만 둔다(Rocks는 옛 판 콘텐츠가 없다).

1. **chart 찾기.** `srcLightmapIndex` UV에서 삼각형을 이웃(같은 위치 꼭짓점 — MeshTools 안의 `FindOverlappingWedges`(`Engine/Source/Developer/MeshTools/Private/MeshBuildInternal.h:160–181`, 같은 모듈이라 private 그대로 쓴다) — 이면서 UV도 같은 변)으로 묶는다. UV 같음 임계값은 UE `UVLAYOUT_THRESH_UVS_ARE_SAME`과 같다. 평행 이동만 다른 변(대칭 UV)도 UE 규칙대로 잇는다.
2. **chart 크기.** chart마다 world 변 길이 합 / UV 변 길이 합으로 배율 하나를 정해 두 축에 같이 쓴다(UE `ScaleByEdgesLength`). 이 배율이 texel 밀도를 world 크기에 맞춘다.
3. **chart 잇기.** 축에 붙은 경계가 맞닿는 chart를 UE 규칙(경계·중심·길이 일치)대로 합친다. 합치면 seam이 줄어든다.
4. **배치.** 해상도 R = `minLightmapResolution` − 2(가장자리 1 texel 여백 — UE `ForceLightmapPadding`, `StaticMeshOperations.cpp:1992–1995`)에서 전체 배율을 찾는다. UE와 같이 채움률 0.5에 맞춘 배율(R × √(0.5 / chart UV 면적 합))에서 시작해 실패할 때마다 배율을 0.5배로 줄이고, 처음 성공한 배율과 바로 앞 실패 배율 사이를 이분 탐색 6단계로 좁힌다(`LayoutUV.cpp:734–866`). 배율마다 chart를 면적 큰 순으로 8방향 회전·뒤집기 중 최적 자리에 래스터 단위로 넣는다(`Allocator2D`의 segment 방식, UE `Segments2D`·`OptimalSurfaceArea`). 래스터는 chart 삼각형을 1/16 texel 고정 소수로 칠하고 1 texel 팽창한다(UE `LayoutUV.cpp:1389–1395` — chart 사이 최소 1 texel). 한 chart의 긴 변은 R − 1을 넘지 않는다.
5. **기록.** 배치 결과를 `dstLightmapIndex` 채널에 쓴다. 빌드는 `lightMapCoordinateIndex`를 바꾸지 않는다(UE와 같다 — 맞추는 것은 임포트, 5.2절).

- 결정성: 같은 입력이면 같은 UV다. UE는 큰 메시(chart 10만 개 이상·해상도 1000 이상)에서 배율 후보를 병렬로 시도하지만 고르는 규칙은 순서와 무관하다. Ignis도 병렬로 돌리되 결과는 UE와 같이 큰 배율부터 차례로 보아 처음 성공한 것을 고른다(실행 순서와 무관).
- 배치 실패(chart 수 > R², UV 면적 합 0)는 경고 `LightmapUvPackFailed`를 내고 빌드를 계속한다(UE `MeshDescriptionHelper.cpp:123`이 결과를 버리고 계속하는 것과 같다). 결과 채널은 쓰지 않는다. 채널을 새로 만든 메시는 모든 UV가 0이라 라이트맵이 비고, 굽기 검사기가 IGN002로 보고한다(14.7.4절).
- 생성 결과는 메시 빌드 결과의 일부라 메시 빌드 캐시 키에 위 설정이 들어간다. 원본 UV(`srcLightmapIndex`)를 그대로 쓰려면 `generateLightmapUVs`를 끄고 `lightMapCoordinateIndex`를 지정한다.
- UE와 같은 출력인지는 IG-U 비교(13.9절)에서 chart 수·배치 효율·겹침 0을 본다. byte 단위 같음은 요구하지 않는다(자체 구현).

### 5.4 인스턴스 해상도

```text
res = overrideLightMapRes ? overriddenLightMapRes : StaticMesh.lightMapResolution
```

- UE `UStaticMeshComponent::GetLightMapResolution`(`EN/Private/Components/StaticMeshComponent.cpp:2650–2676`)과 같다. 범위도 UE와 같이 ≤ 4096이다(UE `ClampMax = 4096`; 메시 값은 편집 증분 4). 범위 밖 값이 파일에 있으면 IGN004(Error)다. 인스턴스 크기(scale)는 해상도를 바꾸지 않는다(UE와 같다). 크기에 따라 밀도를 맞추려면 override를 쓴다.
- res가 0이거나(UE `UsesTextureLightmaps`는 res > 0) 메시에 라이트맵 UV 채널이 없으면 그 인스턴스는 라이트맵을 받지 않고 가림에만 쓴다(IGD13, 4.1절). 굽기 진단 IGN002(Warning, 인스턴스 경로)를 낸다.
- 할당 크기는 res × res이고 가장자리 1 texel은 여백이다(res − 2 > 0일 때만 — res 1·2는 여백 없이 전체가 안쪽, UE `LightMap.cpp:697–706`와 같다). res 1–3은 IGN015(Warning)다. 런타임 scale·bias는 여백을 뺀 안쪽 (res − 2)²에 맞춘다(UE `EN/Private/LightMap.cpp:693–709` `bPadMappings`). 여백 texel은 후처리 여백 채우기가 채운다(10.4절).
- LOD를 따로 굽는 메시(4.1절)는 LOD k(> 0)의 res = max(res / 2^k, 32)다(UE `StaticMeshLight.cpp:373–375`).
- UE `StaticLightingLevelScale`(CPU Lightmass의 표본 간격·반경 배율)은 두지 않는다. Ignis에는 그 값을 쓸 photon·irradiance cache가 없고 GPU Lightmass도 쓰지 않는다(15.2절).

### 5.5 texel 밀도 표시

- 에디터 "라이트맵 밀도" 보기(12.6절)는 UE `LightmapDensity` 보기와 같은 색 기준(이상 밀도 기준값 `idealLightmapDensity` 0.2, 최대 `maxLightmapDensity` 0.8 — UE `UWorldSettings`가 아니라 `URendererSettings`·`UEngine` 값)을 쓴다. 기준값은 렌더 설정(CVar 묶음)에 둔다.
- 밀도 = (res − 2)² / 인스턴스 표면 면적(world)이다. 렌더러 보기 모드 추가는 Renderer 문서 개정으로 요청한다(14장).

### 5.6 검사기

굽기 전(4장 BakeScene 만들기 — IG3)에 라이트맵 UV를 검사한다. 메시 에디터의 검사 표시는 Strata 몫이다. 검사 규칙은 UE `UStaticMesh::CheckLightMapUVs`(`EN/Private/StaticMesh.cpp:9826`)와 같고, Lightmass가 굽는 동안 하는 texel 겹침 판정(14.7.4절)을 더한다.

| 결과 | 조건 | 진단 |
| --- | --- | --- |
| 없음 | `lightMapCoordinateIndex` 채널이 없음 | IGN002 Warning(가림만) |
| 겹침 | 두 삼각형의 라이트맵 UV가 겹침(UE 점-삼각형 판정, 외적 곱 ≥ 0.001. 또는 두 번 덮인 texel이 1%를 넘음 — 14.7.4절) | IGN003 Warning, 겹친 삼각형 비율 |
| 범위 밖 | UV가 [0, 1] 밖 | IGN003 Warning |
| 삼각형 없음 | LOD 0에 삼각형 없음 | 건너뜀 |

- 겹침·범위 밖이어도 굽는다(UE와 같다). 결과가 틀린 texel은 7.7절 유효성 규칙과 "UV 겹침" 보기(12.6절)로 보인다. 검사 결과는 `LevelLightingData` 빌드 보고에 메시별로 남는다.
- 검사는 메시마다 한 번이다(같은 메시를 쓰는 인스턴스가 공유). 결과는 메시 빌드 결과 해시로 캐시한다.
