# 지형 — 4.7 TN15e 세부: 머티리얼로 만드는 충돌

[지형 문서](README.ko.md)의 4장에 이어진다. 충돌 데이터는 [4.6절](04-CollisionQueries.ko.md), grass map은 [6.8.2절](06-Grass.ko.md), 렌더러가 그리는 방법은 [렌더러 55.7절](../Renderer/55-InstancedMeshDesign.ko.md)이다.

### 4.7 TN15e 세부 — 머티리얼로 만드는 충돌(개정 262)

지형 머티리얼이 정하는 두 가지를 충돌에 넣는다.

- **물리 머티리얼.** `Terrain.PhysicalMaterialOutput` 노드가 물리 머티리얼마다 weight를 낸다. 정점마다 weight가 가장 큰 것이 그 자리의 물리 머티리얼이다. 칠 layer와 상관없이 높이, 기울기, 노이즈로 표면 종류를 정할 수 있다.
- **높이.** 머티리얼의 World Position Offset이 표면을 옮긴 만큼 충돌도 옮긴다. 지형 속성 `bakeMaterialPositionOffsetIntoCollision`이 켜진 지형만이다.

#### 4.7.1 UE 방식

- 물리 머티리얼은 따로 그린다(`L/Private/LandscapePhysicalMaterial.cpp`, 셰이더 `LandscapePhysicalMaterial.usf`). 충돌 해상도의 `PF_G8` 텍스처에 1부터 센 번호를 쓰고, 0은 "weight가 모두 0"이다. 물리 머티리얼은 16개까지다.
- 하나라도 물리 머티리얼이 정해진 노드가 있으면 그것을 쓴다(`ULandscapeComponent::GetRenderPhysicalMaterials`, `LandscapeEdit.cpp:2078`). 첫 노드만 본다.
- 칸 재질의 순서는 구멍, 그린 번호, 칠 layer다. 번호가 0이면 지형의 기본 재질이다(`LandscapeCollision.cpp:1274–1291`). 번호가 있으면 칠 layer의 물리 머티리얼은 쓰지 않는다. 물리 머티리얼이 null인 번호도 기본 재질이다(`:876–882`).
- 단순 충돌은 복잡 충돌의 번호를 점으로 읽는다(`LandscapeEdit.cpp:2282`).
- 높이는 grass map의 높이를 쓴다(`LandscapeEdit.cpp:1583`). grass map이 낡았으면 옮기지 않은 높이를 쓴다. 충돌 mip마다 높이를 따로 그린다. 세로 이동만 반영한다(`LandscapeProxy.h:868–869`).
- 두 기능의 낡음 판정이 다르다. 높이는 grass map의 해시를 따르고, 물리 머티리얼은 충돌을 다시 만들 때마다 지우는 해시(`InvalidatePhysicalMaterial`)를 따른다. UE 주석도 지우기를 빠뜨리면 다시 만들지 않는다고 적었다(`:2072–2073`).

#### 4.7.2 만들기(TND42)

grass map을 그리는 pass가 둘을 함께 낸다. 이미 정점마다 머티리얼을 계산하고, WPO를 더한 높이를 내고, 생성 키, 저장, 저장 전 만들기, 명령이 모두 있다. 물리 머티리얼 번호만 더하면 된다.

- **무엇을 그리나.** component의 머티리얼이 있고, 셋 가운데 하나라도 참이면 그린다: 머티리얼에 grass 출력이 있다, 물리 머티리얼 출력이 있다, 지형이 높이를 굽는다. 아니면 저장한 것을 지운다. 머티리얼이 없거나 머티리얼이 아닌 에셋이면 엔진 기본 머티리얼로 그리므로 옮길 것이 없다. 높이를 굽는 지형이어도 같다. 쿠커도 같은 규칙으로 견준다.
- **번호.** 요청의 `readsPhysicalMaterial`이 참이면 그림의 마지막 장이 번호다(렌더러 55.7절). weight가 0보다 크고 가장 큰 출력의 번호 + 1이고, 같으면 앞의 것이다. 모두 0이면 0이다.
- **`TerrainGrassMaterial`이 물리 머티리얼의 목록도 읽는다**(`physicalMaterials` — 출력 번호 순서의 에셋 id, 16개까지). 노드를 찾는 규칙은 grass 출력과 같다: 번역이 보는 노드 하나다. 읽을 수 없거나 모든 id가 빈 노드는 없는 것과 같다. 일부만 비면 번역이 오류를 내므로 그 머티리얼은 그려지지 않는다.
- **생성 키.** `TerrainGrassMapKeyInput::bakesHeight`를 더하고 키의 판을 올린다. 물리 머티리얼의 id는 머티리얼 해시에 이미 들어 있다. 지형 속성이 바뀌면 `GrassInputSerial`이 커져 builder가 다시 훑는다. 훑기는 component마다 적어 둔 `bakesHeight`와 다르면 키를 다시 계산하고 견준다.
- **그릴 것이 없는 머티리얼.** 높이를 굽는 지형의 머티리얼에 WPO도 두 출력도 없으면 이 pass의 셰이더가 없다. 렌더러는 읽기가 끝난 머티리얼의 trait에 셋이 모두 없을 때만 `Unsupported`를 준다. weight도 번호도 청하지 않은 요청이면 builder는 옮긴 것이 없는 결과로 저장한다. trait은 있는데 셰이더가 없으면 전과 같이 `DependencyFailed`다: 이것을 `Unsupported`로 답하면 "옮긴 것이 없음"이 맞는 키로 저장된다.
- **시간.** 그리는 view의 시간은 0이다(UE와 같다). 움직이는 WPO는 0초의 자리로 굳는다.

#### 4.7.3 저장하는 것 `TerrainCollisionMap`

`TerrainStoredGrassMap`에 `collision`을 더한다. grass map과 같은 그림에서 나왔으므로 키와 자리도 같다. grass가 없는 머티리얼이면 `map`은 빈 grass map이다. 에디터 데이터 빌드에만 있다: 게임은 구운 충돌만 읽는다.

| 값 | 뜻 |
| --- | --- |
| `componentSizeQuads` | component 한 변의 칸 수 |
| `heightOffsets` | 정점마다 WPO가 옮긴 높이(`int16`, heightmap 단위). 굽지 않거나 모두 0이면 비어 있다 |
| `materialNumbers` | 정점마다의 번호(0은 없음). 물리 머티리얼 출력이 없으면 비어 있다 |
| `materials` | 번호 − 1의 물리 머티리얼 id. 빈 id는 지형의 기본 재질이다 |
| `hash` | 위의 값 모두의 해시. 차이도 번호도 없으면 0이다. 저장하지 않고 만들 때 계산한다 |

- **높이가 아니라 차이를 둔다.** 높이를 두면 지형을 깎는 순간 낡은 값이 되어, 다시 그릴 때까지 충돌이 옮기지 않은 높이로 튀었다가 돌아온다(UE). 차이는 새 높이에 더해도 거의 맞고, 다시 그린 뒤 정확해진다. ±256(지형 local 단위, 전체 높이 범위의 절반)에서 자른다.
- 높이는 그릴 때의 병합 높이에서 뺀다. 요청할 때와 결과가 올 때 사이에 높이가 바뀌면 렌더러가 `NotReady`를 주므로(6.8.2절) 둘은 같은 높이다. builder는 저장하기 전에 `MergedRevision`이 요청한 때와 같은지 다시 본다. 다르면 다시 요청한다.
- 편집 데이터 형식의 판을 올린다. `collision`은 길이가 앞에 붙은 덩어리다. 길이, 범위 밖 번호, 16개를 넘는 목록이 틀리면 grass map과 같이 저장한 것을 통째로 버리고 Warning을 남긴다: 다시 만들 수 있는 값 때문에 손으로 만든 높이를 열지 못하면 안 된다.

#### 4.7.4 충돌 데이터

`TerrainCollisionBuildInput::map`(빌림, null 가능)을 더한다.

- **높이.** 충돌 정점 i의 자리는 정수 비 i × `componentSizeQuads` ÷ (한 변의 충돌 칸 수)다. 실수 scale을 곱하면 마지막 정점이 가장자리 바로 앞에 떨어져, 이웃한 두 component의 가장자리가 1 단위 어긋날 수 있다. 그 자리의 차이를 네 정점에서 bilinear로 읽어 반올림하고, mip 사슬에서 읽은 높이에 더해 0–65535로 자른다. mip 0이면 정점의 값 그대로다. UE는 mip마다 다시 그린다. Rocks는 LOD 0의 차이를 쓴다: mip 정점의 법선으로 계산한 WPO와 조금 다를 수 있고, 화면에 가까이서 보이는 표면(LOD 0)에는 더 가깝다. 충돌 데이터의 `cachedLocalBox`는 옮긴 높이가 들어가게 세로로 넓힌다: component의 상자는 옮기지 않은 높이로 만든 것이라 그대로 두면 물리의 bounds 밖으로 형상이 나간다.
- **번호.** `TerrainCollisionData`에 `outputNumbers`와 `simpleOutputNumbers`(정점마다), `outputMaterials`(목록)를 더한다. 충돌 정점은 가장 가까운 component 정점의 번호를 쓴다. 우세 layer와 같이 두는 까닭도 같다: 쿠킹이 칸 재질을 지금 에셋 값으로 다시 만든다(`RebuildMaterials`).
- **칸 재질.** 칸의 왼쪽 위 정점으로 정한다. 구멍이면 255다. 번호가 있으면 그 물리 머티리얼이고, 번호가 0이거나 id가 비었으면 `defaultPhysicalMaterial`이다. 번호가 없는 데이터면 4.6절의 칠 layer 규칙이다.
- **물리 머티리얼의 참조.** 노드의 참조는 머티리얼의 Build 의존이라 쿠킹이 따라가지 않는다. 그대로 두면 trace가 돌려준 `AssetId`의 에셋이 게임에 없다. `TerrainCollisionComponent`에 리플렉션 필드 `outputPhysicalMaterials`(Soft 참조의 목록)를 두고, 충돌 데이터를 넣을 때 `outputMaterials`와 함께 바꾼다. 레벨의 의존이 되므로 서버 profile에도 쿠킹된다. grass 종류의 `grassTypes`와 같은 방법이다.
- 충돌 데이터 형식의 판을 올린다.
- `ReservePhysicalMaterialsChanged`의 "요청했다"에 `outputMaterials`를 더한다.

**다시 만드는 때.** 충돌 데이터는 자기가 쓴 map의 해시(`mapHash`, 쓰지 않았으면 0)를 갖는다. component에 저장된 `collision`의 해시와 다르면 `Collision` 예약을 한다. builder가 결과를 저장하거나 지운 뒤와 레벨을 열 때 같은 비교를 한다. 만들다 만 채 저장된 레벨도 여기서 맞춰진다. builder가 예약하지 못하면(할당 실패) 편집 데이터의 남은 병합(`merged.pending`)에 `Collision`을 적고 다음 `Tick`에 다시 한다. 그 사이에 저장된 레벨은 쿠킹이 거부하고, 다시 열면 이어서 한다. Error는 예약할 때까지 한 번이다. 생성 키로 견주지 않는다: 키는 지형을 깎을 때마다 바뀌지만 값은 대개 같아서, 열 때마다 레벨이 dirty가 된다. 병합(높이, weight)이 충돌을 다시 만들 때에는 저장된 것을 그대로 쓴다: 번호와 차이는 다음 결과가 올 때까지 앞의 것이다. UE는 높이를 굽는 지형에서 grass 결과마다 충돌 컴포넌트를 새로 만들어(`LandscapeGrassWeightExporter.cpp:1219–1222`), 그 사이 번호가 사라진다.

- 예약은 builder가 모아 두고 `Tick`과 `Finish`의 끝에 한다. 취소하거나 그리기가 멈춘 `Finish`도 그때까지 저장한 것의 예약을 한다. 병합 처리기에 예약이 생겼음을 알린다(`TerrainEditorMerge::NoticeRequests`).
- `Collision`만 남은 지형은 grass map 만들기를 미루지 않는다. 충돌은 그림의 입력이 아니다. `HasMergeRequests`에 종류를 받는 형태를 더한다.
- 저장 직전의 순서는 병합, spline 메시, grass map, 새 `Collision` 예약의 처리다. 마지막 단계는 grass map을 만들지 못했거나 만들지 않은 저장에서도 돈다. "Build Grass Maps"와 `terrain-grass`도 같다. `terrain-grass`는 새 map이 없어도 레벨을 열 때 맞춘 것이 있으면 저장한다.
- 충돌 데이터의 같음(`SameAs`)은 `mapHash`를 본다. 값이 달라지면 모양이나 재질도 거의 언제나 달라지므로, 물리에 다시 넣는 일이 늘지 않는다.

#### 4.7.5 쿠킹

- `TerrainComponentDataCooker`는 물리 머티리얼 출력이 있거나 높이를 굽는 지형이면 profile에 상관없이 생성 키를 견준다. 충돌은 서버에도 있다. 서버에서 물리를 빼는 지형(`stripPhysicsWhenCookedServer`)의 서버 profile은 견주지 않는다. 다르면 6.8.2절의 `NotReady`와 같은 Error다. grass 평면은 전과 같이 그래픽 backend가 있는 profile에만 적는다.
- 지금 머티리얼이 충돌을 바꾸지 않는데(머티리얼이 없거나, 지워졌거나, 두 출력을 잃었고 높이도 굽지 않음) 앞의 머티리얼로 만든 `collision`이 저장되어 있으면 역시 `NotReady`와 Error다. 서버 profile도 같고, 서버에서 물리를 빼는 지형의 서버 profile은 보지 않는다. 충돌 행의 쿠커는 자기 지형 머티리얼을 읽지 않으므로 component 행의 쿠커가 견준다. 앞에는 견줄 키가 없다고 통과시켜, 낡은 재질과 높이가 게임에 나갔다.
- component의 너겟 키에 지형 속성 둘(`bakeMaterialPositionOffsetIntoCollision`, `stripPhysicsWhenCookedServer`)을 넣는다. 속성만 바뀌면 component의 저장 byte가 그대로여서, 넣지 않으면 앞의 너겟이 맞아 견주기를 건너뛴다. 옮기지 않은 충돌이 오류 없이 나간다.
- 충돌 쿠커는 `outputMaterials`의 물리 머티리얼을 키에 넣고, 칸 재질을 만든 뒤 번호를 지운다.
- 충돌 쿠커가 `WriteEmbeddedLevelKey`를 갖는다. 안에 든 레벨이 쓰는 layer info와 물리 머티리얼의 지문을 바깥 레벨의 키에 넣는다. 색인에 없는 의존은 없다는 사실을 넣는다(grass 머티리얼의 키도 같다). 전에는 물리 머티리얼의 마찰을 고쳐도 바깥 레벨이 옛 값으로 남았다. 물리 머티리얼 출력만의 문제가 아니라 칠 layer와 기본 재질도 그랬다.
- 그래픽이 없는 쿠킹 호스트에서도 된다. 그림은 에디터가 이미 저장했다.
- 머티리얼의 "Terrain physical materials are not baked yet" Warning을 지운다.

#### 4.7.6 질의와 도구

- 물리 머티리얼 질의, trace, 발소리는 칸 재질을 읽으므로 바뀌는 것이 없다. 내비게이션도 충돌의 높이를 읽는다.
- `GetHeightAtLocation`은 충돌 높이라 구운 높이를 준다. 에디터의 `SampleHeight`와 붓은 편집하는 높이(옮기지 않은 것)를 쓴다. 게임의 `SampleHeight`는 쿠킹한 충돌 높이다(4.4절).
- 지형 속성은 Collision 분류의 고급 칸이다. region은 주인을 따른다(UE `LandscapeInherited`).
- "Build Grass Maps"의 설명에 물리 머티리얼과 구운 높이를 적는다. UE의 "Build Physical Materials" 항목은 따로 두지 않는다: 같은 그림이다.

#### 4.7.7 시험

- **읽기.** 노드 없음, 목록 순서, 빈 id, 함수와 layer 안의 노드, 꺼진 노드.
- **키.** `bakesHeight`만 달라도 다르다.
- **map.** 만들기의 길이와 범위 검사, 모두 0인 차이를 버림, 해시, 형식 왕복, 손상된 map만 버리고 높이는 열림, 옛 판.
- **충돌 만들기.** 번호가 layer를 이김, 구멍이 번호를 이김, 번호 0과 빈 id의 기본 재질, mip마다의 자리, 단순 형상, 차이의 bilinear와 자르기, mip이 0보다 클 때 이웃한 가장자리의 높이가 같음, 번호가 없으면 전과 같은 byte.
- **builder.** grass 없이 물리 머티리얼만 있는 머티리얼, 값이 바뀐 때만 예약, 지울 때의 예약, `Unsupported`의 두 갈래, 저장 직전에 충돌까지 끝남, 취소한 저장에서 만든 것까지 충돌에 들어감, 속성을 켜고 끄기, 머티리얼이 없는 지형, WPO 머티리얼의 셰이더가 없으면 실패, 충돌 예약이 만들기를 막지 않음. 값이 그대로인 채 깎고 저장하고 다시 열면 dirty가 아니다.
- **쿠킹.** 낡은 키를 서버 profile에서도 거부, 머티리얼이 없어지거나 출력을 잃은 뒤 남은 충돌을 두 profile에서 거부, 색인에 없던 의존이 생기면 바깥 레벨의 키가 바뀜, 물리를 빼는 서버는 통과, 칸 재질이 지금 에셋을 따름, 번호가 지워짐, 너겟이 있는 채 속성을 켜면 거부, 쿠킹한 게임에서 trace가 준 물리 머티리얼 에셋을 읽음, 물리 머티리얼을 고치면 안에 든 레벨의 바깥 레벨이 다시 쿠킹됨.
- **렌더러.** 장 수, 그림 풀기, 셰이더 조건(세 가지), 요청 검사. Sandbox self-test `TG`에 번호 장을 더해 GPU 결과를 CPU 답과 견준다.
- **장면.** 물리 World에서 구운 지형에 쏜 trace의 높이와 물리 머티리얼.
