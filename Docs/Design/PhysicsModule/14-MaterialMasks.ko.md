# 14장. 물리 재질 마스크(PH15)

상위: [물리 모듈](README.ko.md). 머티리얼 하나를 쓰는 표면을 그림의 색으로 나눠 물리 재질을 여러 개 주는 기능이다(UE `UPhysicalMaterialMask`). 삼각형별 재질은 [7.1.32절](07e-StageDetailsPH7.ko.md)이다.

예: 벽 머티리얼 하나에 벽돌과 줄눈이 그려져 있다. 마스크에서 벽돌은 빨강, 줄눈은 초록이다. 총알의 line trace가 줄눈에 맞으면 hit의 물리 재질은 초록 칸의 재질이다.

UE 근거의 약어: PM은 `Engine/Private/PhysicsEngine/PhysicalMaterialMask.cpp`, PI는 `Engine/Private/PhysicsEngine/Experimental/PhysInterface_Chaos.cpp`, BI는 `BodyInstance.cpp`, BS는 `BodySetup.cpp`, SM은 `StaticMesh.cpp`다.

## 14.1 UE의 동작

1. **에셋.** 마스크 그림, UV 채널, X·Y 주소 방식이다. 색 여덟 개(빨강, 초록, 파랑, 청록, 자홍, 노랑, 흰색, 검정)를 안다.
2. **머티리얼.** `PhysMaterialMask` 하나와 색마다의 물리 재질 `PhysicalMaterialMap[8]`이다. 인스턴스는 부모로 내려가지 않고 자기 값만 쓴다.
3. **질의에만 쓴다.** complex 삼각형에 맞은 질의의 hit 재질만 마스크로 고른다(PI 98–173행). 시뮬레이션 접촉의 마찰·반발은 삼각형의 재질 그대로다.
4. **조건.** 메시의 `bSupportPhysicalMaterialMasks`가 켜져 있어야 충돌 데이터에 UV가 들어간다(SM 9310행). body나 컴포넌트에 물리 재질 override가 있으면 마스크를 쓰지 않는다(BI 3301–3315행).
5. **찾기.** 맞은 점의 무게중심 좌표로 UV를 구하고, 그 텍셀의 색 칸에 있는 재질을 돌려준다. 색을 모르거나 칸이 비면 삼각형의 재질이다.

## 14.2 결정

- **PMD-M1 마스크는 텍셀마다의 색 번호로 저장한다.** 그림은 임포트할 때 한 번 읽는다. 에셋에는 텍스처가 없고, 다시 임포트할 파일의 기록만 남는다. 쿠킹 결과도 같은 데이터다. UE는 에디터에서만 색 번호를 만들어(PM `GenerateMaskData`의 `WITH_EDITOR`) 패키지한 게임에는 마스크가 비어 있다.
- **PMD-M2 UV는 삼각형 모서리마다 저장한다.** Jolt가 맞은 삼각형의 꼭짓점을 처음 차례대로 돌려주므로 위치와 index를 따로 둘 필요가 없다. 거울상 배율이면 Jolt가 둘째와 셋째를 바꿔 주므로 UV도 바꿔 읽는다. 몸의 transform과 weld 상대 transform을 되짚지 않아도 된다.
- **PMD-M3 장면이 읽는 것은 만든 뒤 바뀌지 않는 값이다.** 마스크, UV, 재질 표를 `SharedPtr<const …>`로 나눠 쥔다. 작업 스레드의 질의도 잠금 없이 읽는다.
- **PMD-M4 시뮬레이션 접촉에는 쓰지 않는다**(UE와 같다). 접촉마다 텍셀을 읽으면 비용이 크고, 합친 manifold에는 대표 점 하나의 재질만 있다.

## 14.3 값 타입(Collision)

```cpp
// 마스크의 색이다(UE EPhysicalMaterialMaskColor — 번호가 같다).
enum class MaterialMaskColor : uint8 { Red, Green, Blue, Cyan, Magenta, Yellow, White, Black };
inline constexpr usize MaterialMaskColorCount = 8;
// 여덟 색이 아닌 텍셀이다.
inline constexpr uint8 MaterialMaskNoColor = 0xF;

// UV가 [0, 1] 밖일 때의 규칙이다(UE TextureAddress의 셋).
enum class MaterialMaskAddress : uint8 { Wrap, Clamp, Mirror };

// 텍셀마다 색 번호 4 bit다. 한 행은 (width + 1) / 2 byte이고 낮은 4 bit가 왼쪽 텍셀이다.
struct MaterialMaskData {
    uint32 width, height;
    uint32 uvChannel;
    MaterialMaskAddress addressX, addressY;
    Array<uint8> cells;

    uint8 ColorAt(double u, double v) const noexcept;
};
```

`ColorAt`의 규칙이다. (0, 0)은 그림의 왼쪽 위 텍셀이다.

- 유한하지 않은 좌표와 빈 마스크는 `MaterialMaskNoColor`다.
- Clamp의 1.0과 반올림으로 폭에 닿은 좌표는 마지막 텍셀이다. UE는 다음 행의 첫 텍셀을 읽는다.
- Mirror는 음수에서도 거울상이다. UE는 음수면 찾지 못한다.

## 14.4 에셋(PhysicsAssets)

`PhysicalMaterialMask`의 필드다.

| 필드 | 뜻 |
|---|---|
| `uvChannel` | 읽을 메시 UV 채널이다. 0–7 |
| `addressX`, `addressY` | 주소 방식이다. 기본 Wrap. 화면 이름은 "X-axis Tiling Method", "Y-axis Tiling Method" |
| `width`, `height` | 그림의 크기다. 읽기 전용. 0이면 아직 그림이 없다 |
| `cells` | 색 번호의 bulk다. 압축한다(색이 넓게 이어져 잘 준다) |

- 한 변의 상한은 8192다. 넘으면 임포트가 실패한다.
- `Validate`는 채널, 주소 방식, 크기와 bulk 길이, 번호(0–7과 15)를 본다. 채널과 주소 방식이 범위를 벗어나면 InvalidArgument, 크기·길이·번호가 어긋나면 CorruptData다.
- `MakeMaskData`가 `SharedPtr<const MaterialMaskData>`를 만든다. 그림이 없으면 null이다.

## 14.5 그림 읽기(MeshTools)

`BuildMaterialMask(image, out)`가 디코딩한 그림을 색 번호로 바꾼다.

- 파일은 ImageCodec이 읽는 PNG·JPG·BMP·TGA다. UE는 PNG와 JPG만 읽는다. 알파는 보지 않는다.
- 채널마다 차이가 10보다 작으면 그 색이다(UE `Tolerance`). 16 bit 채널은 8 bit로 줄여 견준다. UE는 낮은 byte만 남겨 16 bit 그림이 틀리게 읽힌다.
- 폭은 8의 배수가 아니어도 된다. UE는 멈춘다.
- 여덟 색이 아닌 텍셀의 수를 돌려준다. 있으면 임포트가 Warning으로 알린다. JPG의 경계나 필터를 거친 그림에서 생긴다.

## 14.6 메시의 UV

1. `StaticMesh::supportPhysicalMaterialMasks`(기본 거짓, General Settings의 고급 칸)를 둔다. 충돌 데이터가 커지므로 쓰는 메시만 켠다.
2. `ExtractStaticMeshCollisionTriangles`에 선택 출력 `cornerUvs`를 더한다. 삼각형 순서와 모서리 순서는 `indices`와 같다(v0·v1을 바꾼 차례). 값은 채널마다 이어 둔다.

   ```cpp
   // 삼각형 메시 원소의 모서리 UV다. 채널 c, 삼각형 t, 모서리 k는 [(c × 삼각형 수 + t) × 3 + k]다.
   struct TriangleUvData { uint32 triangleCount; uint32 channelCount; Array<Vec2> uvs; };
   ```
3. **쿠킹**은 `StaticMeshCookedCollision::triangleUvs`(bulk)와 채널 수를 싣는다. 켠 메시만이다. `complexCollisionMesh`가 있으면 그 메시의 UV다. 너겟 머리와 처리기의 판을 올린다.
4. **로드**는 `BodyShapeElement::triangleUvs`(`SharedPtr<const TriangleUvData>`)로 붙인다. 개발 구성의 원본 삼각형과 Release의 쿠킹 형상이 같은 값을 쓴다. 공유 형상 키에는 넣지 않는다. 형상이 아니라 부분이 쥔다.
5. **스플라인 메시**는 거울상으로 휘는 구간에서 삼각형의 두 모서리를 바꾸므로(`BendTriangleMesh`) UV를 그대로 쓰면 어긋난다. `FindMirroredTriangles`가 그 삼각형의 번호를 찾고 `BendTriangleUvs`가 UV의 두 모서리를 바꾼다. 뒤집힌 삼각형이 없으면 메시의 UV를 나눠 쓴다. 배포 빌드에는 소스 삼각형이 없으므로 쿠킹한 행(`SplineMeshCookedCollision`)이 번호를 싣는다(EngineRuntime 46.6절).
6. 인스턴스 메시는 메시의 UV를 그대로 쓴다. 스킨 메시의 삼각형 충돌, 절차 메시, 지형에는 없다(UE도 마스크를 쓰지 않는다).
7. UV를 둘지는 그 메시의 `supportPhysicalMaterialMasks`가 정한다. 물리 설정 `supportUvFromHitResults`(14.11절)를 켜면 모든 메시에 둔다. `complexCollisionMesh`의 설정은 보지 않는다. UE는 대상 메시의 설정(또는 프로젝트의 `bSupportUVFromHitResults`)이 UV를 정하고 body의 표지는 자기 메시가 정하므로, 둘 다 켜야 마스크가 동작한다(SM 9267·9310·9542행). Rocks는 쓰는 메시에서만 켜면 된다.
8. 쿠킹한 UV의 길이가 채널과 삼각형으로 나뉘지 않거나, 소스 삼각형이 있는 구성에서 삼각형 수가 다르면 손상이다. 메시를 로드하지 않고 Warning을 남긴다.
9. 다른 메시의 삼각형으로 구운 형상에는 `StaticMeshCookedCollision::trianglesFromOtherMesh`가 있다. 이때 자기 렌더 LOD는 그 형상의 소스가 아니므로 개발 구성도 LOD 삼각형을 읽지 않는다. 배포 구성과 같은 동작이다. 쿠킹한 행이 없는 스플라인 메시는 이런 메시의 삼각형 충돌을 휠 수 없고, Warning을 남긴다.

## 14.7 머티리얼

- `Material`과 `MaterialInstance`의 `physicalMaterialMask`를 `ObjectRef<PhysicalMaterialMask>`로, `physicalMaterialMap`을 `MaskPhysicalMaterials`로 바꾼다. 색 이름의 필드 여덟(`ObjectRef<PhysicalMaterial>`)을 가진 struct다. 고정 배열은 편집 화면이 칸 번호만 보여 준다. UE는 배열 크기로 쓴 enum의 이름을 보여 준다. hard 참조라 메시와 함께 올라온다(물리 재질과 같은 까닭 — 7.1.32절). 인스턴스 창에는 두 칸이 없다(UE와 같다).
- `MaterialPrerequisiteCheck`에서 두 항목을 뺀다. `renderTracePhysicalMaterials`는 이때 남았고, MaterialSystem 21.5절이 참조 테이블로 바꿨다.
- `ResolveMaterialPhysicalMask(registry, access, material) → Result<MaterialPhysicalMask>`를 더한다. 결과는 마스크와 재질 여덟의 handle이다. 받은 머티리얼 하나만 보고 부모로 내려가지 않는다(UE).
- 마스크만 있고 재질 칸이 모두 비면 마스크가 없는 것과 같다. 셰이더 번역 키에는 들어가지 않는다.

## 14.8 부분의 마스크 표와 찾기

1. **표.** 삼각형 재질 표와 짝이다. 머티리얼 슬롯마다 `SharedPtr<const TriangleMaterialMask>` 하나이고, null이면 마스크가 없는 슬롯이다.

   ```cpp
   // 머티리얼 하나의 마스크와 색마다의 재질 값이다. 만든 뒤 바꾸지 않는다.
   struct TriangleMaterialMask {
       SharedPtr<const MaterialMaskData> mask;
       BodyMaterial materials[MaterialMaskColorCount];
       uint8 present;   // 재질이 있는 색 칸의 bit
   };
   ```

   - 컴포넌트는 `PrimitiveComponent::BuildTriangleMasks`로 표를 만든다. 정적 메시 계열만 채운다. body를 만들 때, weld할 때, 재질이 바뀔 때 삼각형 재질 표와 함께 보낸다(`BodyCreateDesc::triangleMasks`, `BodyWeldDesc::triangleMasks`, `PhysicsScene::SetBodyTriangleMasks`).
   - 재질 override가 있으면 두 표가 모두 비므로 UE의 조건 4가 저절로 지켜진다. 어느 슬롯에도 마스크가 없으면 마스크 표는 빈다.
   - 메시 슬롯의 값은 `StaticMeshLoadInfo::slotMasks`가, override 머티리얼의 값은 머티리얼 준비 통지가 준다.
   - 텍셀은 마스크 에셋마다 한 벌이다. `ComponentAssetLoader`의 객체 공유 값으로 메시와 컴포넌트가 나눠 쥔다. 에셋의 필드나 bulk가 바뀌었으면 다시 읽어 공유 값을 바꾼다. 앞의 값은 가진 쪽이 다시 읽을 때까지만 남는다.
   - 실행 중에 만든 머티리얼 인스턴스를 슬롯에 넣어도 마스크는 그 슬롯의 override 머티리얼 에셋이나 메시 슬롯의 것이다. UE의 MID에는 마스크가 없어, 색만 바꾸려고 MID를 만들어도 마스크가 꺼진다.
   - 색 칸의 물리 재질을 읽지 못하면 Warning을 남기고 그 칸을 빈 칸으로 둔다. 마스크를 읽지 못하면 Warning을 남기고 그 슬롯은 마스크 없이 쓴다.
2. **찾기**(`FillHitDetails`). `returnPhysicalMaterial`이고, 맞은 부분에 마스크 표가 있고, 맞은 원소에 UV가 있을 때만 한다.
   1. 삼각형 슬롯과 삼각형 번호를 구한다. 그 슬롯에 마스크가 없으면 끝낸다.
   2. Jolt에서 맞은 점을 기준으로 한 월드 삼각형을 읽는다. 큰 좌표에서도 정밀도가 남는다.
   3. 무게중심 좌표로 UV를 섞는다. 넓이가 없는 삼각형이면 끝낸다. 맞은 점은 반올림으로 삼각형을 조금 벗어날 수 있으므로 좌표를 0 이상으로 자르고 합이 1이 되게 한다. 자르지 않으면 UV가 1인 가장자리에서 그림의 반대쪽 텍셀을 읽을 수 있다.
   4. 색 칸에 재질이 있으면 그 재질이 hit의 `physicalMaterial`과 `surfaceType`이다.
   - "끝낸다"는 삼각형의 재질을 쓴다는 뜻이다.
3. sweep은 닿은 점(`impactPoint`)으로 찾는다. 시작부터 겹친 sweep은 가장 깊이 겹친 접촉점이다. UE도 같다(`ConvertOverlappedShapeToImpactHit`). 그래서 발밑을 재는 구가 바닥에 조금 겹쳐 시작해도 재질이 바뀌지 않는다.
4. **경고.** 삼각형 충돌이 있는 메시의 슬롯이 마스크를 쓰는데 메시에 UV가 없거나 마스크의 UV 채널이 없으면 Warning(`PhysicalMaterialMaskUnusable`)을 남긴다. 무엇을 켜야 하는지 적는다. 메시 슬롯은 메시를 로드할 때 한 번, override 머티리얼은 쓸 수 없는 마스크와 메시의 짝이 바뀔 때마다 한 번이다. UE는 조용히 삼각형의 재질을 쓴다.
5. UE는 모르는 색(15)에 슬롯 번호 × 8을 더해 다음 슬롯의 칸을 읽을 수 있다(PI 151행). Rocks는 읽지 않는다.

## 14.9 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| PH15a | 값 타입과 `ColorAt`, 에셋과 검증, 그림 읽기(14.3–14.5절) | 없음 |
| PH15b | 메시 필드, UV 꺼내기·쿠킹·로드(14.6절) | 없음 |
| PH15c | 머티리얼 필드와 해석(14.7절) | PH15a. Materials 세션에 알린다 |
| PH15d | 표와 찾기, 경고(14.8절) | PH15a–c |
| PH15e | UV를 돌려주는 `FindCollisionUv`와 물리 설정(UE `bSupportUVFromHitResults`, `UGameplayStatics::FindCollisionUV` — 14.11절) | PH15b |
| PH15f | 에디터: 임포트·재임포트, 새 에셋 메뉴, 썸네일(14.12절). 정적 메시 창의 Physical Material Masks 보기는 MeshEditor MX8h가 한다 | PH15a. 보기는 렌더러가 먼저다 |
| PH15g | Unreal 교환: 마스크 에셋과 머티리얼의 두 칸, 메시의 표지(UnrealExchange 19장) | PH15c |
| PH15h | 편집 메시(`DynamicMeshComponent`)의 hit UV(14.11절 1, DynamicMesh 6.5절) | PH15e |

## 14.10 시험

- **값**: 색마다의 텍셀, 홀수 폭, 주소 방식 셋의 안·밖·음수·1.0, NaN·무한, 빈 마스크.
- **그림**: 여덟 색과 허용 차의 경계(9와 10), 16 bit, 모르는 색의 수, 8의 배수가 아닌 폭, 상한 넘음, 할당 실패.
- **에셋**: 저장과 다시 읽기, 길이가 다른 bulk, 틀린 번호, 그림이 없는 에셋.
- **메시**: UV의 차례가 삼각형의 차례와 같음, 충돌을 끈 섹션 빼기, 채널 여럿, 끈 메시에는 없음, 쿠킹과 원본의 값이 같음, 손상된 길이, 복잡 충돌 메시, 서버 프로파일, 거울상으로 휜 스플라인 메시(소스와 쿠킹한 행).
- **머티리얼**: 마스크와 칸 읽기, 인스턴스는 부모를 보지 않음, 빈 칸.
- **장면**: 사각형 하나에 색 넷을 칠하고 칸마다 line trace. 회전·균일하지 않은 배율·거울상 배율, 원점에서 먼 곳, weld 자식, compound, 인스턴스 메시. 모르는 색과 빈 칸은 삼각형의 재질. override가 있으면 마스크를 쓰지 않음. 접촉의 마찰은 그대로. `returnPhysicalMaterial`이 꺼지면 읽지 않음. 쿠킹 형상만 있는 원소도 같음. 경고는 한 번.
- **임포트**: 설정(UV 채널·주소 방식)이 남음, 모르는 색의 경고와 수, 읽지 못하는 파일, 상한 넘음, 할당 실패. 빈 마스크의 첫 임포트와 재임포트(AssetSystem 7.1절 32의 시험). 에셋 서비스로 임포트, 재임포트, 빈 마스크 채우기, 실패한 재임포트가 파일을 그대로 두는 것(`PhysicalMaterialMaskService_*`).
- **썸네일**: 여덟 색의 자리, 모르는 텍셀, 가로로 긴 그림의 비율, 그림이 없는 에셋, 로드한 패키지의 텍셀로 그리는 일감, 크기와 길이가 다른 텍셀.
- **hit의 UV**: 회전·배율·거울상 배율·먼 원점, weld 자식, 쿠킹 형상만 있는 원소, sweep, 채널 둘. 설정을 켜고 끈 쿠킹과 절차 메시. 오류 셋(14.11절 3). 편집 메시는 DynamicMesh 6.7절이 정한다.

## 14.11 hit의 UV

맞은 자리의 메시 UV를 게임 코드가 쓴다. 예: 벽을 쏘면 그 자리의 UV로 페인트 텍스처에 자국을 그린다.

1. **설정.** `PhysicsSettings::supportUvFromHitResults`(기본 거짓, Optimization 칸)를 켜면 삼각형 충돌이 있는 모든 메시가 UV를 둔다.
   - 정적 메시는 쿠킹할 때 읽는다. 값은 쿠킹 키에 들므로 바꾸면 정적 메시를 다시 쿠킹한다. 쿠킹한 충돌이 없는 메시의 삼각형을 실행 중에 읽을 때는 메시의 표지만 본다.
   - 절차 메시는 충돌을 만들 때 읽는다. UE처럼 UV 채널 0만 둔다. `UpdateMeshSection`은 정점만 보내므로 UV를 바꿔도 충돌의 UV는 그대로다(UE와 같다). 설정을 실행 중에 바꾸면 다음에 만드는 충돌부터 쓴다.
   - 편집 메시(`DynamicMeshComponent`)는 UV 층을 모두 둔다. UV만 고쳐도 충돌의 UV가 따라온다. 컴포넌트마다 끌 수 있다(`disableUvHitResults` — UE `bDisableMeshUVHitResults`, DynamicMesh 6.5절).
   - `supportPhysicalMaterialMasks`를 켠 메시는 설정이 꺼져 있어도 UV가 있으므로 찾을 수 있다. UE는 설정이 꺼져 있으면 늘 실패한다.
   - 설정으로 UV를 둔 메시에서는 메시의 표지를 켜지 않아도 마스크가 동작한다.
2. **찾기.** `FindCollisionUv(world, hit, channel)`이다. 질의는 `traceComplex`와 `returnFaceIndex`를 켠다.
   - 질의가 `HitResult::body`와 `HitResult::triangleWeights`(맞은 삼각형 안의 자리)를 채운다. 자리는 14.8절 2와 같은 계산이다. 맞은 원소에 UV가 있을 때만 계산하므로 설정을 켜지 않은 프로젝트의 질의는 느려지지 않는다.
   - UE는 `Hit.Location`을 지금의 컴포넌트 자세로 되돌려 자리를 다시 계산한다. 그래서 컴포넌트가 움직인 뒤에는 다른 자리의 UV가 나오고, sweep은 형상 중심을 삼각형에 내린 자리의 UV이고, weld한 body와 인스턴스 메시에서는 자세가 맞지 않는다. Rocks는 질의할 때의 닿은 점을 쓴다.
   - body의 형상이 바뀐 뒤에는 원소와 삼각형 번호가 다른 것을 가리킬 수 있다. 질의한 프레임에 부른다.
3. **오류.** 맞은 자리를 모르면(번호를 청하지 않은 질의, 상자 같은 형상, 접촉 hit, 넓이가 없는 삼각형, 질의한 때에 UV가 없던 메시, 스크립트를 지나 온 hit) `InvalidArgument`, body가 없어졌으면 `StaleHandle`, 메시에 그 채널의 UV가 없으면 `NotFound`다. UE는 이유 없이 거짓이다.
4. Sparks의 `Raycast`는 삼각형 번호를 청하지 않는다. Sparks에서 쓰는 이름은 질의 인자를 여는 단계에서 정한다.

## 14.12 에디터

UE와 같은 순서로 쓴다. 새 에셋 메뉴로 빈 마스크를 만들고, 에셋 메뉴의 Import로 그림을 넣는다. 그림을 고친 뒤에는 Reimport를 부른다.

1. **만들기.** 에셋 종류 "Physical Material Mask"는 Physics 묶음에 있고 새 에셋 메뉴에 나온다(RocksStrata 33.12절 13). "Physical Material"도 같은 방법으로 만든다. 열면 일반 에셋 창이다.
2. **임포터** `PhysicalMaterialMaskImporter`(MeshTools, 이름 `physical_material_mask`)가 파일 하나를 14.5절대로 읽는다.
   - 그림의 자료(`width`·`height`·`cells`)만 쓴다. UV 채널과 주소 방식은 에셋에 있던 값이 남는다.
   - 기본 확장자가 없다. PNG를 놓으면 여전히 텍스처가 된다. 명령줄에서 새로 만들 때는 `asset-import --importer=physical_material_mask`다.
   - 빈 마스크를 채울 수 있는 임포터다(`fillsExistingAsset` — AssetSystem 7.1절 32).
   - 여덟 색이 아닌 텍셀이 있으면 Warning `UnknownMaskColors`(값 = 텍셀 수)다. 임포트는 성공한다.
   - 읽지 못하는 그림은 디코더의 진단, 한 변이 상한을 넘거나 지원하지 않는 픽셀 형식이면 `InvalidSource`다.
3. **메뉴.** 그림을 한 번도 임포트하지 않은 마스크에는 "Import..."가 켜지고, 임포트한 뒤에는 "Reimport"와 "Reimport with New File..."가 켜진다(RocksStrata 23.5절 7). UE는 Import 항목을 늘 둔다. Rocks에서 다시 고르는 일은 "Reimport with New File..."이 맡는다.
4. **썸네일.** 색 번호를 그 색으로 그린다. 비율을 지키고, 줄일 때는 픽셀마다 텍셀을 4×4까지 평균한다. 여덟 색이 아닌 텍셀은 어두운 회색이다. 그림이 없으면 종류 아이콘이 보인다(RocksStrata 52.4절 17).
