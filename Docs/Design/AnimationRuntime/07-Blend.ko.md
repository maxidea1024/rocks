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

## 7.6 AR4b — additive 클립 평가(예정)

UE `GetBonePose_Additive`·`GetBonePose_AdditiveMeshRotationOnly`·`GetAdditiveBasePose`(`AnimSequence.cpp:1895–2030`)의 raw 경로를 따른다(Rocks 쿠킹 v1은 additive를 bake하지 않는다 — MA 7.1절). 대상 pose(AR2 평가)와 기준 pose(`RefPose` 메시 기준 local, `Scaled` 기준 클립을 시간 비율로, `Frame` 기준 클립 프레임, `LocalFrame` 이 클립 프레임 — UE `GetSequencePose`의 프레임 → 시간 = 길이 × 프레임 / 키 수)를 평가해 additive로 만든다. root motion의 additive scale 보정(6.1절)도 여기서 더한다.

## 7.7 AR4c — 커브 묶음(예정)

이름 → 값 묶음(UE `FBlendedCurve`)의 형식·섞기(`Override`·`Accumulate`·`Lerp`)·additive(`ConvertToAdditive`)·클립 커브에서 채우기.

## 7.8 AR4d — 가중 root motion 누적(예정)

UE `FRootMotionMovementParams::AccumulateWithBlend`·`MakeUpToFullWeight`.

## 7.9 AR4e — 가지 마스크(예정)

가지 필터(본 이름·깊이)에서 본별 가중과 pose 번호를 만들고(UE `FAnimationRuntime::CreateMaskWeights`·`UpdateDesiredBoneWeight`), 여러 pose를 본별로 섞는다(UE `BlendPosesPerBoneFilter` — mesh 공간 회전·scale 섞기 선택, 커브 섞기 방식). AR4a의 `BlendTwoPosesPerBone`은 이미 만든 본별 가중을 받는 바탕이다.
