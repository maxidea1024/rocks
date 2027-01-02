# 7. 다른 기능과의 경계

## 7.1 지형(TN14)

지형은 등록한 자기 빌더(`TerrainHlod`, `TerrainEditor` 모듈)가 굽는다. 층이 무엇이든 지형 Component는 이 빌더로 간다(4.1절). UE `ULandscapeHLODBuilder`의 대응이다.

- 셀에 든 지형 region마다 메시 하나를 만든다. 높이 격자를 정한 LOD로 읽고, 구멍을 빼고, 가장자리에 치마(skirt)를 단다. LOD는 `Automatic`, `Specific`, `Lowest`다. `Automatic`은 가시 거리에서 본 component의 화면 크기로, 진짜 지형이 LOD를 고르는 값(`TerrainLodInput`과 component의 렌더 bounds)에서 고른다. 옆에 있는 진짜 지형과 같은 LOD를 고르도록 진짜 지형의 함수(`TerrainLodSettings::Compute`, `ComputeTerrainLodForView`, `TerrainDrawLod`)를 그대로 부른다. 화면은 UE `ComputeRequiredLandscapeLOD`의 것(1920×1080, 가로 90도)을 쓴다. 식은 UE의 그 함수를 따르지 않는다. 진짜 지형과 다른 LOD가 나올 수 있다. region 안의 component가 서로 다른 LOD를 얻으면 가장 자세한 것을 쓴다. 품질마다 다른 값을 쓰는 지형이면 그 기본값을 쓰고, LOD를 바꾸는 CVar는 보지 않는다(기본값인 `TerrainLodConsoleValues`를 준다). 굽는 기계의 설정에 결과가 달라지면 안 되기 때문이다. 층의 `pixelError`는 쓰지 않는다. 층이 무엇이든 이 빌더로 오기 때문이다.
- 머티리얼은 region의 격자 UV로 4.6절의 텍스처에 굽는다. layer 무게는 저장된 값을 쓴다. 큰 텍스처의 상한은 프로젝트 설정 `hlodMaxTextureSize`(지형 7장이 미뤄 둔 값, UE처럼 기본 1024)다. 평가기가 지형 머티리얼 노드를 읽어야 하며, Ignis의 지형 조합(IG3e2, IGD40)과 같은 코드를 쓴다.
- 지형의 `hlodMaterialOverride`가 있으면 굽지 않고 그것을 쓴다. 지형 공유 속성의 HLOD 묶음(UE `LandscapeProxy.h:958-975`: 텍스처 크기 방식과 크기, 머티리얼, 메시 LOD 방식과 LOD)은 TN14가 지형에 더한다.
- 결과 Component는 `TerrainMeshProxyComponent`다. 정적 메시 Component의 파생이고 지형 id, 대신하는 component 번호, LOD를 가진다. 이웃한 진짜 지형이 옆에 있을 때 지형의 가장자리 LOD를 이 메시의 LOD에 맞춰 틈을 줄인다(UE `ProxyComponentBases`·`ProxyLOD`로 section을 등록하는 것). 지형의 `enablePolyte`가 켜져 있으면 이 메시도 Polyte로 만든다. 대체 메시는 줄이지 않는다(`fallbackTarget`은 `PercentTriangles`, 값 1). 이미 LOD를 골라 줄인 메시이고, Forward+와 광선은 대체 메시로 그린다. 그때는 가장자리를 맞출 수 없으므로 늘 치마를 쓴다(UE와 같다).
- 지형에서 읽는 값은 모두 리플렉션 struct `TerrainHlodSource`에 담아 `HlodSource::custom`에 단다. 빌더는 이 struct와 공통 입력만 보므로, 읽는 값은 저절로 모두 key에 든다(4.1절): region의 병합 결과(높이, 법선, 구멍, layer 무게. 법선은 이웃 region의 높이에도 달려 있어 따로 든다), component의 변환과 `sectionBase`와 크기, LOD를 고르는 값(component의 `forcedLod`를 넣은 `TerrainLodInput`과, Z 넓힘까지 더한 렌더 bounds), `enablePolyte`와 켜져 있을 때의 Polyte 값들(LOD 번호, 위치 정밀도, 가장 긴 변, 치마), 공유 속성의 HLOD 묶음 전부(텍스처 크기 방식과 크기, 메시 LOD 방식과 LOD), `hlodMaterialOverride`의 에셋 id, 프로젝트 설정 `hlodMaxTextureSize`. 평가할 머티리얼(지형, 구멍, component가 덮어쓴 것)은 공통 입력의 "머티리얼을 구울 때" 행으로 들어 내용 해시가 적힌다. 끝나지 않은 병합은 모으기 전에 마친다(3.2절의 1). 그 뒤에도 쿠킹이 거절할 component(남은 병합, 빠진 패치, 낡은 brush 결과)가 있으면 그 셀이 실패한다. 판정과 까닭은 쿠킹의 것을 함께 쓴다(`TerrainComponentDataCooker.cpp`).
- 지형은 땅 높이 조회(`HlodGroundSource`, 4.1절)도 등록한다.
- 풀(grass)은 HLOD에 넣지 않는다. 풀은 카메라 가까이에만 심긴다.
- HL7 전까지 지형의 먼 모습은 HLOD에 없다. 굽기 보고의 `HlodSourceSkipped`에 지형이 수로 남는다.

단계 1 이상에서 지형의 결과는 보통 메시다. 다시 지형 빌더로 가지 않고 그 층의 빌더가 굽는다.

## 7.2 식생

[식생](../Foliage/README.ko.md)은 플러그인이고 이 문서는 그 종류를 모른다. 경계는 다음과 같다.

| 맡는 쪽 | 하는 일 |
|---|---|
| HLOD | 저장한 자료의 인스턴스를 소스로 바꾸는 변환(아래), 인스턴스 빌더 |
| 식생 | 식생 타입의 `includeInHlod`(식생 7.4절)와 `hlodLayer`(이 문서의 R5) 칸. HL2와 함께 더한다, 저장한 자료에서 인스턴스를 내는 소스(`SavedInstanceSource`), 스킨 식생의 소스 변환 등록 |

- **식생은 그리는 Component를 저장하지 않는다.** 칸 Actor의 `FoliageCellComponent`에 자료만 저장하고, 화면의 인스턴스 Component는 저장하지 않는 Actor에 있다. 그런 Actor는 셀의 표에 없어 소스가 되지 않으므로, 지금 코드로는 식생이 HLOD에서 빠진다. 처음 설계는 식생 Component가 저장되는 인스턴스 Component라고 잘못 보았다.
- 그래서 저장한 자료에서 인스턴스를 얻는 등록부(`LevelAssetsEditor`의 `SavedInstanceSourceRegistry`, Ignis 14.8.11절)를 쓴다. HLOD는 그 위의 변환 하나를 두고 식생을 모른 채로 남는다. 묶음마다 소스 하나다. 지금 계약은 Component 하나에 소스 하나이므로 여럿을 낼 수 있게 넓힌다.
- 묶음에서 더 받을 값: HLOD에 드는지, 묶음의 층(`HlodSource::layerOverride`), 게임에서 불러올 때 버리는 타입인지(가까이 가면 사라지는 대신이 남으므로 소스에서 뺀다), 화면과 같은 그리기 설정. 그림자를 드리우지 않거나 굽는 빛을 가리지 않는 타입도 HLOD의 소스다.
- 거리 배율과 밀도 배율은 쓰지 않는다. 화질 설정이 결과에 구워지면 안 된다.
- 나무 숲의 알맞은 층은 `Instances`다. 나무마다 가장 낮은 LOD(대개 몇십 삼각형)를 인스턴스로 그린다. 숲을 감싸면 덩어리가 된다.
- 식생 타입의 `includeInHlod` 기본값은 UE처럼 참이다(`InstancedFoliage.cpp:674`. UE에서 거짓인 것은 이 칸이 생기기 전에 저장한 에셋뿐이다). 지면 장식처럼 멀리서 안 보이는 타입은 사용자가 끄거나 인스턴스 빌더의 `filter`로 뺀다.
- 바람 부는 나무(스킨 인스턴스)는 첫 판에서 쉬는 자세의 정적 메시로 변환한다. 그 정적 메시는 식생이 나무를 내보낼 때 함께 만든 것이고, 없으면 `HlodSourceSkipped`다. `HlodInstancedSkinnedMeshComponent`는 `InstancedSkinnedMeshComponent`(CM11)가 생긴 뒤 단계 HL9에서 더한다.

## 7.3 레벨 인스턴스와 prefab

- `Embedded` 레벨 인스턴스의 안쪽 Actor는 바깥 셀에 든다. 굽기가 안쪽 레벨을 열어(3.2절의 4) 보통 Actor와 같이 소스로 쓴다.
- `Standalone` 레벨 인스턴스는 자기 레벨을 따로 읽는다. 바깥 레벨의 HLOD에 들지 않고, 그 안쪽 레벨의 `hlodData`도 쓰지 않는다. UE도 World Partition이 아닌 레벨을 따로 읽는 인스턴스는 HLOD가 없다(World Partition 레벨이면 1.5절에서 뺀 독립 HLOD가 있다). 이런 레벨은 셀보다 늦게 따로 올라오므로, 소스에 넣으면 대신이 먼저 숨어 빈 곳이 생긴다. 보고에 수를 남긴다.
- prefab 배치가 펼친 레벨 인스턴스는 `Embedded`라도 쿠킹이 합치지 않고 실행 때 따로 읽는다(월드 스트리밍 3.8절 10). 그래서 `Standalone`과 같이 다룬다. `ListLevelStreamingOwners`의 표에 그 안쪽 Actor가 없고 굽기도 열지 않으므로 소스가 되지 않는다.
- 메시 묶음 Actor(`LevelMeshBatchActor`)는 인스턴스 Component를 가진 보통 Actor다.
- prefab 배치는 편집 World에서 펼쳐져 있다. 배치의 Actor마다 entity가 있고 셀 나누기가 배치 단위로 셀을 정하므로, 펼친 Actor의 셀은 배치의 셀이다.
- Actor에 저장하지 않는 Component(Sparks construction이 만든 것)도 소스다. key는 만들어진 Component의 값으로 하므로 스크립트가 다른 결과를 내면 다시 굽는다.

## 7.4 월드 층

3.4절. 층이 `Loaded`로만 켜지면 소스 셀도 HLOD 셀도 준비만 되고 편입되지 않으므로 둘 다 보이지 않는다.

층을 더하거나 빼면 셀 id가 달라져 낡음으로 알린다. 층의 목록은 그대로인데 켜고 끄는 조건만 바뀌면(`layerOperator` 포함) 소스와 대신이 같은 조건을 받으므로 다시 구울 것이 없다.

## 7.5 서버와 네트워크

- 전용 서버는 HLOD를 쿠킹하지 않고(5.5절), 만들지 않고, 묻지 않는다. 서버의 셀 내리기는 미뤄지지 않는다.
- 서버와 클라이언트의 레벨 콘텐츠 해시는 HLOD가 있어도 같다(5.6절).
- `HlodActor`는 복제하지 않는다. 클라이언트가 셀을 편입했는지를 서버가 보는 규칙(게임 네트워킹 7.29절 `requireLoadedCell`)은 주 격자만 본다.
- 클라이언트는 편입한 Level의 목록을 서버에 보고한다. 지금 코드대로면 HLOD 셀도 보고되고, 서버는 모르는 Level을 기다리는 항목으로 쌓는다. HLOD 셀의 Level은 net key를 비워 보고에서 뺀다(요청 R9). 편입 선택지에 표시 하나를 더하고(`LevelAdoptOptions::hasNetKey`, 기본 참) 셀 공급자가 `hlod` 셀에서 끈다. key가 빈 Level은 명단을 적지 않는 지금 규칙(`World::KeepsNetRoster`)이 나머지를 한다. `hasNetKey`는 편입 때 `LevelRecord`에 옮겨 적고 `World::GetLevelNetKey` 한 곳에서만 본다. 그래야 그것을 쓰는 곳(`NetGame`, `LevelInstanceSubsystem`, 복제 멈춤)이 모두 같은 답을 받는다. 계약은 Networking이 확인했고(2027-01-01) 구현은 HL2의 쿠킹과 함께 했다(`LevelLoader`의 셀 편입과 Tryout의 셀 준비. 빌드와 리뷰 전).
- key가 빈 Level의 Actor는 실행 중에 만든 것으로 다뤄진다. 그래서 HLOD 셀에 복제하는 Actor가 있으면 클라이언트에 새로 만들라고 보낸다. 쿠킹은 HLOD 레벨에 `HlodActor`만 있는지와 함께 복제를 켠 것이 없는지도 본다. 있으면 `CorruptData`다.
- 시험: 클라이언트가 HLOD 셀을 올려도 보고가 0개이고 서버의 기다리는 항목이 늘지 않음, 같은 레벨의 보통 셀은 전과 같이 보고됨, 셀을 내렸다 다시 올려도 같음.
- 내리기를 미루는 동안 그 셀의 Actor는 살아 있다. 게임 네트워킹은 셀의 편입과 내려감을 Level listener로 알기 때문에 늦어진 만큼 늦게 안다. 지금 내리기는 예산 없이 바라지 않게 된 프레임에 바로 일어나므로 이 늦음은 새로 생기는 것이다. 그래도 어긋나는 것은 없다. 서버는 클라이언트의 내려감을 보고로만 알고, 보고가 온 때에 그 항목을 닫는다.

## 7.6 조명과 그림자

- 구운 조명: `HlodActor`의 메시는 라이트맵을 받지 않고 볼륨 라이트맵을 받는다(`LightmapType::ForceVolumetric`). 볼륨 라이트맵에는 Static 광원의 직접광과 간접광이 모두 들어 있어(Ignis 7.1절) 대신도 Static 광원의 빛을 받는다. 다만 성긴 표본이라 그림자의 윤곽은 없다. 굽기 World에 HLOD 레벨이 없으므로 Ignis는 HLOD를 보지 않는다. 층을 굽는 머티리얼에도 조명은 넣지 않는다.
- 조명을 구웠는데 볼륨 라이트맵이 없는 맵이면 대신은 Static 광원의 빛을 받지 못해 어둡다. 굽기가 `HlodNoVolumetricLightmap`으로 알린다.
- HLOD 셀의 자리에 볼륨 라이트맵 벽돌이 없으면(벽돌은 소스 셀과 함께 내려간다) 볼륨 라이트맵의 성긴 바탕을 쓴다. 바탕은 주 몫에 남는다(Ignis 14.17.7절).
- 그림자: 보통 메시처럼 드리운다. 먼 cascade와 가상 그림자 맵의 거친 단계에 그려진다. 셀과 바꿀 때 가상 그림자의 페이지가 무효가 되는 것은 물체를 더하고 빼는 것과 같다. 대신은 상자가 커서 한 번에 버리는 페이지가 많다. 비용은 8.5절에서 재고, 크면 `hlod.shadows`를 끄거나 먼 단계의 `castShadow`를 끈다. 겹쳐 보이는 동안에는 둘 다 그림자를 드리우지만 같은 자리라 눈에 띄지 않는다.
- 거리장 AO·그림자: 첫 판의 HLOD는 거리장을 만들지 않는다(4.7절).
- contact shadow와 SSAO는 화면 자료라 상관없다.

## 7.7 광선 추적과 GI

- `Shown`인 HLOD 메시는 보통 메시로 광선 장면의 `Base` 층에 든다. 로드 범위보다 먼 반사와 그림자가 이것으로 나온다. `Hidden`과 `Preparing`은 들지 않는다.
- UE의 먼 장면(far field)은 가까운 곳이 올라와 있어도 HLOD를 광선 장면에 따로 두어 아주 먼 반사를 싸게 한다. Rocks의 광선 장면은 `Base` 층 하나뿐이고 먼 장면 층은 쓰는 기능이 생길 때 더하기로 했다(광선 장면 1장). 그 층이 생기면 `HlodLayerAsset`에 칸을 더하고 `Hidden`인 대신도 그 층에 넣는다.
- Radia의 카드와 표면 캐시는 보통 정적 메시와 같다.

## 7.8 Tryout

- Tryout은 편집 중인 레벨을 셀로 나눠 스트리밍한다. HLOD는 마지막으로 구운 결과를 5.1절과 같은 코드로 잇는다. 안쪽 레벨이 마지막으로 저장한 상태를 쓰는 것과 같다.
- 굽지 않았거나 낡았으면 시작할 때 한 줄로 알린다. 시작을 막지 않는다.
- 자료나 HLOD 레벨이 없거나 상했으면 쿠킹은 실패하지만 Tryout은 Warning을 남기고 HLOD 없이 시작한다. 그림이 없을 뿐이고, 편집하던 사람이 굽기를 기다리게 하지 않는다.
- 시작할 때 표와 본문을 모두 메모리에 뜨고 패키지를 닫는다. 도는 동안 다시 구워도 다음 Tryout부터 보인다. 격자 이름은 글자로 뜬다. 편집기와 Tryout World의 이름 풀이 다를 수 있다.
- HLOD 레벨의 componentData 행은 Tryout에서 읽지 않는다. 굽기가 만드는 대신은 정적 메시라 그런 행이 없다. 플러그인의 빌더가 행이 있는 타입을 쓰면 로그에 그 타입이 남는다.
- HLOD 레벨의 본문은 저장된 형식을 그대로 쓰고 에셋은 편집기 쿠킹 길로 읽는다.
- 스트리밍을 켜지 않은 레벨은 5장 전체를 지나친다.

## 7.9 편집기

편집 World는 HLOD 레벨을 열지 않는다. 편집기는 모든 셀을 올려 두므로 대신이 필요 없다. 에디터가 주는 것(HL8):

- Build 메뉴의 "Build HLOD"와 "Build All"의 한 줄. 3.7.2절의 차례로 명령을 띄운다. 진행 창의 모양은 조명 굽기와 같다.
- HLOD 보기: 뷰포트에서 소스를 숨기고 단계를 골라 대신만 본다. HLOD 레벨을 편집 World에 읽기 전용 덧레벨로 편입하고 저장·undo·선택에서 뺀다.
- Details: Actor와 Component의 칸(2.3절), 그 Actor가 들어간 HLOD와 낡음 여부, 런타임 머티리얼로 그려지고 있어 대신이 다르게 보일 수 있다는 알림(4.1절).
- 층 에셋의 화면: `kind`에 맞는 설정만 보이고, 고른 셀 하나만 굽는 단추(`--cell`)가 있다.
- 배치는 UE를 따른다(HLOD Outliner에 해당하는 창은 Strata가 정한다).
