# 15. 스킨 메시에서 Physics Asset 만들기 (PH17)

스킨 메시의 본마다 충돌 형상을 맞추고 부모 본과 관절로 잇는다. 예: 사람 메시를 고르고 기본 설정으로 만들면 골반, 척추, 팔다리에 캡슐이 생기고 손가락은 손의 캡슐에 합쳐진다. 그 에셋을 메시에 걸면 바로 래그돌로 쓸 수 있다.

UE 5.8.4 `FPhysicsAssetUtils::CreateFromSkeletalMesh`(`Developer/PhysicsUtilities/Private/PhysicsAssetUtils.cpp`), `FSkinnedBoneTriangleCache`, `FMeshUtilitiesEngine::CalcBoneVertInfos`, `UPhysicsAssetFactory`에서 확인한 것이다. 에셋의 모양은 [9.3절](09-Ragdoll/09.03-PhysicsAsset.ko.md)이다.

## 15.1 범위

- 만든다: 새 에셋을 채우는 계산, 결과를 에셋에 쓰기, 메시에 걸기. 화면과 명령이 같은 함수를 쓴다.
- 하지 않는다: 메뉴, 설정 창, 메시 고르기, 에셋 편집기. 메뉴와 고르기는 콘텐츠 브라우저 쪽이 이 함수를 불러 잇는다.
- 형상에서 빼는 것: Level Set, Skinned Level Set, ML Level Set, Skinned Triangle Mesh. 우리 단순 충돌에 그 형상이 없다(9.3절과 같은 까닭).

## 15.2 설정

`PhysicsAssetBuildSettings`(리플렉션 struct)다. 설정 창은 Inspector로 이것을 그대로 보인다. 이름, 차례, 묶음은 UE `FPhysAssetCreateParams`와 같다.

| 필드 | 화면 이름 | 기본 | 묶음 |
|---|---|---|---|
| `minBoneSize` | Min Bone Size | 20 cm | Body Creation |
| `minWeldSize` | Min Weld Size | 0.0001 cm | Body Creation, 고급 |
| `shape` | Primitive Type | Capsule | Body Creation |
| `vertexWeighting` | Vertex Weighting Type | Dominant Weight | Body Creation |
| `alwaysUseVertices` | Always Use Vertices | 켬 | Body Creation |
| `includeChildBones` | Include Child Bones | 켬 | Body Creation |
| `autoOrientToBone` | Auto Orient to Bone | 켬 | Body Creation |
| `createConstraints` | Create Constraints | 켬 | Constraint Creation |
| `walkPastSmallBones` | Walk Past Small Bones | 켬 | Body Creation |
| `createBodyForAllBones` | Create Body for All Bones | 끔 | Body Creation |
| `disableCollisionsByDefault` | Disable Collisions by Default | 켬 | Body Creation |
| `angularMotion` | Angular Constraint Mode | Limited | Constraint Creation. `createConstraints`가 켜졌을 때만 고친다 |
| `lodIndex` | LOD Index | 0 | Body Creation |
| `hullCount` | Hull Count | 4 | Body Creation, 고급, 1–64. Multi Convex Hull에서만 보인다 |
| `maxHullVertices` | Max Hull Verts | 16 | Body Creation, 고급, 6–32. convex 둘에서만 보인다 |

`PhysicsAssetBodyShape`는 Box, Capsule, Sphere, Tapered Capsule (Cloth Only), Single Convex Hull, Multi Convex Hull이다. `PhysicsAssetVertexWeighting`은 Any Weight, Dominant Weight다.

`walkPastSmallBones`는 UE에서도 만들 때 읽는 곳이 없다. 화면을 맞추려고 두고, 설명에 지금은 결과를 바꾸지 않는다고 적는다(PMD41).

UE는 창을 닫은 뒤 설정을 남기고 LOD만 0으로 돌린다. 남기는 것은 창의 몫이다.

## 15.3 본마다의 정점

정점의 자리는 기준 자세의 것이고, 본 공간으로 옮겨 쓴다. 본의 기준 자세에 배율이 있으면 그것도 푼다(역바인드 행렬).

- **크기를 재는 정점.** Dominant는 가중치가 가장 큰 본 하나(같으면 먼저 적힌 것), Any는 가중치가 0보다 큰 본 모두에 넣는다.
- **형상을 맞추는 정점.** `alwaysUseVertices`이거나 convex면 삼각형에서 모은다. 한 꼭짓점이라도 그 본에 드는 삼각형의 세 꼭짓점을 모두 넣는다. 이때 Dominant는 가장 큰 값과 같은 본 모두다. 같은 정점은 본마다 한 번만 넣는다.
- `includeChildBones`면 body가 생기지 않는 자손 본의 것도 이어 붙인다. 본끼리 겹치는 정점은 그대로 겹친다(UE와 같다. 축을 구할 때 무게가 된다). 자손으로 내려가다 body를 만들기로 고른 본을 만나면 멈춘다. 고른 본의 convex가 나중에 실패해도 그 본의 정점이 조상에 들어가지 않는다.
- 삼각형에서 모은 정점이 없으면 크기를 잰 정점(합친 본의 것 포함)을 쓴다. 그것도 없으면(`createBodyForAllBones`, 강제로 만든 뿌리) 본의 원점에 반길이 0.5 cm인 형상을 만든다. convex는 만들지 않는다.
- 영향이 없는 정점과 가중치 속성이 없는 메시의 정점은 모두 뿌리 본의 것이다. 쿠킹이 그렇게 그린다.

원본의 정점은 쪼개지기 전의 것이다. UE는 UV와 법선의 이음새에서 쪼개진 렌더 정점을 쓰므로 축과 중심이 아주 조금 다를 수 있다.

**LOD.** UE의 삼각형 캐시는 `LodIndex`와 상관없이 늘 LOD 0을 읽는다. 크기는 고른 LOD로 재므로 둘이 어긋난다. 우리는 둘 다 고른 LOD를 쓴다(PMD42). 번호가 범위 밖이면 UE와 같이 0이다. 읽는 메시는 쿠킹과 같이 고른다: 생성 LOD에 구운 원본이 있으면 그것, 생성 LOD가 아니면 원본. 둘 다 아니면(쿠킹 때 줄여 만드는 LOD) 그보다 앞의 읽을 수 있는 LOD다. 그 LOD에서 빼는 본(`bonesToRemove`와 그 자손)의 영향은 남은 가장 가까운 조상의 것이다.

**단위.** 본 공간의 길이는 기준 자세에 배율이 쌓여 있으면 cm가 아니다. 예: 미터로 만든 파일에서 온 뼈대는 뿌리 배율이 100이라, 키 180 cm인 사람의 본 공간 크기가 1.8이다. UE는 이 값을 cm 설정과 그대로 견주어 body를 하나도 만들지 못한다. 우리는 본마다 길이 배수 k(기준 자세의 컴포넌트 공간 배율 행렬식의 절댓값의 세제곱근)를 곱해 cm로 잰다(PMD44). 배율이 1이면 UE와 결과가 같다. k가 0이거나 유한하지 않은 본은 정점과 body를 갖지 않는다(`skippedBones`).

## 15.4 body를 만들 본

본의 크기는 그 본의 정점을 감싸는 상자(본 공간)의 반대각선 길이 × k다.

1. 본을 뒤에서부터 본다. 크기에 자식에서 넘어온 크기를 더한 값이 `minWeldSize` 이상이고 `minBoneSize`보다 작으면 부모에 합친다. 크기를 부모에 더하고, 정점과 이미 합쳐진 본도 부모 공간으로 옮겨 넘긴다. 뿌리 본은 합칠 곳이 없어 그대로 둔다.
2. 더한 크기가 `minBoneSize`보다 큰 본을 고른다. `createBodyForAllBones`면 모든 본이다.
3. 뿌리를 고르지 않았고, 고른 첫 본의 부모가 고른 다른 본의 부모이기도 하면 그 부모도 고른다. 래그돌의 뿌리를 하나로 잇기 위해서다.
4. 고른 본이 하나도 없고 `minBoneSize`가 1보다 크면 1로 낮춰 한 번 더 한다. 그래도 없으면 실패다. 형상을 만들지 못해 body가 0개가 된 것은 다시 하지 않는다.

## 15.5 형상

**축.** `autoOrientToBone`이면 정점의 공분산 행렬(무게 중심 기준, 정점이 없으면 단위 행렬)에 (0, 0, 1)에서 시작하는 거듭제곱법을 32번 돌린 방향을 형상의 Z축으로 한다. 나머지는 UE `FindBestAxisVectors`다: Z축의 |z|가 |x|와 |y|보다 크면 (1, 0, 0), 아니면 (0, 0, 1)에서 Z축 성분을 빼 정규화한 것이 Y, X = Y × Z다. 결과가 0 벡터면(정점이 모두 z가 같은 평면에 있을 때) 본의 축을 쓴다. 이 방법은 시작 방향이 이미 고유 벡터면 거기 머문다. 예: 본의 Z축에 대칭인 메시는 X로 더 길어도 Z가 그대로다. UE와 같은 결과를 내려고 그대로 둔다.

그 축으로 상자를 재고, 반길이는 축마다 0.5 cm(본 공간에서는 0.5 / k) 이상으로 올린다. convex가 아닌 형상의 크기에는 1.01을 곱한다.

| 형상 | 크기 |
|---|---|
| Box | 변 = 반길이 × 2 |
| Sphere | 반지름 = 가장 긴 반길이 |
| Capsule, Tapered Capsule | 축은 X가 나머지 둘보다 크면 X, Y가 나머지 둘보다 크면 Y, 아니면 Z(같은 길이는 큰 것이 아니다). 원기둥 길이 = 고른 축의 반길이, 반지름 = 나머지 둘 가운데 큰 것. 두 끝의 반지름은 같다 |
| Single Convex Hull | `DecomposeConvex` 1개 |
| Multi Convex Hull | `DecomposeConvex` `hullCount`개 |

`DecomposeConvex`에는 k를 배율로 주어 cm로 재게 하고, 결과를 k로 나눠 본 공간에 둔다.

`DecomposeConvex`가 거짓이면(삼각형이 없거나 너무 얇거나 작다) 그 본의 body를 만들지 않고 `skippedBones`에 적는다. 오류(취소, 할당 실패, 라이브러리 실패)는 전체의 실패다. UE는 삼각형이 없을 때만 지우고, 나누기에 실패하면 형상 없는 body를 남긴다. 형상 없는 body는 물리 상태가 생기지 않아 그 자식의 관절도 끊기므로 둘 다 지운다(PMD43).

## 15.6 관절과 충돌 쌍

- body가 생긴 본마다 위로 올라가며 body가 있는 첫 조상을 찾아 관절 하나를 만든다. 없으면 만들지 않는다.
- 관절의 이름과 자식 본은 그 본, 부모 본은 찾은 조상이다. 자식 쪽 frame은 단위 변환, 부모 쪽 frame은 기준 자세에서 자식 본이 조상 본 공간에 있는 자리와 회전이다. 배율은 위치에 들어가고 frame의 배율은 1이다. 회전은 본마다 곱한 뒤 정규화한다. 본의 기준 자세는 길이²가 0.01까지 어긋나도 되지만 관절의 frame은 1e-4까지라 그대로 두면 검증에 걸린다.
- Swing 1, Swing 2, Twist는 모두 `angularMotion`이다. 나머지는 기본값이다(직선은 잠금, 각은 45도).
- 충돌을 끄는 쌍: `disableCollisionsByDefault`면 모든 쌍, 관절로 이은 쌍, 기준 자세에서 겹치는 쌍.

겹침은 UE가 임시 장면에 메시를 놓고 본다. 우리는 장면 없이 형상 둘만 견준다(15.8절의 `OverlapsBodyShapes`). 본의 배율은 래그돌의 body를 만들 때와 같은 규칙으로 형상에 곱한다. 이미 꺼진 쌍은 재지 않는다. 기본 설정에서는 모든 쌍이 꺼져 있어 겹침을 재지 않는다.

## 15.7 결과와 오류

- 계산은 에셋을 건드리지 않고 `PhysicsAssetDraft`에 채운다. 어느 스레드에서나 돌고, 취소와 진행을 받는다. 작업 스레드에서 돌릴 때는 메시 객체를 읽을 수 없으므로 `ReadPhysicsAssetBuildMesh`가 본 계층까지 베낀 입력을 넘긴다. 입력과 draft의 allocator는 그 스레드에서 쓸 수 있어야 한다.
- `ApplyPhysicsAssetDraft`가 그것을 에셋에 쓴다. 있던 body, 관절, 쌍, 쿠킹 형식은 모두 바뀐다. `notForDedicatedServer`는 그대로 둔다. 차례: convex의 byte를 저장소에 넣는다 → 새 body를 옛 body 뒤에 더하고 채운다 → 옛 body를 앞에서 뗀다 → 관절과 쌍을 옮긴다. 더하다 실패하면 더한 것을 떼어 내 에셋은 그대로다. 옛 body를 떼다 실패하면(할당 실패) 그 오류를 돌려주고 에셋은 정해지지 않은 값이다. 부르는 쪽이 연 만들기나 Transaction이 되돌린다.
- 메시에 거는 것은 부르는 쪽이 메시의 `physicsAsset`을 고쳐 한다. 두 에셋의 저장과 되돌리기가 부르는 쪽에 있기 때문이다. UE는 새 에셋을 만드는 메뉴에서 늘 건다.

| 까닭 | 결과 |
|---|---|
| 고른 본이 하나도 없음 | `NotFound`, `skippedBones`가 빔. 화면은 UE의 글("The bone size is too small to create Physics Asset ...")을 보인다 |
| 고른 본은 있으나 형상을 하나도 만들지 못함 | `NotFound`, `skippedBones`에 그 본들 |
| 메시에 읽을 원본이 없음 | `NotReady`(읽기 함수) |
| 본이 없음, 본 번호가 범위 밖, 본 계층이 불변식을 어김 | `InvalidArgument` |
| body가 4096개를 넘음 | `CapacityExceeded` |
| 취소 | `Cancelled` |
| 일부 본의 형상만 만들지 못함 | 성공. `skippedBones`에 적는다 |

실패하면 draft의 나머지는 빈다.

새 에셋의 이름은 메시 이름에 `_PhysicsAsset`이다(UE `USkeletalMeshEditorSubsystem::CreatePhysicsAsset`과 메시 임포트. 팩토리를 직접 부르면 `_Physics`다). 이름을 정하는 것도 부르는 쪽이다.

## 15.8 코드

새 Developer 모듈 `PhysicsAssetTools`를 둔다. 설정이 리플렉션 타입이라 `MeshTools`에 두지 않는다(그 모듈에는 리플렉션이 없다). 화면 모듈에 기대지 않으므로 편집기와 명령이 함께 쓴다.

```cpp
// 계산의 입력이다. 메시에서 베낀 것이라 아무 스레드에서나 쓴다.
struct PhysicsAssetBuildMesh {
    BoneHierarchy bones;             // 메시의 본과 기준 자세
    MeshSource source;               // 고른 LOD의 원본
    Array<uint16> boneMap;           // 본마다 그 영향을 받을 본(빼는 본은 남은 조상)
    uint32 lodIndex = 0;             // 실제로 읽은 LOD
};

// 에셋에 쓰기 전의 결과다. 형상은 본 공간이다.
struct PhysicsAssetDraftBody {
    Name boneName;
    uint32 boneIndex = 0;
    SimpleCollision geometry;        // convex를 뺀 형상
    Array<ConvexGeometry> convexes;
};

struct PhysicsAssetDraft {
    Array<PhysicsAssetDraftBody> bodies;            // 본 차례
    Array<PhysicsAssetConstraint> constraints;
    Array<PhysicsAssetBodyPair> disabledPairs;      // (first, second) 차례
    Array<Name> skippedBones;                       // 형상을 만들지 못해 뺀 본
};

// 편집기 패키지에서 고른 LOD를 읽는다. 소유 스레드에서 부른다.
Result<void> ReadPhysicsAssetBuildMesh(const SkeletalMesh& mesh, const Package& package,
                                       NamePool& names, uint32 lodIndex,
                                       PhysicsAssetBuildMesh& out) noexcept;

Result<void> BuildPhysicsAssetDraft(const PhysicsAssetBuildMesh& mesh,
                                    const PhysicsAssetBuildSettings& settings,
                                    const PhysicsSettings& physics,
                                    const PhysicsAssetBuildControl& control,
                                    PhysicsAssetDraft& draft) noexcept;

// object는 packages에 열린 패키지 asset의 대표 객체(PhysicsAsset)다. 소유 스레드에서 부른다.
Result<void> ApplyPhysicsAssetDraft(const PhysicsAssetDraft& draft, EditorPackageSet& packages,
                                    AssetId asset, ObjectHandle object) noexcept;
```

`Physics`에 더한다:

```cpp
// 두 형상이 겹치는가다. 형상은 저마다의 공간(cm)에 있고 transform으로 놓는다. 배율은 body를 만들
// 때와 같은 규칙으로 형상에 곱한다. 닿기만 한 것도 겹침이다(장면의 겹침 질의와 같다).
Result<bool> OverlapsBodyShapes(Span<const BodyShapeElement> first, const Transform& firstPlace,
                                Span<const BodyShapeElement> second, const Transform& secondPlace,
                                const PhysicsSettings& settings) noexcept;
```

draft의 형상은 이 모듈이 `BodyShapeElement`로 바꾼다. 캡슐의 반높이는 반구를 더한 것이고(길이 / 2 + 반지름), convex는 `RuntimeConvex`로 만든다. 쿠킹한 형상이 없기 때문이다.

새 에셋을 만들 때 부르는 차례(`AssetCreateInitializer` 안):

```cpp
PhysicsAssetBuildMesh source(allocator);
if (auto read = ReadPhysicsAssetBuildMesh(mesh, package, names, settings.lodIndex, source); !read) { return read; }
PhysicsAssetDraft draft(allocator);
if (auto built = BuildPhysicsAssetDraft(source, settings, physics, {}, draft); !built) { return built; }
return ApplyPhysicsAssetDraft(draft, args.packages, args.asset, args.object);
// 만든 뒤 mesh.physicsAsset에 새 에셋을 건다.
```

## 15.9 단계

| 단계 | 내용 |
|---|---|
| PH17a | `Physics`의 `OverlapsBodyShapes`와 시험 |
| PH17b | `PhysicsAssetTools`: 설정, 정점 모으기, 본 고르기, 형상, 관절, 쌍 |
| PH17c | 원본 읽기, 에셋에 쓰기. 쓴 에셋으로 래그돌을 만드는 시험 |

## 15.10 시험

- 본 고르기: 손으로 만든 본 사슬에서 합쳐지는 차례, 세 단계로 합쳐진 정점의 자리, 경계값(`minBoneSize`와 같음, `minWeldSize`보다 작음), 강제로 만드는 뿌리, 작은 메시의 두 번째 시도, 모두 실패.
- 정점: Dominant와 Any, 가중치가 같은 두 본, 경계 삼각형, body 없는 자손, 빼는 본, 배율이 있는 본(미터 뼈대가 cm 뼈대와 같은 결과), 배율 0, 가중치가 없는 정점, 범위 밖 본 번호.
- 형상: 알려진 상자와 기운 원기둥에서 종류마다 크기, 축, 중심. 정점이 없을 때, 한 점이나 한 평면에 있을 때, 반길이가 같은 두 축의 캡슐. 만든 형상이 `ValidateSimpleCollision`을 통과.
- 관절: 본을 건너뛴 조상, 부모 frame이 배율 있는 자세에서 맞음, 기준 자세에서 두 frame이 월드에서 같은 자리.
- 쌍: 세 가지 까닭, 중복 없음, 차례. 겹침은 형상 종류의 짝마다 겹침과 떨어짐, 배율이 있는 자리.
- 쓰기: 있던 것을 모두 바꿈, 더하다 실패하면 그대로, `ValidatePhysicsAsset` 통과, 저장하고 다시 읽은 것이 같음.
- 같은 입력이면 결과가 같다. 취소하면 `Cancelled`이고 draft가 빈다.
- 통합: 만든 에셋으로 래그돌을 켜 1초 돌려도 관절이 벌어지지 않는다.
