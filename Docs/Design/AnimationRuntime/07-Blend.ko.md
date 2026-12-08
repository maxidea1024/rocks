# 7. AR4 — 섞기와 additive

pose를 가중 섞기하고 additive를 만들고 적용한다. UE `FAnimationRuntime`(`E/Private/Animation/AnimationRuntime.cpp`)의 `BlendPosesTogether`(364)·`BlendTwoPosesTogether`(509)·`BlendTwoPosesTogetherPerBone`(553)·`ConvertTransformToAdditive`(1109)·`ConvertPoseToMeshRotation`(1150)·`ConvertMeshRotationPoseToLocalSpace`(1181)·`AccumulateAdditivePose`(1263–1340)와 `FTransform` 섞기 도우미(`C/Public/Math/TransformVectorized.h` — `operator*(ScalarRegister)` 516, `Accumulate` 1005, `AccumulateWithShortestRotation` 1060, `AccumulateWithAdditiveScale` 1091, `BlendFromIdentityAndAccumulate` 1163)에 대응한다.

AR4는 다섯으로 나눈다: AR4a pose 섞기·additive 변환·적용(이 장 7.1–7.5), AR4b additive 클립 평가(기준 pose 종류 넷·root motion scale 보정 — 7.6), AR4c 커브 값 묶음·섞기·additive(7.7), AR4d 가중 root motion 누적(7.8), AR4e 가지 마스크(7.9). AR4b–e는 각 단계에서 이 장에 명세를 더한다.

## 7.1 공통 규칙

- 모든 함수는 본 목록(`Span<const uint16> bones` — 보통 `RequiredBones::Evaluate()`, 오름차순·부모 포함)의 칸만 읽고 쓴다. pose 버퍼 길이는 같아야 한다(`ROCKS_ASSERT` — 1.2절 6). 할당하지 않는다.
- 회전 정규화는 UE `NormalizeRotation`(`VectorNormalizeQuaternion` — 길이 제곱 < 1e-8이면 항등)이다. AR2의 리타깃과 같은 규칙이고 Core에 없으므로 이 모듈의 내부 도우미 하나로 둔다.
- 가중치 판정은 UE `FAnimWeight`: 의미 있음 = w > 1e-5(`ZERO_ANIMWEIGHT_THRESH`), 전체 = w ≥ 1 − 1e-5.
- 가중치를 정규화하지 않는다(UE와 같다 — 합이 1이 되게 하는 것은 부르는 쪽이다).
- 출력은 입력과 같은 버퍼여도 된다(같은 칸만 읽고 쓰는 함수 — 함수마다 적는다).

## 7.2 가중 섞기

```cpp
void BlendPoses(Span<const Span<const Transform3f>> poses, Span<const float> weights,
                Span<const uint16> bones, Span<Transform3f> out) noexcept;
void BlendTwoPoses(Span<const Transform3f> first, Span<const Transform3f> second,
                   float weightOfFirst, Span<const uint16> bones, Span<Transform3f> out) noexcept;
void BlendTwoPosesPerBone(Span<const Transform3f> first, Span<const Transform3f> second,
                          Span<const float> weightsOfSecond, Span<const uint16> bones,
                          Span<Transform3f> out) noexcept;
```

- 덮어쓰기 O(src, w)(UE `BlendTransform<Overwrite>` — `Source * w`): 회전·이동·scale 성분에 w를 곱한다(회전은 정규화하지 않은 quaternion).
- 누적 A(dst, src, w)(UE `AccumulateWithShortestRotation`): r = src.회전 · w, dst.회전 += (dot(dst.회전, r) ≥ 0 ? r : −r), dst.이동 += src.이동 · w, dst.scale += src.scale · w.
- `BlendPoses`(UE `BlendPosesTogether`): 본마다 out = O(poses[0], w0), 이어서 A(out, poses[i], wi). 포즈가 둘 이상이면 끝에 회전을 정규화한다(하나면 정규화하지 않는다 — UE와 같다). poses가 비면 `ROCKS_ASSERT`(UE `check`). `weights` 길이 = `poses` 길이.
- `BlendTwoPoses`(UE `BlendTwoPosesTogether`): out = O(first, w), A(out, second, 1 − w), 정규화.
- `BlendTwoPosesPerBone`(UE `BlendTwoPosesTogetherPerBone`): `weightsOfSecond[bone]`(본 수 길이)이 전체면 out = second, 의미 있으면 O(first, 1 − w)·A(second, w), 아니면 out = first. 끝에 정규화한다.
- 같은 버퍼: `BlendTwoPoses`·`BlendTwoPosesPerBone`의 out은 first와 같아도 된다(UE `BlendTwoPosesTogetherInPlace`와 같은 결과). `BlendPoses`의 out은 poses[0]과만 같아도 된다.

## 7.3 additive 만들기

```cpp
void ConvertToAdditive(Span<Transform3f> target, Span<const Transform3f> base,
                       Span<const uint16> bones) noexcept;
void ConvertToMeshRotation(const PoseSkeleton& skeleton, Span<Transform3f> local,
                           Span<const uint16> bones) noexcept;
void ConvertMeshRotationToLocal(const PoseSkeleton& skeleton, Span<Transform3f> pose,
                                Span<const uint16> bones) noexcept;
```

- `ConvertToAdditive`(UE `ConvertTransformToAdditive`): 회전 = target.회전 × base.회전⁻¹(켤레), 이동 = target − base, scale = target.scale · SafeReciprocal(base.scale) − 1(SafeReciprocal은 |s| ≤ 1e-8이면 0 — UE `GetSafeScaleReciprocal`), 회전 정규화.
- `ConvertToMeshRotation`(UE `ConvertPoseToMeshRotation`): 목록 오름차순으로 루트(부모 없음)를 건너뛰고 회전 = pose[부모].회전 × pose[본].회전(부모는 이미 mesh 회전이다). 정규화하지 않는다. 이동·scale은 그대로다.
- `ConvertMeshRotationToLocal`(UE `ConvertMeshRotationPoseToLocalSpace`): 목록 내림차순으로 루트를 건너뛰고 회전 = pose[부모].회전⁻¹ × pose[본].회전. 정규화하지 않는다.
- UE는 compact pose 번호 1부터(번호 0 = 루트) 돈다. Rocks는 부모 −1인 본을 건너뛴다(같은 뜻 — 목록의 루트는 본 0 하나다).

## 7.4 additive 적용

```cpp
void AccumulateAdditive(const PoseSkeleton& skeleton, Span<Transform3f> base,
                        Span<const Transform3f> additive, float weight, AdditiveType type,
                        Span<const uint16> bones) noexcept;
```

UE `AccumulateAdditivePose`:

1. weight가 의미 있으면:
   - `MeshSpaceRotation`이면 base를 `ConvertToMeshRotation` → 아래 local 누적 → `ConvertMeshRotationToLocal`(UE `AccumulateMeshSpaceRotationAdditiveToLocalPoseInternal`).
   - 아니면(`LocalSpace`) local 누적.
   - local 누적(UE `AccumulateLocalSpaceAdditivePoseInternal`): weight가 전체면 본마다 `AccumulateWithAdditiveScale`: 회전 = (add.회전 · w) × 회전(정규화하지 않은 곱), 이동 += add.이동 · w, scale ·= 1 + add.scale · w. 아니면 `BlendFromIdentityAndAccumulate`: q = add.회전 · w + (0, 0, 0, (add.w ≥ 0 ? 1 : −1) · (1 − w))를 정규화(길이 제곱 < 1e-8이면 항등), 회전 = q × 회전, 이동 += add.이동 · w, scale ·= 1 + add.scale · w.
2. 끝에 목록 본의 회전을 정규화한다(weight와 상관없이 — UE와 같다).

- `type`이 `None`이면 `ROCKS_ASSERT`(부르는 쪽이 additive 클립만 넘긴다).
- additive 커브 누적은 AR4c다.

## 7.5 시험(AR4a)

- 섞기: 둘·셋 가중(이동·scale 선형, 회전 최단 경로 — 반대 부호 quaternion), 하나면 정규화 안 함(w = 0.5 → 회전 길이 0.5), 같은 버퍼, 목록 밖 칸 그대로.
- 본별: 전체·0·중간 가중, 1e-5 경계, 중간 가중의 반대 부호 quaternion. 가중치 모두 0이면 회전 항등.
- additive 만들기: 손 계산(회전 차·이동 차·scale 비 − 1·scale 0 → −1), 만든 뒤 적용(전체 가중)하면 target이 돌아옴(local·mesh 공간).
- mesh 회전 변환: 사슬 세 본, 왕복이 원래 값.
- 적용: 부분 가중(BlendFromIdentity — 손 계산), 가중 0(정규화만), mesh 공간(부모 회전이 자식 additive 축을 바꾸는 경우 손 계산 — 전체·부분 가중). additive 만들기는 target scale 0 성분·비단위 회전 입력도 본다.

## 7.6 AR4b — additive 클립 평가

기준은 UE 쿠킹 데이터의 재생 결과(출시 동작)다. UE는 쿠킹 때 스켈레톤으로 만든 bone container에서 `GetBonePose_Additive`·`GetBonePose_AdditiveMeshRotationOnly`·`GetAdditiveBasePose`·`GetSequencePose`(`AnimSequence.cpp:1895–2013`)로 차이값을 bake한다(`AnimCompressionTypes.cpp:160–175`·`:255–324` — `bExtractRootMotion` 끔). 재생 때는 그 차이값에 AnimationScaled 리타깃과 additive root 고정만 한다(`AnimationDecompression.cpp:126–147`, `AnimCompressionTypes.h:878–893`). Rocks 쿠킹 v1은 additive를 bake하지 않으므로(MA 7.1절) 런타임이 같은 두 단계를 차례로 한다. UE 에디터의 raw 경로(메시 기준 pose에서 평가한 뒤 차이)와는 메시 기준이 스켈레톤 기준과 다를 때 결과가 다르다.

### 7.6.1 입력

```cpp
struct AdditiveClipInput {
    AdditiveType type = AdditiveType::None;          // AnimationClip::additive.type
    AdditiveBasePose basePose = AdditiveBasePose::None;
    int32 basePoseFrame = 0;
    const ClipBinding* baseBinding = nullptr;         // Scaled·Frame: basePoseClip 연결
    const ClipPlayback* basePlayback = nullptr;
    ClipInterpolation baseInterpolation = ClipInterpolation::Linear;
    RootMotionSettings baseRootMotion;                // 기준 클립의 root motion 설정
};

bool IsValidAdditive(const AdditiveClipInput& input) noexcept;
```

- 클립 에셋의 `AdditiveSettings`(`basePoseClip`은 `ObjectRef`)를 런타임이 풀어 채운다. 기준 클립 연결은 대상과 같은 `PoseSkeleton`으로 만든 것이다(`ROCKS_ASSERT` — 본 수).
- `IsValidAdditive`(UE `IsValidAdditive`, 쿠킹 데이터에서 기준 pose를 지우지 않는 경우): type이 None이면 거짓. basePose별로 `RefPose`는 참, `Scaled`는 기준 클립(연결·재생)이 있으면, `Frame`은 기준 클립이 있고 basePoseFrame ≥ 0이면, `LocalFrame`은 basePoseFrame ≥ 0이면 참이고, `None`은 거짓이다.

### 7.6.2 기준 시간

- `Scaled`(UE `ABPT_AnimScaled`): 비율 = 대상 길이 > 0이면 clamp(t / 대상 길이, 0, 1), 아니면 0. 기준 시간 = 기준 클립 길이 × 비율.
- `Frame`·`LocalFrame`(UE `GetSequencePose`): 클립(기준 클립 또는 이 클립)의 키 수 > 0이면 비율 = clamp(basePoseFrame / 키 수, 0, 1), 아니면 0. 기준 시간 = 그 클립 길이 × 비율. UE와 같이 키 수(프레임 수 + 1)로 나눈다. 그래서 마지막 프레임 번호도 끝 시간보다 조금 앞이다(UE와 같은 값을 내려고 고치지 않는다).
- `RefPose`는 시간이 없다.

### 7.6.3 pose 평가 `EvaluateAdditiveClipPose`

```cpp
bool EvaluateAdditiveClipPose(const PoseSkeleton& bones, const ClipBinding& binding,
                              const ClipPlayback& playback, const RequiredBones& required,
                              const ClipPoseContext& context, const AdditiveClipInput& input,
                              Span<Transform3f> local, Span<Transform3f> component,
                              Span<Transform3f> baseLocal) noexcept;
```

1. type이 None이면 `ROCKS_ASSERT`(부르는 쪽이 `EvaluateClipPose`를 쓴다).
2. 유효하지 않으면(`IsValidAdditive` 거짓 — 기준 클립이 로드되지 않았거나 basePose None) 평가 목록 칸을 additive 항등(회전 항등·이동 0·scale 0 — UE `ResetToAdditiveIdentity`)으로 쓰고 거짓을 돌려준다. 이 결과를 그대로 적용하면 pose가 바뀌지 않는다. 데이터 오류이므로 부르는 쪽이 한 번 기록한다(매 프레임 기록하지 않는다).
3. bake 단계 — 대상: bake 평가(아래)로 local을 채운다.
   - bake 평가는 `EvaluateClipPose`와 같되 셋이 다르다. 첫째, 평가 목록 칸을 스켈레톤 기준 local(`PoseSkeleton::SkeletonReferenceLocal()` — 스켈레톤에 대응하는 메시 본은 스켈레톤 기준 pose, 나머지는 메시 기준 local)로 채운다. 이 값이 트랙 없는 본과 Skeleton 방식 이동에 쓰인다. 둘째, 리타깃하지 않는다. 셋째, root motion을 뽑지 않는 평가라 root 고정은 `forceRootLock`일 때만 하고, 기준은 스켈레톤 기준 root다.
4. bake 단계 — 기준: `RefPose`면 평가 목록 칸을 스켈레톤 기준 local로 채운다. `Scaled`·`Frame`은 기준 클립을, `LocalFrame`은 이 클립을 기준 시간에 bake 평가로 baseLocal에 평가한다. 기준 context는 시간 = 기준 시간, 보간·root motion 설정 = 기준 클립 것(`LocalFrame`은 대상 context 것)이다.
5. `MeshSpaceRotation`이면 local·baseLocal을 `ConvertToMeshRotation`(7.3절)한다. 이어서 `ConvertToAdditive(local, baseLocal, 평가 목록)`.
6. 재생 단계 — 리타깃: 평가 목록의 AnimationScaled 본마다 차이 이동에 `ClipBinding::ScaledTranslationRatio(본)`을 곱한다. 대상 클립에 트랙이 없는 본도 곱한다(UE bake 결과는 스켈레톤 본 전부의 트랙이다). AnimationRelative는 차이에서 지워지므로 하지 않고, OrientAndScale은 additive에 하지 않는다(UE와 같다).
   - 한계: retarget source를 지정한 additive 클립은 UE bake 때의 리타깃 전체(스켈레톤 container에서 하는 AnimationScaled 비·AnimationRelative 차·OrientAndScale)를 생략한다. `RefPose` 기준은 리타깃하지 않으므로 UE에서는 그 차가 지워지지 않고 남는다(UE 차이 = a − 원본, Rocks = a − 스켈레톤). retarget source가 없는 기본 경우는 bake 리타깃이 항등이라 같다.
7. 재생 단계 — root 고정: `(context.extractRootMotion && rootMotion.enable) || forceRootLock`이면 root 칸을 UE additive 고정(`ResetRootBoneForRootMotion`, `bIsValidAdditive`)으로 바꾼다. `FirstFrame`은 7.6.4절의 시간 0 차이값 root다. `Zero`는 항등에서 scale 1을 뺀 additive 항등이다. `RefPose`는 메시 기준 root에서 scale 1을 뺀 값이다(UE 재생 container가 메시이므로 메시 root 기준이 항등이 아니면 차이가 0이 아니다 — UE와 같다). 참을 돌려준다.

- component는 두 평가가 함께 쓰는 작업 버퍼다(내용은 정하지 않는다). baseLocal은 작업 버퍼다(평가 목록 칸에 기준 pose(mesh 공간이면 mesh 회전)가 남는다).
- 커브의 additive 변환(UE `OutCurve.ConvertToAdditive(BaseCurve)`)은 AR4c다.
- 보간: UE 기준 평가는 대상 context 복사본이라 대상의 `InterpolationOverride`가 기준 클립에도 적용된다. Rocks `ClipPoseContext.interpolation`은 클립 값과 덮어쓰기를 구분하지 않으므로, `Scaled`·`Frame`의 기준 클립은 늘 `baseInterpolation`을 쓴다(덮어쓰기를 기준에도 쓰려면 부르는 쪽이 `baseInterpolation`에 같은 값을 넣는다).

### 7.6.4 root motion

UE는 additive 클립의 root 표본을 bake된 차이값으로 읽고, `useNormalizedScale`이 꺼져 있으면 scale에 1을 더한다(`AnimSequence.cpp:1639–1643`). Rocks는 bake하지 않으므로 같은 차이값을 런타임에 만든다.

- `ExtractRootMotionFromRange`·`ExtractRootMotion`에 `const AdditiveClipInput* additive = nullptr`을 더한다. null이거나 유효하지 않으면 지금(6장)과 같다(UE도 `IsValidAdditive`가 거짓이면 additive로 보지 않는다).
- 유효하면 시간 t의 root 표본 = `ConvertToAdditive`(대상 root(t), 기준 root)다. 기준 root는 `RefPose`면 스켈레톤 기준 root(`ClipBinding::RootReference()` — UE 쿠킹은 스켈레톤 기준 pose에 대해 bake한다)이고, 나머지는 기준 클립(`LocalFrame`은 이 클립)의 root 트랙을 7.6.2절 기준 시간에 읽은 값이다(트랙이 없으면 그 연결의 `RootReference()`). root는 부모가 없으므로 mesh 회전 종류도 같은 식이다.
- 그 뒤 6.1절 2단계: `useNormalizedScale`이면 scale = 1, 아니면 scale += 1. 3–4단계는 같다.
- pose와 같은 기준이다: `RefPose`의 기준 root는 스켈레톤 기준 root다(7.6.3절 4의 스켈레톤 기준 local root와 같은 값). root 고정은 pose에서 재생 단계로 한다(7.6.3절 7).
- 한계: `forceRootLock`인 additive 클립은 UE bake가 고정한 root를 차이값에 담지만, root motion 표본은 root 트랙을 그대로 읽는다(root motion과 강제 고정을 함께 쓰는 경우는 뜻이 없어 맞추지 않는다).

### 7.6.5 시험(AR4b)

- 유효성: basePose 다섯 가지와 기준 클립 유무, frame 음수.
- 기준 시간: `Scaled`(대상 길이 0 포함)·`Frame`·`LocalFrame`의 키 수 나눗셈, 범위 밖 frame을 자르는지.
- pose: `RefPose`·`Frame`·`LocalFrame`·`Scaled` 손 계산, mesh 공간 종류(부모 회전), 유효하지 않으면 additive 항등과 거짓, 평가 목록 밖 칸. 메시 기준 ≠ 스켈레톤 기준이면 차이는 스켈레톤 기준에 대한 것이고 트랙 없는 본의 차이는 0이다. OrientAndScale 본은 리타깃하지 않고 AnimationScaled는 차이에 비를 곱한다.
- root 고정: `RefPose`·`FirstFrame`·`Zero` × 기준 종류(UE additive 고정 값).
- 적용 왕복: base pose에 `AccumulateAdditive`(전체 가중)하면 대상 pose.
- root motion: additive 차이 이동, scale 정규화 끔이면 +1, 유효하지 않으면 6장과 같은 값.

## 7.7 AR4c — 커브 묶음(예정)

이름 → 값 묶음(UE `FBlendedCurve`)의 형식·섞기(`Override`·`Accumulate`·`Lerp`)·additive(`ConvertToAdditive`)·클립 커브에서 채우기.

## 7.8 AR4d — 가중 root motion 누적(예정)

UE `FRootMotionMovementParams::AccumulateWithBlend`·`MakeUpToFullWeight`.

## 7.9 AR4e — 가지 마스크(예정)

가지 필터(본 이름·깊이)에서 본별 가중과 pose 번호를 만들고(UE `FAnimationRuntime::CreateMaskWeights`·`UpdateDesiredBoneWeight`), 여러 pose를 본별로 섞는다(UE `BlendPosesPerBoneFilter` — mesh 공간 회전·scale 섞기 선택, 커브 섞기 방식). AR4a의 `BlendTwoPosesPerBone`은 이미 만든 본별 가중을 받는 바탕이다.
