# 9. 출력(AR6)

[목차](README.ko.md)

평가한 pose(component 공간)를 쓰는 쪽에 넘기는 형식이다: 소켓·본 component 변환(게임플레이·부착), skinning 행렬(현재·이전 프레임 — 렌더러 RS12), morph target 가중치. 월드 변환·부착 갱신·leader pose(다른 컴포넌트 pose 따라가기)·본 숨기기 API·morph override는 컴포넌트 단계(CM7)다. 이 장은 컴포넌트가 부르는 계산만 정한다.

## 9.1 소켓·본 component 변환

```cpp
Transform3f SocketComponentTransform(const PoseSkeleton& skeleton, Span<const Transform3f> component,
                                     uint32 socket) noexcept;
```

- 소켓 변환 = `MultiplyDiscardShear(socket.local, component[socket.bone])`(UE `USkinnedMeshComponent::GetSocketTransform` — `SocketLocalTransform * BoneTransform`). 붙은 본이 없으면(bone −1) 항등(UE는 그때 컴포넌트 변환을 돌려준다 — component 공간에서는 항등).
- 본 component 변환은 component 배열 그 칸이다(UE `GetBoneTransform` component 공간). 평가 목록(RequiredBones) 밖 본의 칸은 마지막 값이라, 그 본을 질의하려면 컴포넌트가 평가 목록에 넣는다(소켓 `forceAlwaysAnimated` — 3.3절 8).
- socket은 `skeleton.Sockets()` 범위 안이어야 한다(계약 — assert).
- 이름 질의(UE는 같은 이름 소켓이 없으면 같은 이름 본 변환을 돌려준다 — `SkinnedMeshComponent.cpp:3551–3556`)는 CM7 몫이다.

## 9.2 skinning 행렬

렌더 형식은 RenderBase 결정 R18이다. 본 하나는 행 벡터 규약(`p·M`)의 4×3 affine 행렬이고 열 3개(`float4` × 3)로 담는다. 셰이더는 `dot(float4(p, 1), c_i)`로 성분 i를 구한다. 순서는 LOD 통합 bone map(`SkinnedRenderLod::boneMap`) 순이다.

```cpp
struct SkinningMatrix { float columns[3][4]; };                       // c_i = (M[0][i], M[1][i], M[2][i], M[3][i])
enum class BoneVisibility : uint8 { HiddenByParent = 0, Visible = 1, ExplicitlyHidden = 2 };  // UE EBoneVisibilityStatus
void ComputeSkinningMatrices(const PoseSkeleton& skeleton, Span<const Transform3f> component,
                             Span<const uint8> inverseBindMatrices, Span<const uint16> boneMap,
                             Span<const BoneVisibility> visibility, Span<SkinningMatrix> out) noexcept;
```

UE `UpdateRefToLocalMatricesInner`(`E/Private/SkeletalRender.cpp:384–549`)와 GPU 올림(`FSkeletalMeshObjectGPUSkin` — bone map 순 `FMatrix3x4`)이다.

1. bone map i마다 메시 본 b = boneMap[i]. 메시 본 번호는 pose 본 번호와 같다(3장 — 메시 본이 앞).
2. 본 행렬 C(b) = `component[b].ToMatrix()`(UE `ToMatrixWithScale`). visibility가 비지 않았고 visibility[b] ≠ `Visible`이며 부모가 있으면 C(b) = C(부모)의 3×3을 0으로 한 것(UE `ApplyScale(0)` — 이동 행만 남는다. 부모도 숨었으면 같은 규칙이 거슬러 올라가 가장 가까운 보이는 조상의 이동이 된다).
3. M = InvBind(b) × C(b)(행 벡터 — InvBind 먼저, UE `VectorMatrixMultiply(R2L, InvBind, R2L)`). InvBind는 쿠킹 `inverseBindMatrices` bulk(메시 본마다 float 16개, 행 우선 — MeshAnimationAssets 6.7.1절 6)다.
4. out[i]의 열 i = M의 i열(행 0–3의 i번 원소). 넷째 열(0, 0, 0, 1)은 버린다.

- 계약(assert): out·boneMap 길이가 같다, boneMap 원소 < 메시 본 수(`RawBoneCount`), inverseBindMatrices 길이 = 메시 본 수 × 64 byte, component 길이 = pose 본 수, visibility는 비었거나 메시 본 수 길이. 할당하지 않는다.
- bone map 본은 그 LOD의 필요 본이므로 평가 목록에 있다(쿠킹 보장 — MeshAnimationAssets 6.7.1절). component 칸이 마지막 평가 값이 아닌 경우(평가 목록을 줄인 LOD 전환 첫 프레임)는 컴포넌트가 평가 목록을 맞춘다.
- UE와 다른 점: UE는 행렬을 모든 메시 본 크기 배열로 만든 뒤 bone map으로 고른다(쓰지 않는 본은 항등). Rocks는 bone map 순으로 바로 만든다(결과 같음). leader pose(`LeaderBoneMap`)·ref pose override는 컴포넌트 단계에서 component·inverse-bind 입력을 바꿔 넣는다.
- 정밀도: float 행렬 곱이다(UE `FMatrix44f`와 같다).

### 9.2.1 이전 프레임(velocity)

```cpp
class SkinningMatrixHistory {
    explicit SkinningMatrixHistory(Allocator& allocator) noexcept;
    Result<void> BeginFrame(uint32 boneCount, uint64 layoutKey, uint64 frame) noexcept; // 현재 → 이전, 현재를 boneCount 칸으로
    Span<SkinningMatrix> Current() noexcept;              // 이번 프레임 값을 채운다(ComputeSkinningMatrices의 out)
    void EndFrame() noexcept;                             // 이전이 쓸 수 없으면 현재를 이전으로 복사
    void InvalidatePrevious() noexcept;                   // 순간 이동·재생 시작 — 다음 EndFrame까지의 이전 = 현재
    Span<SkinningMatrix> RewritePrevious() noexcept;      // BeginFrame–EndFrame 사이: 이전을 다시 쓴다(UE UpdatePrevious)
    void ReopenFrame() noexcept;                          // EndFrame 뒤 같은 프레임 다시 열기(두 번째 갱신)
    void Clear() noexcept;                                // 현재·이전 비움, 첫 프레임 전으로(메시 교체)
    Span<const SkinningMatrix> Current() const noexcept;
    Span<const SkinningMatrix> Previous() const noexcept;
    bool IsPreviousCopied() const noexcept;               // Previous()가 현재를 복사한 것인가
};
void RemapPreviousSkinningMatrices(skeleton, component, inverseBind, boneMap, visibility, current,
                                   const FormerSkinningMatrices& former, Span<SkinningMatrix> out) noexcept;
```

- UE는 이전 본 행렬 버퍼와 revision을 두고(`FSkeletalMeshObjectGPUSkin`), 이전 revision이 바로 앞이 아니면(`GPUSkinVertexFactory.h:375` — 차이 > 1) 현재를 쓰고, bone map이 바뀌면 현재를 복사한다(`CopyPreviousTransforms`). Rocks: 이전은 첫 프레임이 아니고, 본 수·`layoutKey`(호출자가 메시·LOD bone map마다 다른 값 — LOD 바꿈이면 바뀐다)가 지난 프레임과 같고, frame이 지난 frame + 1(갱신을 건너뛴 컴포넌트 — UE 갱신 주기 낮춤의 `DuplicateCurrentToPrevious`)이고, 무효 요청이 없을 때만 쓴다.
- `InvalidatePrevious`는 다음 `EndFrame`까지 남는다(게임플레이 순간 이동은 애니메이션 프레임 앞에서 일어난다).
- UE `UpdatePrevious`(render state 재생성·한 프레임 여러 번 갱신 때 이전 component 변환·이전 visibility로 이전 행렬을 다시 계산 — `SkinnedMeshComponent.cpp:1166·1343`, `SkeletalRender.cpp:579–585`)는 이전 pose를 들고 있는 CM7이 맡는다. 통로는 `RewritePrevious()`다: `BeginFrame`과 `EndFrame` 사이에서만 부르고(계약 — assert), 이전을 현재 길이로 맞춰(BeginFrame이 용량을 잡았다 — 할당하지 않는다) 쓸 Span을 주고 이전을 쓸 수 있다고 표시한다(`EndFrame`이 현재로 덮지 않는다). 호출자는 이전 pose로 `ComputeSkinningMatrices`를 그 Span에 부른다. 무효 요청이 있으면 빈 Span이다(이번 프레임 이전 = 현재 — UE 큐 끝이 `ClearMotionVector`면 이전을 다시 쓰지 않는다, `SkinnedMeshComponent.cpp:1159`).
- `RemapPreviousSkinningMatrices`는 LOD가 바뀐 프레임에 지난 프레임의 행렬(`former` — 앞 LOD의 bone map과 행렬)을 새 bone map으로 옮긴다. 결과를 `RewritePrevious()`의 Span에 쓴다. 규칙은 EngineRuntime 30.9.7절 ML5c의 2–3번이다. `IsPreviousCopied()`는 `Previous()`에 지난 프레임의 움직임이 없는지를 알려 준다.
- `ReopenFrame()`(한 프레임 두 번째 갱신 — CM7 38.7절): `EndFrame` 뒤·다음 `BeginFrame` 전에만 부른다(계약 — assert). 호출자가 현재를 다시 채우고 `EndFrame`을 부른다. 이번 이전이 현재 복사였거나(이어지지 않은 프레임) 끝낸 뒤 무효 요청이 왔으면 다시 쓴 현재로 이전을 채운다(이전 = 현재 계약 유지 — UE `DuplicateCurrentToPrevious` `SkinnedMeshComponent.cpp:1154–1190`). 이어진 이전은 그대로다. 끝낸 뒤 온 무효 요청은 다시 연 프레임에 적용되고 지워진다(다시 열지 않으면 다음 프레임에 적용).
- `Clear()`: 현재·이전을 비우고 첫 프레임 전으로 돌린다(메시 교체 — 렌더 몫 없는 메시로 바뀌면 옛 메시 행렬이 남지 않는다).
- 렌더러에는 `Current()`·`Previous()`를 같은 길이로 넘긴다(R18 — 같은 버퍼의 다른 구간).
- 할당 실패(`BeginFrame`)면 그 오류이고 현재·이전은 그대로다(돌리기 전에 용량을 확보한다).

## 9.3 morph target 가중치

```cpp
inline constexpr float MorphTargetMinBlendWeight = 1.0e-8f;     // UE MinMorphTargetBlendWeight(UE_SMALL_NUMBER)
inline constexpr float MorphTargetDefaultMaxBlendWeight = 5.0f; // UE URendererSettings::MorphTargetMaxBlendWeight 기본
void MarkMorphDrivenTargets(Span<const SkinnedMorphTarget> targets, Span<const Name> morphCurves,
                            Span<bool> driven) noexcept;               // 메시·LOD를 정할 때 한 번
void ComputeMorphTargetWeights(const CurveSet& curves, Span<const SkinnedMorphTarget> targets,
                               Span<const bool> driven, float maxBlendWeight, Span<float> weights) noexcept;
```

UE `FAnimInstanceProxy`의 morph 커브 분류(`AnimInstanceProxy.cpp:3594–3600` — 커브 표시 `MorphTarget`)와 `FAnimationRuntime::AppendActiveMorphTargets`(`AnimationRuntime.cpp:2763–2845`)다.

1. weights를 0으로 채운다(targets와 같은 길이 — LOD의 `morphTargets` 순).
2. driven[t]는 target 이름이 morphCurves에 있는지다(`MarkMorphDrivenTargets` — 한 번). morphCurves는 morph 표시가 있는 커브 이름이고 호출자(CM7)가 스켈레톤 커브 정보 `isMorphTarget`과 메시 커브 정보(UE `UAnimCurveMetaData` — `BoneContainer.cpp:362–367`)의 합집합으로 모은다. UE의 커브 원소 자체 flag(`AnimInstanceProxy.cpp:3597`)는 Rocks `CurveSet`에 flag가 없어 쓰지 않는다(그래프 단계에서 커브 flag를 더할 때 함께).
3. driven인 target마다 같은 이름 커브가 있으면(이름 순 이진 탐색 — target 수 × log 커브 수) |값| > `MorphTargetMinBlendWeight`일 때 weights[target] = clamp(값, −max, max), 아니면 0이다.

- UE와 다른 점: UE 가중치 배열은 메시 전체 morph 목록 순이고 Rocks는 쿠킹 LOD의 `morphTargets` 순이다(RS12가 LOD 단위로 적용한다). maxBlendWeight는 CVar(`r.MorphTarget.MaxBlendWeight` 대응)로 컴포넌트가 넘긴다 — 등록은 CM7.
- 계약(assert): driven·weights 길이 = targets 길이. 할당하지 않는다. 쿠킹 morph 이름은 LOD 안에서 유일하다.

## 9.4 시험

- 소켓: 본에 붙은 소켓(이동·회전·크기 합성), 본 없는 소켓(항등).
- skinning 행렬: 기준 pose면 모든 행렬이 항등(InvBind × 기준 = I), 손 계산 한 본(회전 + 이동 + 크기), 회전·크기가 있는 inverse bind, 회전·크기가 있는 부모 아래 숨은 본, bone map 순서(뒤섞인 부분 목록), 숨은 본(부모 이동만·크기 0), 숨은 부모 아래 숨은 본(조상 이동), 루트 숨김(그대로), 열 배치(c_i).
- 이력: 첫 프레임 이전 = 현재, 둘째 프레임 이전 = 첫 현재, 본 수 늘어남·줄어듦·layoutKey 바뀜·프레임 건너뜀 → 이전 = 현재, `InvalidatePrevious`(BeginFrame 앞·뒤, 다음 프레임은 다시 이어짐), 두 배열 각각의 할당 실패(그대로).
- LOD가 바뀐 프레임: 두 배치에 있는 본(자리가 다름), 앞 배치에 없는 본(조상을 따라감), 새 배치에 조상이 없음, 앞 배치에 조상이 없음, 숨긴 조상, 크기 0인 조상.
- morph: driven 표(이름 맞춤·빈 morphCurves), morph 아닌 target 무시, 커브 없는 target, 문턱(정확히 1e-8 → 0), clamp(±max)·음수.

## 9.5 단계·파일

AR6 하나로 한다. 파일: `SocketTransform.h`·`SkinningMatrix.h`·`BoneVisibility.h`·`SkinningMatrices.h`(`ComputeSkinningMatrices`)·`SkinningMatrixHistory.h`·`MorphTargetWeights.h`, 구현 `Private/SkinningOutput.cpp`(LOD가 바뀐 프레임은 `Private/SkinningMatrixRemap.cpp`), 시험 `SkinningOutputTests.cpp`. 형식(9.2·9.3)은 렌더 세션(RS12)에 알린다.
