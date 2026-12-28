# 3. AR1 — 뼈대 연결·pose·필요 본

설계일 2026-12-08. 권장안으로 정했다.

## 3.1 모듈

- `Engine/Source/Runtime/AnimationRuntime`, 공개 의존 `Animation`·`Mesh`, 유니티 빌드 켬, API 매크로 `ROCKS_ANIMATIONRUNTIME_API`. 리플렉션 타입은 없다(런타임 값 타입뿐 — 저장하지 않는다).
- 파일: `AnimationRuntime/PoseSkeleton.h`(연결·소켓·보고서), `AnimationRuntime/RequiredBones.h`, `AnimationRuntime/Pose.h`(pose 함수). 클래스당 파일 규칙에 따라 보고서 경고 struct는 `PoseSkeletonReport.h`다.

## 3.2 Core 본 합성

`Transform3<T>`에 두 함수를 더한다(UE와 결과가 같은 성분별 계산 — 1.2절 5).

- `static Transform3 MultiplyDiscardShear(const Transform3& first, const Transform3& second) noexcept` — UE `Multiply(Out, A=first, B=second)`. 두 scale에 음수 성분이 없으면 회전 = second.rotation × first.rotation, 이동 = second.rotation.RotateVector(second.scale · first.translation) + second.translation, scale = first.scale · second.scale(`TransformVectorized.cpp:295–345`). 음수 성분이 있으면 UE `MultiplyUsingMatrixWithScale`: M = first.ToMatrix() × second.ToMatrix(), 행 0·1·2를 단위 길이로(제곱 합이 0인 행은 그대로 — UE `RemoveScaling`, `Matrix.inl:434`), 원하는 scale(first.scale · second.scale)의 부호(UE `VectorSign` — 0·−0은 +1)를 곱해 회전을 만들고, 이동 = M 원점, scale = 원하는 scale(`TransformVectorized.h:1549–1584`). 회전: 축 하나라도 성분이 모두 1e-4 이하면 항등(UE `TQuat(const TMatrix&)` — `Quat.h:775–783`), 아니면 `Quaternion::TryFromRotationMatrix`(w ≥ 0 — UE와 부호만 다른 같은 회전). 이 경로의 행렬은 행만 단위 길이인 비직교 행렬일 수 있으므로 `TryFromRotationMatrix`의 대각합 ≤ 0 축 고르기는 UE와 같은 규칙이다(같은 값이면 낮은 번호 — `Quat.h:817–822`).
- `Transform3 RelativeToDiscardShear(const Transform3& other) const noexcept` — UE `GetRelativeTransform(Other)`(this를 other 기준으로). other 회전이 정규화돼 있지 않으면(|1 − |q|²| > 0.01 — UE `IsRotationNormalized` SIMD 경로, `Quat.h:1151`) 항등(UE와 같다). 음수 없음: scale = this.scale · SafeReciprocal(other.scale), 이동 = other.rotation⁻¹.RotateVector(this.translation − other.translation) · SafeReciprocal(other.scale), 회전 = other.rotation⁻¹ × this.rotation. 음수 있음: UE `GetRelativeTransformUsingMatrixWithScale`(`TransformVectorized.cpp:190–202`): this 행렬 × other 역행렬에 위와 같은 회전·이동 규칙, scale = this.scale · SafeReciprocal(other.scale). other 행렬의 세 축이 모두 거의 0(성분 1e-8 이하)이거나 역행렬이 없으면 항등 행렬을 쓴다(UE `Matrix::Inverse` — `Matrix.inl:384–400`). SafeReciprocal은 |s| ≤ UE `SMALL_NUMBER`(1e-8)면 0이다(UE `GetSafeScaleReciprocal`).
- 둘 다 실패하지 않는다(shear·0 scale을 UE처럼 버린다). 비유한 입력은 비유한 결과다. 계산 정밀도는 T다.
- 시험: 음수 없는 경우 UE 식 대조(비균일 scale + 회전에서 `TryMultiply`는 Unsupported, 이 함수는 성분 결과), 음수 scale 경로(부호 보존), 음수 + 비균일 scale + 회전(shear가 생기는 행렬 경로 — 손 계산 값), 비가환 회전의 상대 변환(곱 순서), 음수와 0 scale을 함께(항등 회전·0 축), 0 scale 상대(역수 0), 음수 + 특이 other(항등 역행렬), 비정규 other → 항등(경계 0.01), `TryMultiply`와 shear 없는 입력에서 같은 결과.

## 3.3 `PoseSkeleton`

스킨 메시 하나와 그 스켈레톤의 연결이다(UE 최종 ref skeleton + 스켈레톤 ↔ 메시 linkup). 만든 뒤 바꾸지 않는다.

```cpp
Result<void> BuildPoseSkeleton(const SkeletalMesh& mesh, const Skeleton& skeleton,
                               PoseSkeleton& out, PoseSkeletonReport& report,
                               SkeletonDiagnostic* failure = nullptr) noexcept;
Result<void> BuildPoseSkeleton(const Skeleton& skeleton, PoseSkeleton& out,
                               PoseSkeletonReport& report,
                               SkeletonDiagnostic* failure = nullptr) noexcept;
```

둘째는 메시 없이 스켈레톤만으로 만든다(UE `FBoneContainer`를 `USkeleton`으로 초기화한 것). 스켈레톤의 본이 메시의 본을 대신하고 메시 소켓은 없다. 본 번호가 스켈레톤 본 번호와 같고, 차례와 오류는 첫째와 같다. 메시를 고르지 않은 편집기 계산(애니메이션 블렌드의 [클립 분석](../AnimationBlend/10-EditorDetail/10.04-ClipAnalysis.ko.md))이 쓴다.

1. **호환성.** `MergeBoneHierarchy(skeleton.bones, mesh.bones, merged)`로 판정한다(MA 6.4절 — UE `IsCompatibleMesh` 부모 사슬 검사 켬). 실패는 그 진단 그대로다(메시 본 0개 `EmptyMeshHierarchy` 포함). Merge와 다른 점 둘: 스켈레톤 본이 0개면 Merge는 통과하지만 UE는 일치 본 0개라 거부하므로(`Skeleton.cpp:722`) `SkeletonMismatch`·`MissingAncestor`(index 0)로 실패한다. Merge는 합친 본 수(스켈레톤 + 메시 고유 본)가 `MeshMaxBones`를 넘어도 실패한다(그런 메시는 임포트가 이미 거부한다). 메시 본 m의 스켈레톤 번호는 `merged.meshToMerged[m]`이 스켈레톤 본 수보다 작으면 그 값, 아니면 없음(−1 — 스켈레톤에 없는 메시 본은 애니메이션 없이 기준 pose를 쓴다, UE와 같다).
2. **원본 본.** 메시 본 순서 그대로 이름·부모·기준 local pose(`mesh.bones.referencePose`를 `RoundToTransform3f`)를 넣는다.
3. **가상 본.** 스켈레톤 `virtualBones` 순서대로, 원본·대상 이름을 지금까지 만든 본 표(원본 본 + 앞 가상 본)에서 찾는다. 둘 중 하나라도 없으면 그 가상 본은 빼고 경고 `VirtualBoneMissingBone`(index = 스켈레톤 가상 본 번호, related = 없는 쪽이 원본이면 0·대상이면 1)을 보고서에 더한다(UE `RebuildRefSkeleton`은 말없이 건너뛴다). 있으면 부모 = 원본 본, 기준 local = 대상의 기준 component 변환을 원본의 기준 component 변환 기준으로(`RelativeToDiscardShear`)다. 사이에 비균일 scale과 회전이 없으면 가상 본의 component 변환은 대상과 같다(있으면 상대·합성에서 shear를 버려 조금 다르다 — UE도 같다). 가상 본마다 원본·대상 본 번호를 둔다(AR2의 애니메이션된 가상 본 계산이 쓴다).
   - UE와 다른 점: UE는 원본이 앞 가상 본이면 기준 계산에 그 가상 본의 대상 번호를 쓴다(`GetRawSourceBoneIndex` — `ReferenceSkeleton.cpp:467–479`). 대상의 component 변환은 그 가상 본과 같으므로 대개 결과가 같다. 다른 것은 대상(또는 원본 가상 본의 대상)이 가상 본인 경우로, UE는 원본 본 길이 배열 밖을 읽는다(`:513–520`). Rocks는 지금까지 만든 본 표의 component 변환으로 계산하므로 그 경우도 정의돼 있다.
4. **상한.** 원본 + 가상 본 수가 `MeshMaxBones`를 넘으면 `InvalidSkeletonData`·`TooManyBones`·CapacityExceeded다.
5. **기준 component pose.** 본 순서대로 component[b] = `MultiplyDiscardShear(local[b], component[parent])`(루트는 local).
6. **대응 표.** `MeshToSkeleton(b)`(가상 본은 −1), `SkeletonToMesh(s)`(스켈레톤 본 수 길이, 없으면 −1).
7. **리타깃 방식.** 본마다 스켈레톤 `retargetModes[MeshToSkeleton(b)]`, 대응이 없거나 가상 본이면 `Animation`(UE `GetBoneTranslationRetargetingMode` — 범위 밖 번호는 Animation). AR2가 쓴다.
8. **소켓 표.** 메시 `sockets`를 순서대로, 이어서 메시에 같은 이름이 없는 스켈레톤 `sockets`를 순서대로 넣는다(UE `GetActiveSocketList` — 메시 소켓이 이긴다). 소켓마다 이름·본 번호(본 표에서 이름으로 — 가상 본 가능)·local 변환(`relativeRotation`·`relativeLocation`·`relativeScale` — UE `GetSocketLocalTransform`)·`forceAlwaysAnimated`. 본이 없으면 본 번호 −1로 두고 경고 `SocketMissingBone`(index = 소켓 표 번호)을 더한다(UE는 본 −1 소켓을 돌려주고 component 변환을 쓴다 — 질의 규칙은 AR6).
9. **본별 블렌드 프로필.** 스켈레톤 `blendProfiles`를 순서대로 옮긴다([AnimationComposition](../AnimationComposition/07-SlotBlend.ko.md) 7.3절). 프로필마다 이름, 방식, 본 번호 순서의 `scale`(적지 않은 본은 1)이다. 본 표에 없는 이름은 경고 없이 건너뛴다. 스켈레톤에는 있고 이 메시에는 없는 본이 흔하기 때문이다(UE `FillBoneScalesArray`와 같다).
10. 실패하면 out은 그대로다. 할당 실패는 그 오류다. `report.warnings`는 시작할 때 비운다(실패하면 그때까지의 경고만 남는다).

질의(모두 O(1) 또는 이름 찾기 O(n)): `BoneCount()`, `RawBoneCount()`(원본 본 수 — 가상 본은 그 뒤), `ParentIndex(b)`, `BoneName(b)`, `FindBone(name)`(없으면 −1), `ReferenceLocal()`·`ReferenceComponent()`(`Span<const Transform3f>`), `SkeletonReferenceLocal()`(스켈레톤에 대응하는 메시 본은 스켈레톤 기준 pose, 스켈레톤에 없는 메시 본은 메시 기준 local, 가상 본은 이 값들로 만든 component pose에서 구한 원본→대상 — additive 클립 평가의 기준, 7.6.3절), `MeshToSkeleton(b)`, `SkeletonToMesh(s)`, `SkeletonBoneCount()`, `RetargetMode(b)`, `Sockets()`, `FindSocket(name)`, `FindBlendProfile(name)`(없으면 null), `VirtualBones()`(`PoseVirtualBone { bone, source, target }` 목록 — 본 번호 오름차순).

`PoseSkeletonReport`는 경고 배열(`PoseSkeletonWarning { kind, index, related }`)이다. 연결을 만드는 쪽(CM7 컴포넌트)이 경고를 로그로 남긴다.

## 3.4 필요 본

```cpp
struct RequiredBonesInput {
    Span<const uint16> lodRequiredBones;   // SkinnedRenderLod::requiredBones(메시 본 번호)
    Span<const uint16> extraBones;         // 제거 앞에 더할 본(물리 body·follower — UE 순서)
    Span<const uint16> excludedBones;      // 숨긴 본(자식 포함 — 쓰는 쪽이 가시성으로 만든다)
    Span<const uint16> extraAfterExclusion;// 제거 뒤에 더할 본(그림자 shape 등)
    Span<const uint16> componentBones;     // component 변환만 채울 본(평가하는 LOD보다 자세한 LOD를 그릴 때)
};
Result<void> BuildRequiredBones(const PoseSkeleton& skeleton, const RequiredBonesInput& input,
                                RequiredBones& out) noexcept;
```

UE `ComputeRequiredBones` 순서를 따른다(`SkeletalMeshComponent.cpp:2198–2277` — 물리·follower·숨김·그림자 판단은 CM7·물리 몫이라 입력으로 받는다):

1. 평가 목록 = LOD 필요 본 ∪ 가상 본 전부와 그 원본·대상 본(Rocks 추가 — 아래) ∪ `extraBones`.
2. `excludedBones`를 뺀다(UE `ExcludeHiddenBones`).
3. `forceAlwaysAnimated` 소켓의 본과 `extraAfterExclusion`을 더한다(UE 소켓·그림자는 제거 뒤라 숨긴 본도 다시 들어온다).
4. 부모를 채운다(UE `EnsureParentsPresent` — 숨긴 본도 자식이 남으면 다시 들어온다).
5. component 목록 = 평가 목록 ∪ 나머지 소켓(`forceAlwaysAnimated` 거짓)의 본 ∪ `componentBones`, 부모 채움(UE `NeededBonesForFillComponentSpaceTransforms` — 애니메이션은 기준 pose지만 소켓 변환을 위해 component 변환은 채운다). `componentBones`는 그리는 LOD가 평가하는 LOD보다 자세할 때의 본이다(Polyte 8.1.1절).
6. 두 목록 모두 오름차순·중복 없음이다. 부모 번호가 자식보다 작으므로 부모가 늘 앞이다.
7. 오류: 번호가 본 수 이상이면 InvalidArgument(out 그대로). 할당 실패는 그 오류다.

가상 본의 원본·대상(Rocks 추가): UE 쿠킹은 애니메이션되는 가상 본 트랙을 압축 때 구워 넣어(`AnimCompressionTypes.cpp:519·643–661`) LOD와 상관없이 그 트랙을 쓴다. Rocks 쿠킹 클립 트랙은 스켈레톤 본 번호라 가상 본 트랙이 없으므로 AR2는 가상 본을 평가된 원본·대상 component 변환으로 계산한다(UE raw 경로 `AnimDataModel.cpp:672–690`과 같은 식). 그래서 대상·원본 본이 낮은 LOD에서 빠지지 않게 평가 목록에 넣는다. 숨김 제거로 빠지면 그 가상 본은 기준 pose다(UE raw 경로와 같다).

본 몇 개의 변환만 필요하면 `BuildBoneChains(skeleton, bones, out)`을 쓴다(Rocks 추가 — [AnimationComposition 8.4절](../AnimationComposition/08-EventsRootMotion.ko.md)). 고른 본과 조상만 담고 소켓 본은 더하지 않으며, 가상 본이면 대상 본과 그 조상도 넣는다. 두 목록은 같다.

이미 고른 목록에서 일부만 남기려면 `FilterRequiredBones(source, marks, out)`을 쓴다(Rocks 추가 — [AnimationComposition 7.2절](../AnimationComposition/07-SlotBlend.ko.md)). `marks`는 메시 본마다 하나이고 조상까지 표시돼 있어야 한다. out의 용량이 충분하면 할당하지 않으므로 프레임마다 부를 수 있다. 두 목록은 같다.

`RequiredBones`는 `Evaluate()`·`Component()`(`Span<const uint16>`)와 `Contains(b)`(평가 목록 이진 탐색)를 낸다.

## 3.5 pose

`Pose`는 본 수 길이의 local `Transform3f` 배열을 가진 값이다(`Pose(Allocator&)`, `Result<void> Reset(const PoseSkeleton&)` — 길이를 맞추고 모든 칸을 기준 local로 채운다. 할당은 여기서만). 프레임 함수는 할당하지 않는다.

- **칸 계약**: 평가 목록 밖 칸은 늘 기준 local이다(UE `RecalcRequiredBones`가 전체 `BoneSpaceTransforms`를 기준 pose로 되돌리는 것과 같다). `Reset`이 처음 채우고, 평가 함수(AR2·AR4)는 평가 목록 칸만 쓴다. 필요 본이 바뀌면(LOD 전환) 쓰는 쪽이 `Reset`을 다시 부른다. 그래서 component 목록의 평가 밖 본(비force 소켓 본)도 기준 local을 읽는다.
- `ResetToReferencePose(skeleton, bones, pose)`: 목록의 본마다 기준 local(UE `FillWithRefPose`).
- `FillComponentSpace(skeleton, local, bones, component)`: 목록 순서대로 component[b] = `MultiplyDiscardShear(local[b], component[parent])`, 루트(부모 −1)는 local(UE `FillComponentSpaceTransforms`). component는 본 수 길이 `Span<Transform3f>`다. 목록 밖 칸은 건드리지 않는다.
- 길이 검사는 호출마다 한 번 `ROCKS_ASSERT`다(본마다 검사하지 않는다 — 목록은 `BuildRequiredBones`가 만든 것이라 범위 안이다).

## 3.6 시험

`Engine/Source/Runtime/AnimationRuntime/Tests/`:

- 연결: 원본 본 표·기준 component(손 계산 대조), 스켈레톤에 없는 메시 본(대응 −1, 조상 있음), 사슬 불일치 실패(진단 그대로·out 그대로), 메시 본 0개, 본 순서가 다른 스켈레톤(대응 표), 리타깃 방식 복사·가상 본 Animation.
- 스켈레톤만으로 만든 연결: 본 번호, 기준 pose, 리타깃 방식, 가상 본, 스켈레톤 소켓이 같은 본의 메시로 만든 것과 같다. 빈 스켈레톤.
- 가상 본: 원본·대상 원본 본(균일 scale에서 component = 대상), 원본이 앞 가상 본(부모·component = 대상), 대상이 가상 본, 없는 원본·대상(빠짐·경고 index·related), 원본·대상 번호 질의, 상한 초과(가상 본 포함 `MeshMaxBones` + 1), 빈 스켈레톤 거부.
- 소켓: 메시 소켓 우선(같은 이름 스켈레톤 소켓 빠짐), 스켈레톤 소켓 이어짐, 가상 본 소켓, 없는 본(−1·경고), local 변환 값.
- 필요 본: LOD 목록 ∪ 가상 본·원본·대상 ∪ extra ∪ force 소켓, 숨김 제거와 제거 뒤 다시 들어오는 본(force 소켓·제거 뒤 추가·남은 자식의 부모), component 목록의 비force 소켓, 부모 채우기·정렬·중복, 범위 밖 번호 InvalidArgument(네 입력 각각).
- pose: `Reset`(전체 기준 local), 기준 pose 채우기(목록 밖 칸 불변), component 채우기(비균일 scale + 회전 계층 — UE 식 대조, 음수 scale, 비force 소켓 본이 기준 local로 채워짐).
- Core: 3.2절 시험.
