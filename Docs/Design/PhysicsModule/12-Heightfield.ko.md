# 물리 모듈 — 12. heightfield 형상(PH13)

[목차](README.ko.md)

지형(Terrain) 충돌이 쓰는 heightfield 형상이다. 지형 요청 TNR8([지형](../Terrain/10-StagesRequests.ko.md) 10.3절, 설계 [지형 4.2절](../Terrain/04-CollisionQueries.ko.md))을 사용자 결정(2026-12-17 "니가 다 해도 되지 않아?")으로 지형 세션이 이 모듈에 직접 넣는다. 7.1절 테이블의 옛 "(후속) 지형 heightfield(CM18)"가 이 장이다.

## 12.1 UE 5.8

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| 형상 | Chaos `FHeightField(Heights, MaterialIds, NumRows, NumCols, Scale(1))` — 지형 충돌 component마다 복잡(`CollisionSizeVerts`²)·단순·에디터 형상 | `Landscape/Private/LandscapeCollision.cpp:1121–1134` |
| 높이 | `uint16` 표본을 (h − 32768)로 읽고(`CH/Private/Chaos/HeightField.cpp:779–781`), 형상 transform scale이 (지형 scale × `CollisionScale`, Z × `LANDSCAPE_ZSCALE` = 1/128)다 | `LandscapeCollision.cpp:388`·`:1975–1996` |
| 격자 | 행 우선 `y · NumCols + x`, 칸 점 P0 = (x, y)·P1 = (x + 1, y)·P2 = (x, y + 1)·P3 = (x + 1, y + 1), 삼각형 2c = (P0, P1, P3)·2c + 1 = (P0, P3, P2) | `CH/Public/Chaos/HeightField.h:501–513`, `HeightField.cpp:104–105` |
| 칸 재질·구멍 | 칸마다 `uint8` 재질 번호(하나뿐이면 모든 칸), 255는 구멍 — 그 칸의 두 삼각형이 모든 질의에서 빠진다 | `HeightField.cpp:80–83`, `HeightField.h:317–336` |
| 물리 재질 | 재질 번호 → 충돌 component의 물리 재질 테이블(칸을 훑으며 처음 나온 순서 `AddUnique`) | `LandscapeCollision.cpp:1266–1292` |
| 편집 | 에디터 형상은 바뀐 사각형의 높이만 고친다(`UpdateHeightfieldRegion` → `EditHeights` — 칸 재질은 고치지 않는다). 거울 처리(`:1543–1560`·`:1266`)는 옛 코드의 비일관성이라 따르지 않는다 | `LandscapeCollision.cpp:1128`·`:1518`·`:1572` |
| 쿠킹 | 형상을 쿠킹해 런타임에 그대로 만든다(`CookedCollisionData`) | `Landscape/Classes/LandscapeHeightfieldCollisionComponent.h:167` |
| 양면 | heightfield ray는 양면이고 법선을 ray 쪽으로 뒤집는다 | `HeightField.cpp:64–108`, `CH/Public/Chaos/Triangle.h:416–425` |
| 시작 겹침 | 형상 질의의 시작 겹침은 맞은 삼각형의 앞면 법선으로 민다([4.5.2절](04-Queries.ko.md)) | `HeightField.cpp:368–390` |

## 12.2 Rocks 데이터

- **`HeightfieldData`**(`World/Physics/HeightfieldData.h` — `TriangleMeshData`처럼 `SharedPtr`로 나눠 쥐고, 넘긴 뒤 바꾸지 않는다):
  - `sampleCount` N(2 이상, 정사각 N × N — UE `NumRows = NumCols`).
  - `heights` `uint16[N²]` 행 우선 `y · N + x`(x = 원소 +X, y = 원소 +Y — UE 배열 그대로).
  - `sampleScale`(`Vec3d`): 표본 간격 X·Y(cm)와 높이 단위 Z(cm). 높이는 (h − 32768) × `sampleScale.z`(offset은 UE처럼 −32768 고정)이고 정점은 (x · `sampleScale.x`, y · `sampleScale.y`, 높이)다(UE 형상 transform의 `CollisionScale`·`LANDSCAPE_ZSCALE` 몫 — 지형은 (`collisionScale`, `collisionScale`, 1/128)을 준다). 성분은 유한한 양수다.
  - `cellMaterials` `uint8[(N − 1)²]` 또는 비움(모든 칸 0). 값은 body 부분의 삼각형 재질 테이블(`BodyCreateDesc::triangleMaterials` — 7.1.32절) 번호이고 `HeightfieldHoleMaterial` = 255는 구멍이다(UE와 같은 값). 구멍이 아닌 번호가 재질 테이블 범위 밖이면 그 칸은 부분 재질이다(삼각형 메시 슬롯과 같은 규칙 — 오류 아님).
- **원소**: `BodyGeometryKind::Heightfield`, `BodyShapeElement::heightfield`(`SharedPtr<HeightfieldData>`), 만들기 `BodyShapeElement::Heightfield(data)`·`CookedHeightfield(cooked)`.
  - 원소 변환은 삼각형 메시처럼 형상에 굽는다(`MakeJoltShape`의 `baked` 참 — `center`는 Jolt `mOffset`이라 body scale이 함께 곱한다, UE center × Scale3D와 같다). `rotation`은 단위여야 한다(Jolt heightfield는 높이 축이 Jolt +Y로 고정이고, 비균일 body scale 아래 회전은 형상 하나로 나타낼 수 없다). UE 지형 충돌 형상도 회전이 없다.
  - body scale(비균일·음수)은 Jolt `ScaledShape`로 씌운다(`HeightFieldShape`는 `IsValidScale`을 덮지 않아 0만 거부 — `Shape.cpp:223–226`, 음수는 뒤집힌 면 처리 `HeightFieldShape.cpp:1543`·`:2437`·`:2476`).
  - **Static body만**: body 운동이 Static이 아니면 거부한다(Warning `InvalidArgument` — 만들기, `SetBodyMotion`, weld 부분 모두). 질량은 0이다(`HeightFieldShape.cpp:1420–1424`). 삼각형 메시는 Dynamic에서 Warning만 내지만(`JoltPhysicsScene.cpp:836–847`) heightfield는 쓸 곳이 지형뿐이라 막는다.
  - 질의 역할 `simpleQuery`·`complexQuery`는 다른 원소와 같다(7.1.29절). 지형은 단순 충돌 mip이 다르면 원소 둘을 낸다(body 형상은 `StaticCompoundShape`).
  - **양면**: 잎 태그는 `triangleMesh` 참·`doubleSided` 참이다(뒷면을 거르지 않고 법선을 ray 쪽으로 뒤집는 기존 경로 — `JoltPhysicsSceneQueries.cpp:256–261`, `JoltPhysicsSceneBodyQueries.cpp:186–193`, UE와 같다).
- **입력 오류(`InvalidArgument`, Warning)**: N < 2, N > `HeightfieldMaxSampleCount`(Jolt 블록 수 ≤ 2¹⁴ — `HeightFieldShape.cpp:477`, 하위 형상 ID bit — `:1453–1457`·`:484`, compound bit 포함), `heights` 길이 ≠ N², `cellMaterials` 길이가 0도 (N − 1)²도 아님, `sampleScale` 성분이 양수 유한이 아님, 단위가 아닌 `rotation`, Static이 아닌 body.

## 12.3 Jolt 사상과 Rocks 수정

- **사상**(어댑터 J7): Rocks 표본 (x, y) → Jolt 표본 (y, x)(전치 — Rocks X → Jolt Z, Rocks Y → Jolt X), Jolt `mScale` = (`sampleScale.y`, 1, `sampleScale.x`) m, 표본 높이 = (h − 32768) × `sampleScale.z` m, `mOffset` = 원소 `center`(m, Jolt 축). 칸 재질도 같은 규칙으로 전치한다. 대각선은 전치 뒤에도 (x, y)–(x + 1, y + 1)이라 UE와 같다. Jolt 삼각형 t = 0은 UE 2c, t = 1은 UE 2c + 1이다(hit `faceIndex`는 이 번호다 — 4.5절).
- **양자화 범위 고정**: `mMinHeightValue` = (0 − 32768) × `sampleScale.z`, `mMaxHeightValue` = (65535 − 32768) × `sampleScale.z`(m — `HeightFieldShape.h:78–82`)로 uint16 전체 범위를 준다. 그래서 양자화가 데이터와 무관하다(쿠킹 결정성). `mBitsPerSample` = 16, `mBlockSize` = 2. Jolt는 전역 범위로 16 bit 양자화한 뒤 블록 범위로 다시 양자화하므로(`HeightFieldShape.cpp:126`·`:544`·`:722`) 높이 허용 오차는 약 1.5 × `sampleScale.z`다(원본 1 단위 안팎).
- **표본 수**: Jolt가 블록 배수로 올린 표본을 충돌 없음(`cNoCollisionValue`)으로 채우므로(`:552–559`·`:703`) 따로 채우지 않는다. 블록 수 2 이상(`:467–474`)을 맞추려고 N = 2만 3으로 늘려 넘기고 늘린 표본은 충돌 없음이다.
- **재질 테이블**: 모든 heightfield가 `SlotPhysicsMaterial(0…255)` 256칸을 갖는다(형상마다 만든다 — 프로세스 공유 static은 Jolt 수명 객체·할당 잔여 0 검사보다 오래 산다)(Jolt는 모든 번호가 테이블 크기보다 작아야 하고 — `:498–503`, 테이블이 하나면 칸 번호를 버린다). `cellMaterials`가 비어도 0으로 채워 넘긴다. Rocks는 `SetMaterials`를 부르지 않는다(포인터 찾기로 번호가 합쳐진다 — `:1294–1308`). 범위 판정은 `PartMaterialAt`(`JoltPhysicsScene.cpp:1630–1640`)이 한다 — `TriangleSlotAt`이 heightfield 잎에서 `GetMaterial(subShape)`로 슬롯을 읽는다.
- **Rocks 수정 — 칸 구멍**(`Rocks.patch`, `PhysicsLibraryPatch` 1 → 2): `HeightFieldShapeSettings::mHoleMaterialIndex`(기본 없음 — `~0u`)와 같은 형상 칸.
  - 모든 질의 경로(CastRay 둘, CastShape·CollideShape `sCast*`·`sCollide*`, soft body 정점, `GetTrianglesStart`·`GetTrianglesNext`, 디버그 그리기)는 `DecodingContext::WalkHeightField`의 칸 조건(`:1976–1977`)을 지나므로, 그 조건에 "칸 재질이 구멍이 아님"을 더한다. 디버그 `Draw`(`:1621–1646`)도 같은 조건.
  - 활성 모서리: 생성자(`:738`)와 `SetHeights`의 재계산(`:1152–1158`)이 구멍 칸 삼각형의 법선을 0으로 두어 구멍 옆 모서리를 활성으로 만든다(`ActiveEdges.h:19–32` — 바깥 경계와 같다). 생성자는 재질 저장(`StoreMaterialIndices`)을 활성 모서리 계산 앞으로 옮겨 두 길이 같은 저장 재질(`IsHoleCell`)을 읽는다.
  - `Clone`(`:753–780`)과 직렬화(`SaveBinaryState`·`RestoreBinaryState`)가 값을 싣는다. 공개 `ProjectOntoSurface`도 구멍 칸에서 표면이 없다. `CollidePoint`(`:2239–2242` — 아무것도 안 함)·`GetSurfaceNormal`·`GetSupportingFace`(hit가 낸 ID로만 불린다)는 고치지 않는다.
  - Rocks는 칸 재질에 구멍(255)이 있을 때만 `mHoleMaterialIndex`를 단다(없으면 Jolt가 칸마다 재질 bit를 읽지 않는 원래 길).
  - **`GetTrianglesNext` 이어 받기 고침**: 버퍼가 차서 멈춘 걸음은 다음 호출에서 그 잎 블록을 처음부터 다시 걷는다. 블록 삼각형 수가 요청 수와 맞지 않으면(구멍·`cNoCollisionValue` 표본) 이미 돌려준 삼각형을 또 돌려준다(원본 버그 — 구멍이 없어도 늘린 표본에서 난다). `HSGetTrianglesContext`가 지금 잎 블록에서 본 삼각형 수를 세고, 멈춘 뒤 다시 걸을 때 그만큼 건너뛴다. 표면 꺼내기·내비 수집이 작은 묶음으로 받기 때문에 필요하다.
  - `PhysicsLibraryPatch`를 올리면 이미 쿠킹한 hull·메시도 형식 불일치가 되어 다시 쿠킹한다(`PhysicsShapeCook.cpp:137–139` — 개발 구성은 소스로 만들고 Warning).
- **공유 형상 캐시**: heightfield 안쪽 형상은 캐시에 넣지 않는다(component마다 다르다).
- **삼각형 면끼리 쌍**: Jolt에는 메시·heightfield끼리 충돌 함수가 없다(`CollisionDispatch` 미지원 쌍 assert — Rocks는 assert를 모든 구성에서 켠다). 동적 body의 삼각형 메시는 Warning만 내고 허용되므로(7.1.29절) 시뮬레이션 filter(`ElementSimFilter::ShouldCollide`)가 메시–메시와 함께 메시–heightfield 쌍을 거른다(UE Chaos도 trimesh와 heightfield 사이 접촉이 없다).

## 12.4 데이터 바꾸기(PH13c)

- `PhysicsScene::ReplaceHeightfield(body, part, elementIndex, data) → Result<void>`(`part`는 부분의 컴포넌트 `ObjectHandle` — null이면 루트, `elementIndex`는 그 부분 원소 배열의 번호, `data`는 `SharedPtr<HeightfieldData>` — 복사하지 않고 나눠 쥔다): 원소가 쥔 `HeightfieldData`를 `data`로 바꾸고 body 형상을 다시 만든다(`ReplaceDeformableVertices`·`ApplyShape`와 같은 길 — `JoltPhysicsScene.cpp:1009–1063`). Jolt를 제자리에서 고치지 않는다: 원소가 둘이면 body 형상이 `StaticCompoundShape`라 만들 때 저장한 자식 경계가 낡고(`BodyInterface.cpp:328–349`), Jolt도 제자리 수정이 질의와 경합한다고 적는다(`HeightFieldShape.h:113–117`). 다시 만들기는 256² 표본에서도 작고 정밀도 누적이 없다. 칸 재질을 바꾸는 것은 Rocks 확장이다(UE `EditHeights`는 높이만).
- 다른 값은 그대로다: body scale·다른 원소·원소의 center와 질의 역할·재질 테이블. 질량·질량 중심도 다시 계산하지 않는다(heightfield 질량은 0이라 바뀌지 않는다 — `ApplyShape`의 정점 교체 `ShapeChange::Deform`과 같은 길이라 붙은 constraint도 다시 맞추지 않는다). 바꾼 데이터는 장면 원소 값이 쥐므로 뒤의 scale 변경·weld 다시 만들기도 새 데이터를 쓴다. 컴포넌트가 `SetBodyGeometry`를 다시 부르면 그 값이 이기므로 부르는 쪽도 자기 소스를 같이 바꾼다.
- 접촉 cache는 형상 교체가 무효화한다. 영역 위 잠든 dynamic body는 깨우지 않는다(UE `EditHeights`도 깨우지 않는다 — 다음 step 접촉에서 다시 찾는다).
- 쓰기 규칙은 3.2절(step 밖, 게임 스레드)이다. 오류: 없는·옛 body와 body에 없는 부분(`StaleHandle` — 다른 부분 질의와 같다, 부르는 쪽 장부가 어긋났다), 범위 밖 원소·heightfield가 아닌 원소·쿠킹 형상만 가진 원소(`InvalidArgument`), `data` 없음·입력 오류(12.2절 — Warning과 `InvalidArgument`), Release(`Unsupported` — handle 검사 뒤 늘, 12.5절). 실패하면 이전 형상·데이터 그대로다. 쿠킹 형상과 소스를 함께 가진 원소는 쿠킹 형상을 떼고 새 소스로 만든다(쿠킹 byte는 옛 표본이다).

## 12.5 쿠킹(PH13d)

- `CookHeightfieldShape(const HeightfieldData&, const PhysicsSettings&, CookedShape& out)`(7.1.30절 쿠킹 함수와 같은 계약): 12.3절의 Jolt 형상을 만들어 직렬화한다. 형식 비교는 margin을 보지 않는다(`compareMargin` 거짓). 쿠킹 원소는 다른 쿠킹 원소처럼 center 0·rotation 단위다.
- 복원: `RestoreCookedShape`가 heightfield subtype을 받고, Jolt 직렬화에 재질 목록이 없으므로(`HeightFieldShape.cpp:2662–2714`) 복원 뒤 `RestoreMaterialState`로 256칸을 단다. 형식이 다르면 개발 구성은 소스로 만든다(7.1.30절). Release는 실행 중 heightfield를 만들지 않는다(쿠킹 byte는 지형 TN12가 레벨 패키지 bulk에 둔다).
- **표면 꺼내기**: `ExtractBodyElementSurface`가 heightfield를 받는다(소스는 칸마다 두 삼각형, 구멍 칸 빼기 — 쿠킹 형상은 복원 뒤 `GetTriangles`). 내비 수집(`NavGeometryExport.cpp:340–351`)은 heightfield를 `element.simpleQuery`로 고른다(UE가 단순 형상을 먼저 쓰는 것과 같다). 지형 TNR7의 tile 범위 자르기·수집 방식은 내비 단계다.

## 12.6 원소 종류를 보는 곳

`BodyGeometryKind` switch·판정을 쓰는 곳은 PH13a에서 모두 고친다: `MakeLeafShape`·`baked`(참)·잎 태그(`JoltBodyBuild.cpp:483–552`·`:671–672`·`:706`), 쿠킹 형상 종류 제한(`:462–470`), `QueryKindOf`(`JoltPhysicsSceneQueries.cpp:876–897`), `JoltSharedShapes.cpp:28–30`, `PhysicsElementSurface.cpp:232–251`, `NavGeometryExport.cpp:340–351`, `NavModifierComponent.cpp:81`·`:101`(heightfield는 modifier 볼륨이 아니라 건너뛴다), `BodyGeometryKind.h` 주석·`IsConvexGeometryKind`(볼록 아님).

## 12.7 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| PH13a | `HeightfieldData`·원소 종류·Jolt 칸 구멍 수정·형상 만들기(사상·양자화 범위·256칸 재질 테이블·`ScaledShape`), 질의·시뮬레이션, 12.6절 | PA07(어댑터 9절 — 다른 높이 격자에서 (x, y) ray hit 높이 = UE 삼각 보간, 대각선 포함, 비대칭 격자로 전치 오류를 드러냄), 아래에서 쏜 ray의 hit와 뒤집힌 법선, 길이 있는 sweep의 뒷면 hit, 구멍 칸의 ray·sweep·overlap·접촉(상자가 구멍으로 떨어짐)·삼각형 열거, 구멍 옆 활성 모서리(구멍 가장자리를 미끄러지는 구), `Clone` 뒤 구멍, 비균일·음수 scale(음수에서 칸 대응), N = 2·3·최대, 단위가 아닌 회전·Dynamic·Kinematic 거부, 복잡 전용 원소는 시뮬레이션하지 않음, 입력 오류 |
| PH13b | 칸 재질 → 물리 재질(`TriangleSlotAt`), 표면 꺼내기와 내비 수집 | 칸마다 다른 재질의 hit `physicalMaterial`·접촉 마찰, 범위 밖 번호는 부분 재질, 표면 삼각형 수 = 2 × (구멍 아닌 칸), 내비 수집의 단순·복잡 선택 |
| PH13c | 데이터 바꾸기(12.4절) | 바꾼 뒤 질의 = 새로 만든 형상 질의, 처음 최대 높이보다 높이기, 원소 둘(compound)을 바꾼 뒤 질의, 구멍 없던 형상에 구멍 더하기, 오류와 실패 뒤 그대로 |
| PH13d | 쿠킹(12.5절) — 끝(개정 120, 12.11절) | 쿠킹 → 복원 질의 = 소스 질의(구멍·칸 재질 포함), 형식 불일치 규칙, Release 거부 |

PH13a·PH13b는 지형 TN3의 선행, PH13c는 TN3의 편집 획 충돌 갱신, PH13d는 TN12의 선행이다.

## 12.8 리뷰 반영(개정 117)

리뷰어 1명(높음 3·중간 8·낮음 7)을 모두 반영했다: 부분 갱신을 제자리 수정에서 형상 다시 만들기로(compound 경계·경합), 양자화 범위를 uint16 전체로 고정(갱신 잘림·쿠킹 결정성), 재질 테이블을 늘 256칸, 양면 태그, 쿠킹 복원 재질, 구멍 수정 경로 정리(`WalkHeightField` 한 곳·생성자·`SetHeights`·`Clone`), 허용 오차, Static 전용, switch 목록, 표본 채우기는 Jolt 몫(N = 2만 늘림), 오류 코드 `StaleHandle`, UE 인용 정정.

## 12.10 PH13c 구현(개정 119)

- **코드**: `PhysicsScene::ReplaceHeightfield`(World 공개 API — 주석에 사용 예·오류), `JoltPhysicsScene::ReplaceHeightfield`(부분·원소 찾기 → `CopyParts` → 원소 데이터 바꾸기·쿠킹 떼기 → `ApplyShape(ShapeChange::Deform)` — data 검사·Warning은 `MakeHeightfield`가 처음 만들 때와 같이 한다). `ShapeChange::Deform` 설명을 "질량에 들지 않는 표면 값"(정점·heightfield 표본)으로 넓혔다.
- **시험**(`PhysicsHeightfieldSceneTests.cpp`): 바꾼 뒤 질의 = 새로 만든 body 질의(처음 최대 높이보다 높이기, 구멍 더하기, 표본 수 바꾸기, 되돌리기 — 칸마다 두 삼각형의 hit·높이·법선), 원소 둘(복잡 전용·단순 전용 compound) 하나씩 바꾸기와 다른 원소 그대로, 바꾼 뒤 body scale 변경이 새 데이터를 씀, weld 부분 고르기, 잠든 body를 깨우지 않음·깨우면 더한 구멍으로 떨어짐, 오류(옛·없는 handle·없는 부분 `StaleHandle`, 범위 밖·다른 종류 원소·data 없음·표본 길이·0 높이 단위 `InvalidArgument`)와 실패 뒤 질의 그대로·다시 바꾸기.
- **구현 리뷰 반영**: 리뷰어 1명(막는 문제 없음, 중간 2·낮음 7)을 모두 반영했다 — 칸 재질 바꾸기를 hit 재질로 견줌, 실패 뒤 원소 데이터 그대로를 scale 변경으로 다시 만들어 확인, 탐침을 대각선 밖으로(전치 검출), 오류 시험 주석(쿠킹만 가진 원소는 PH13d), Release는 handle 검사 뒤 늘 `Unsupported`, weld 다시 하기가 바꾼 데이터를 씀·부분 원소 범위 오류 시험, `ApplyShape`의 Deform 갈래에 질량 중심 불변 단언, 이 절.

## 12.9 PH13a·PH13b 구현(개정 118)

- **코드**: `HeightfieldData.h`·`BodyGeometryKind::Heightfield`·`BodyShapeElement::Heightfield`(World), `MakeHeightfield`·`HeightfieldRejection`·`WarnHeightfieldRejected`·Static 검사(`JoltBodyBuild`), `IsTriangleSurface` 시뮬레이션 filter(`JoltPhysicsScene.cpp`), `QueryKindOf`, `AppendHeightfield` 표면 꺼내기(`PhysicsElementSurface.cpp`), 내비 `ExportsElement`·`NavModifierElementBox`, Jolt `HeightFieldShape` Rocks 수정(12.3절)과 `Rocks.patch`·`ThirdParty.json`, `PhysicsLibraryPatch` 2.
- **구현에서 정한 것**: center는 Jolt `mOffset`(삼각형 메시처럼 굽는다 — body scale이 함께 곱한다), 재질 테이블은 형상마다(프로세스 공유 static은 Jolt 수명 객체·할당 잔여 0 검사보다 오래 산다), 회전 검사는 정규화한 값의 벡터 부분(−단위도 단위), 구멍 번호는 구멍이 있을 때만, 쿠킹 heightfield는 PH13d 전까지 body·표면 꺼내기 모두 거부, `GetTrianglesNext` 이어 받기 고침(12.3절 — 시험이 최소 묶음으로 받다가 찾았다).
- **시험**(`PhysicsHeightfieldTests.cpp` — World API, `PhysicsHeightfieldSceneTests.cpp` — Jolt 직접·장면, `NavGeometryExportTests.cpp`): PA07 UE 삼각 보간, 아래에서 쏜 ray·sweep, 구멍 칸 ray·sweep·overlap·낙하, 구멍 네 가장자리 활성 모서리, 거울 scale의 대각선 밖 높이·칸 대응, 비균일 scale, N = 2·3·최대, 복잡 전용 원소는 시뮬레이션하지 않음, 거부(Kinematic·Dynamic·회전·정규화 전 작은 회전·크기·배열 길이·NaN·음수 간격 — −단위 회전은 받음), 표면 꺼내기와 쿠킹 거부, 삼각형 열거(구멍·늘린 표본, 최소 묶음·상자 거르기에서 한 번에 받은 열과 같음), `Clone`·구멍 없는 격자의 빠른 길, 칸 슬롯·hit 재질·접촉 마찰·테이블 밖 번호는 부분 재질, 동적 삼각형 메시 body가 지형과 쌍을 만들지 않음, 내비 단순·복잡 선택.
- **구현 리뷰 반영**: 리뷰어 1명(높음 1·중간 3·낮음 8)을 모두 반영했다 — 메시–heightfield 쌍 assert(filter), `PhysicsLibraryPatch` 2, 빠진 시험(위 목록), 대각선 위였던 거울 탐침, 회전 검사, Static 거부 Warning 형식, `ProjectOntoSurface` 구멍, 구멍 번호 빠른 길, 12.3절 `mOffset` 문장·patch 사유, 표면 꺼내기 쿠킹 거부, `InnerOf` 형식 확인, 주석.

## 12.11 PH13d 구현(개정 120)

- **코드**: 공개 `CookHeightfieldShape`(`PhysicsShapeCook.h` — 주석에 사용 예·오류), `BodyShapeElement::CookedHeightfield`(World — 쿠킹 형상만 가진 원소), `JoltBodyBuild`에서 만들기를 `CreateHeightfield`·`FillHeightfieldMaterials`로 떼어 body·쿠킹이 같이 쓰고 데이터 검사를 `HeightfieldDataRejection`으로 나눴다(원소 칸 — 데이터 없음·회전 — 은 `HeightfieldRejection`에 남는다). `MakeHeightfield`는 다른 쿠킹 원소처럼 `DecideCooked`(형식 불일치 Warning은 쿠킹 형상마다 장면에서 한 번 — 캐시 마커)로 복원·소스·거부를 고르고, 복원 형상도 캐시에 넣지 않는다(지형 형상은 body마다 하나). `MakeLeafShape`의 쿠킹 형상 종류 제한에 Heightfield를 더했다. `RestoreCookedShape`는 heightfield subtype이면 복원 뒤 256칸 슬롯 재질 테이블을 단다(heightfield 쿠킹 형상의 `materialSlots`는 비어야 한다 — 있으면 `CorruptData`). 표면 꺼내기는 쿠킹 형상이 있으면 같은 판정으로 복원한 형상의 삼각형을 받는다(`AppendCookedHeightfield` — 형식이 다르면 개발 구성은 소스 표본).
- **구현에서 정한 것**: 쿠킹 형상은 원소 공간 원점이다(쿠킹 원소는 center 0 — 지형 충돌 원소는 이미 center 0이다, `TerrainCollisionComponent::BuildBodyGeometry`). 쿠킹은 받는 쪽의 옛 `materialSlots`를 비운다. margin 설정이 달라도 쿠킹 byte는 같다(heightfield는 radius가 없다). 데이터 바꾸기(12.4절)는 그대로다 — 쿠킹 형상만 가진 원소는 `InvalidArgument`, 소스를 함께 가진 원소는 쿠킹 형상을 뗀다.
- **소스를 바꾸는 쪽의 규칙(구현 리뷰)**: 소스와 쿠킹 형상을 함께 가진 원소는 형식만 맞으면 쿠킹 형상을 복원하고 소스와 같은지는 보지 않는다(메시·hull과 같은 계약). 그래서 소스 높이·칸 재질을 바꾸는 쪽은 그 원소의 `cooked`를 떼야 한다 — `ReplaceHeightfield`는 이미 뗀다(12.4절). body를 다시 만드는 경로에서 옛 `cooked`를 그대로 붙이면 낡은 충돌이 Warning 없이 쓰인다(지형 TN12가 쿠킹을 다시 하거나 떼는 쪽이다). 함께 고친 기존 결함: `CookConvexShape`도 받는 쪽 슬롯 테이블을 비운다(메시를 구웠던 `CookedShape`를 다시 써도 hull 복원이 CorruptData가 되지 않는다). 시험 보강: 표본 2 격자·구멍 없는 격자·칸 재질이 빈 격자의 쿠킹 표면·hit = 소스, 처음부터 비균일·거울 scale로 만든 body(`PhysicsHeightfieldCook_Variants`).
- **시험**(`PhysicsHeightfieldCookTests.cpp`): 쿠킹 결정성·형식·margin 무관 byte·슬롯 테이블 비움·입력 거부, 쿠킹 형상만 가진 원소와 소스를 함께 가진 원소의 복원 질의 = 기대 값(높이·위쪽 법선·구멍·칸 슬롯 재질)·개발 구성은 소스 지형과 hit가 같음·scale 변경으로 다시 만들기·Dynamic 거부, 형식 필드마다 불일치 규칙(margin 칸은 복원, Warning 한 번, 대체 지형 = 소스)·장면 margin이 달라도 복원, 손상·잘림·hull byte·슬롯 테이블·변환 거부와 Warning 수, 데이터 바꾸기, 표면 삼각형 수·무게 중심·위쪽 앞면이 소스와 같음·불일치 대체·거부. 표면 꺼내기 시험(`PhysicsHeightfieldTests.cpp`)의 쿠킹 거부 확인을 "형식이 다른 쿠킹 형상만 가진 원소는 `Unsupported`"로 바꿨다.

## 12.12 모서리를 지나는 ray(개정 124)

지형 구멍 장면(지형 14.7.4절)의 판정이 찾은 결함이다. 두 삼각형이 나눠 갖는 모서리를 정확히 지나는 ray가 둘 다 비껴가 표면 아래로 빠졌다. 칸 가운데는 늘 칸 대각선 위라서, 칸 가운데를 겨눈 ray 1,350개 가운데 24개가 지형을 빠져나갔다. 격자에 맞춰 놓은 점에서 쏘는 질의(배치, AI 격자, 편집 도구)는 이 자리를 자주 지난다. 메시 안쪽 모서리도 같다.

- **원인.** Jolt `RayTriangle`과 `RayTriangle4`는 삼각형마다 첫 꼭짓점을 기준으로 안쪽인지 잰다. 같은 모서리도 삼각형마다 계산 순서가 달라 반올림이 다르고, 둘 다 아주 조금 음수가 될 수 있다. 임의의 모서리를 지나는 ray로 재면 7~15%가 빠져나간다.
- **고침(Rocks 수정, `Rocks.patch`).** 안쪽 판정에 그 값의 반올림 오차만큼 여유를 준다. 여유는 곱의 절댓값 합에 `8 × FLT_EPSILON`을 곱한 것이라, 삼각형이 반올림 잡음보다 더 커지지 않는다. 크기 10 cm~10 m, 거리 1 m~1 km, 원점에서 200 m 떨어진 자리까지 360만 개를 재서 빠져나간 것이 없다.
- 질의만 바뀐다. 쿠킹한 형상은 그대로라 `PhysicsLibraryPatch`를 올리지 않는다.
- **시험.** `PhysicsHeightfield_RaysHitSharedEdges`(대각선, 가로와 세로 칸 경계), `PhysicsTriangleMesh_RaysHitSharedEdges`.
