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
   - bake 평가는 `EvaluateClipPose`와 같되 셋이 다르다. 첫째, 평가 목록 칸을 스켈레톤 기준 local(`PoseSkeleton::SkeletonReferenceLocal()` — 스켈레톤에 대응하는 메시 본은 스켈레톤 기준 pose, 스켈레톤에 없는 메시 본은 메시 기준 local, 가상 본은 이 값들에서 다시 계산한 값)로 채운다. 가상 본에 메시 기준을 쓰면, 스켈레톤과 메시의 비율이 다를 때 움직이지 않는 클립에도 차이가 생긴다(UE는 스켈레톤의 `FReferenceSkeleton::RebuildRefSkeleton`이 만든 값을 쓴다). 이 값이 트랙 없는 본과 Skeleton 방식 이동에 쓰인다. 둘째, 리타깃하지 않는다. 셋째, root motion을 뽑지 않는 평가라 root 고정은 `forceRootLock`일 때만 하고, 기준은 스켈레톤 기준 root다.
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

## 7.7 AR4c — 커브 묶음

UE `TBaseBlendedCurve`(`E/Public/Animation/AnimCurveTypes.h:690–944`)·`FNamedValueArrayUtils::Union`(`NamedValueArray.h:255–470`)·`FAnimationRuntime::BlendCurves`(`AnimationRuntime.cpp:230`)·`FRawCurveTracks::EvaluateCurveData`(`AnimCurveTypes.cpp:428`)에 대응한다.

### 7.7.1 형식

```cpp
struct CurveValue { Name name; float value = 0.0f; };

class CurveSet {
public:
    explicit CurveSet(Allocator& allocator) noexcept;
    Span<const CurveValue> Values() const noexcept;      // 이름 순(아래) 정렬, 이름 중복 없음
    uint32 Size() const noexcept;
    float Get(Name name, float fallback = 0.0f) const noexcept;  // 이분 탐색
    bool Contains(Name name) const noexcept;
    Result<void> TrySet(Name name, float value) noexcept;        // 있으면 바꾸고 없으면 끼운다
    void Remove(Name name) noexcept;                              // UE InvalidateCurveWeight
    void Clear() noexcept;
    Result<void> TryReserve(uint32 count) noexcept;
};
```

- 이름 순은 `Name`의 같음 판정과 맞는 순서다(일반 이름은 (domain, id, number), None 계열은 그 앞에 number 순). UE `FName::FastLess`처럼 실행마다 바뀔 수 있는 순서라 저장하지 않는다.
- 머티리얼·morph 표시(UE `ECurveElementFlags`)는 값과 함께 들지 않는다. 쓰는 쪽(AR6 morph 가중)이 스켈레톤 커브 정보(`SkeletonCurveInfo`)로 이름마다 본다. UE는 섞을 때 표시를 OR로 합칠 뿐이라 이름마다 정해진 표시와 결과가 같다.
- 커브 필터(UE `FCurveFilter` — LOD·끈 커브)는 AR6에서 출력 직전에 한다.
- 할당: 합집합은 원소가 늘 수 있으므로 함수가 `Result<void>`를 돌려준다. 함수는 합집합 크기만큼 용량을 먼저 잡은 뒤 값을 쓰므로, 할당에 실패하면 대상은 바뀌지 않는다. 매 프레임 할당을 피하려면 부르는 쪽이 `TryReserve`로 커브 수만큼 잡아 둔다.

### 7.7.2 클립에서 채우기

```cpp
Result<void> EvaluateClipCurveSet(const ClipPlayback& playback, double seconds, CurveSet& out) noexcept;
```

- out을 비우고 재생 데이터의 커브마다 (이름, `curve.Evaluate(seconds)`)를 넣은 뒤 이름 순으로 정렬한다(UE `FCurveUtils::BuildUnsorted` — 모든 float 커브).

### 7.7.3 연산

모두 UE 합집합 규칙이다: 한쪽에만 있는 이름은 다른 쪽 값을 0으로 본다. 결과는 두 묶음의 이름 합집합이다(`Override`만 합집합이 아니다 — out을 source로 바꾼다).

| 함수 | UE | 동작 |
|---|---|---|
| `OverrideCurves(out, source, weight = 1)` | `Override` | out = source. weight가 1과 거의 같지 않으면(\|w − 1\| > 1e-8) 값마다 × weight |
| `AccumulateCurves(target, additive, weight)` | `Accumulate` | weight가 의미 있으면(> 1e-5) target += additive · weight(합집합) |
| `LerpCurves(out, a, b, alpha)` | `Lerp` | \|α\| ≤ 1e-5면 out = a, \|α − 1\| ≤ 1e-5면 out = b, 아니면 합집합 lerp(a, b, α) |
| `LerpCurvesTo(target, other, alpha)` | `LerpTo` | \|α\| ≤ 1e-5면 그대로, \|α − 1\| ≤ 1e-5면 target = other, 아니면 합집합 lerp |
| `LerpValidCurves(out, a, b, alpha)` | `LerpValid` | 둘 다 있으면 lerp, 한쪽만 있으면 그 값(합집합) |
| `LerpValidCurvesTo(target, other, alpha)` | `LerpToValid` | 둘 다 있으면 lerp, other에만 있으면 other 값 |
| `ConvertCurvesToAdditive(target, base)` | `ConvertToAdditive` | target −= base(합집합) |
| `MaxCurves(target, other)`·`MinCurves(target, other)` | `UseMaxValue`·`UseMinValue` | 둘 다 있으면 max·min, other에만 있으면 other 값 |
| `CombineCurves(target, other)` | `Combine` | other에 있는 이름은 other 값으로 덮는다 |
| `CombinePreservedCurves(target, other)` | `CombinePreserved` | target에 없는 이름만 other 값으로 더한다 |
| `BlendCurves(sources, weights, out)` | `FAnimationRuntime::BlendCurves` | 비어 있지 않으면 out = Override(sources[0], w0), 이어서 Accumulate(sources[i], wi) |

- 출력 묶음은 입력 묶음과 같은 객체이면 안 된다(`ROCKS_ASSERT` — UE `check`). 제자리 연산은 `…To`·`Accumulate`·`Convert`·`Max`·`Min`·`Combine` 계열을 쓴다.
- `BlendCurves`: `sources`와 `weights` 길이가 같다(`ROCKS_ASSERT`). 비어 있으면 out을 바꾸지 않는다(UE와 같다). 여러 연산을 이어 하므로 할당에 실패하면 out 내용은 정하지 않는다(그 오류를 돌려준다).

### 7.7.4 additive 클립 커브

```cpp
Result<void> EvaluateAdditiveClipCurves(const ClipPlayback& playback, double seconds,
                                        const AdditiveClipInput& input, CurveSet& out,
                                        CurveSet& baseScratch) noexcept;
```

- UE bake(`AnimCompressionTypes.cpp:303–324`)는 additive 클립의 커브를 `GetBonePose_Additive`의 `OutCurve.ConvertToAdditive(BaseCurve)`로 만든다. 기준 커브는 `Scaled`·`Frame`이면 기준 클립, `LocalFrame`이면 이 클립의 기준 시간(7.6.2절) 커브이고, `RefPose`면 비어 있다(대상 값 그대로).
- 유효하지 않으면(`IsValidAdditive` 거짓) out을 비우고 성공이다(UE `ResetToAdditiveIdentity`는 커브를 건드리지 않고, 비어 있는 커브는 누적해도 바뀌지 않는다). pose와 같이 거짓 판정은 `IsValidAdditive`로 본다.
- 한계(UE 기본 bake와 다른 점): UE 기본 경로(`a.Compression.UseHighFidelityAdditiveCurves = 0`, `AnimCompressionTypes.cpp:333–391`)는 차이를 프레임마다 표본으로 떠서 키로 저장하고(Linear 키, 건너뛴 프레임은 Constant), 모든 프레임에서 차이가 거의 0인 커브는 만들지 않는다. Rocks는 재생 때 연속 시간의 정확한 차이를 계산하고, 차이가 0인 이름도 값 0으로 남긴다. 값은 표본 프레임에서 같고 그 사이에서 키 보간만큼 다르다. 이름이 있느냐가 결과를 바꾸는 연산(`LerpValid`·`Max`·`Min`·`Combine` 계열)만 영향을 받는다. 기준에만 있는 이름은 −기준 값으로 들어간다(UE 기본 경로와 같다. 기본 off인 고충실도 경로는 이런 이름을 버린다).

### 7.7.5 시험(AR4c)

- `CurveSet`: 끼우기·바꾸기·지우기·이분 탐색·정렬 유지, None 계열(번호 없는 NoneDisplay = None, 번호 순)·구조가 틀린 이름(맨 뒤), 용량 실패(`TrySet`·`Accumulate`·`Lerp`·`Override`·클립 채우기 — 대상 그대로).
- 연산마다 합집합(한쪽만 있는 이름 두 방향, 한쪽이 빈 묶음)·손 계산·α 경계(0·1·1e-5)·weight 1 근처·의미 없는 weight.
- `BlendCurves` 셋 가중, 빈 입력.
- 클립에서 채우기(정렬), additive 커브(`RefPose`·`Frame`·`LocalFrame`·유효하지 않음), 시간에 따라 바뀌는 커브의 기준 시간(`Frame`·`LocalFrame`·`Scaled` — `대상(t) − 기준(기준 시간)`).

## 7.8 AR4d — 가중 root motion 누적

`RootMotionAccumulator`(6.3절)에 UE `FRootMotionMovementParams`의 나머지 연산을 더한다. 쓰는 곳은 UE와 같다: 애니메이션 블렌드·그래프가 표본 root motion을 가중으로 모으고(`BlendSpace.cpp:890`·`AnimSync.cpp:99–103`), 인스턴스가 montage 가중 root motion을 더한 뒤 모자란 가중을 항등으로 채운다(`AnimInstance.cpp:904–925`). 이동 쪽은 일부만 꺼내 쓴다(`ConsumeRootMotion`).

| 함수 | UE | 동작 |
|---|---|---|
| `BlendWeight()` | `BlendWeight` | 가중 합이다. `Accumulate`가 처음이면 1, 이어지는 `Accumulate`는 바꾸지 않는다. `Reset()`이면 0 |
| `AccumulateWithBlend(piece, weight)` | `AccumulateWithBlend(FTransform, float)` | 처음이면 누적 = piece · weight(회전 4성분·이동을 곱한다 — 정규화하지 않는다), 가중 = weight. 이어지면 회전 += ±piece.rotation · weight(내적 ≥ 0이면 +, 아니면 − — UE `VectorAccumulateQuaternionShortestPath`), 이동 += piece.translation · weight, 가중 += weight. 매번 scale = 1 |
| `AccumulateWithBlend(other, weight)` | 같은 이름(params) | other에 조각이 있을 때만 위와 같다 |
| `Accumulate(other)` | `Accumulate(params)` | other에 조각이 있을 때만 `Accumulate(other.Transform())` |
| `MakeUpToFullWeight()` | `MakeUpToFullWeight` | 남은 가중 = max(1 − 가중, 0)이 1e-4(UE `UE_KINDA_SMALL_NUMBER`)보다 크면 `AccumulateWithBlend(항등, 남은 가중)`. 그 뒤 회전을 정규화한다(길이² < 1e-8이면 항등 — UE `NormalizeRotation`의 `VectorNormalizeSafe`). 조각이 없어도 UE처럼 동작한다(항등이 들어가 조각이 생긴다) — 조건은 부르는 쪽이 본다 |
| `NormalizeRotation()` | `FTransform::NormalizeRotation` | 회전만 정규화한다(위와 같은 기준). 가중 합을 채우지 않고 넘기는 경로가 쓴다(UE `AnimInstance.cpp:904–910` — proxy가 모은 root motion을 정규화만 해 `Accumulate`) |
| `Consume(alpha)` | `ConsumeRootMotion` | 부분 = (`CurveSlerp`(항등, 회전, α), 이동 · α, scale 1). 누적 = 누적.`RelativeToDiscardShear`(부분)(UE `GetRelativeTransform`), 결과는 부분 하나를 받은 누적기(가중 1). 계약: 회전이 정규화돼 있다(`ROCKS_ASSERT` — UE `check`). 조각 유무는 보지 않는다(UE와 같다) |
| `ScaleTranslation(scale)` | `ScaleRootMotionTranslation` | 이동 × scale |

- 가중 합 사이의 회전은 정규화하지 않은 성분 합이다(UE와 같다). `Transform()`을 그대로 쓰는 쪽은 `MakeUpToFullWeight`나 `NormalizeRotation` 뒤에 읽는다.
- `Consume`의 보간은 Core `CurveSlerp`다(UE `FQuat::Slerp`와 같은 식 — 0.9999 전환, 길이² < 1e-8이면 항등).
- 구현: 함수가 늘어 `Private/RootMotionAccumulator.cpp`로 옮기고 클래스를 모듈 API로 내보낸다.

### 7.8.1 시험(AR4d)

- 첫 가중 조각(정규화하지 않은 회전·이동 × w, 가중 w), 두 조각 0.3·0.7 손 계산(회전 정규화(0.3 q1 + 0.7 q2), 이동 합), 반대 부호 quaternion(최단 경로 — q와 같은 결과).
- `MakeUpToFullWeight`: 부분 가중(항등 × 남은 가중), 남은 가중 ≤ 1e-4와 가중 > 1(항등 없음, 정규화만), 빈 누적기(항등·가중 1·조각 생김).
- 조각 없는 other는 아무것도 바꾸지 않음(`Accumulate`·`AccumulateWithBlend`), scale은 늘 1, `Accumulate`는 가중을 바꾸지 않음, `Reset`은 가중 0.
- 부호 경계: 내적 = 0(항등과 (0, 0, 1, 0))은 더한다.
- `NormalizeRotation`: 회전만 정규화, 가중·이동 그대로.
- `Consume(α)`: 부분 = 손 계산, `MultiplyDiscardShear(남은 것, 부분)` = 원래 누적(차례 합성과 `MakeUpToFullWeight` 뒤 가중 합 둘 다), α = 0·1 경계, 결과 가중 1, 빈 누적기(결과는 항등 조각, 남은 쪽은 조각 없음 그대로), 보간이 `CurveSlerp`와 같음(반각 0.02 rad — 0.9995와 0.9999 사이). `ScaleTranslation`. `Reset` 뒤 항등.

## 7.9 AR4e — 가지 마스크

UE `FAnimNode_LayeredBoneBlend`가 쓰는 런타임 함수들이다. 마스크 가중은 스켈레톤 본 위에서 한 번 만들고(`CreateMaskWeights`), 필요한 본이 바뀔 때 pose 본으로 옮기고(`UpdateCachedBoneData`), 매 프레임 가지 가중을 곱해(`UpdateDesiredBoneWeight`) 여러 pose를 본별로 섞는다(`BlendPosesPerBoneFilter`). 노드(그래프)와 attribute 섞기는 그래프 단계에서 한다.

### 7.9.1 형식

```cpp
struct BoneMaskWeight { int32 sourceIndex = 0; float weight = 0.0f; };   // UE FPerBoneBlendWeight
struct BranchFilter { Name boneName; int32 blendDepth = 0; };            // UE FBranchFilter
struct BlendMaskEntry { Name boneName; float scale = 0.0f; };            // UE FBlendProfileBoneEntry(BlendMask 방식)
enum class PerBoneBlendFlags : uint32 { None = 0, MeshSpaceRotation = 1, MeshSpaceScale = 2, RootSpaceRotation = 4 };
enum class CurveBlendOption : uint8 { Override, DoNotOverride, NormalizeByWeight, BlendByWeight, UseBasePose, UseMaxValue, UseMinValue };
```

- `BranchFilter`는 컴포넌트와 그래프가 저장하는 값이라 `Animation` 모듈의 리플렉션 타입이다(`<Animation/BranchFilter.h>` — AnimationComposition 7.2절).
- `sourceIndex`는 섞을 pose 번호(`blendPoses` 번호)다. 가중 0인 본도 번호는 0이다(UE `AddZeroed`).

### 7.9.2 스켈레톤 본 표·마스크 가중

```cpp
class SkeletonBoneTable;   // BoneCount·RawBoneCount·ParentIndex·BoneName·FindBone
Result<void> BuildSkeletonBoneTable(const Skeleton& skeleton, SkeletonBoneTable& out) noexcept;
Result<void> CreateBranchMaskWeights(const SkeletonBoneTable& table, Span<const Span<const BranchFilter>> poses, Array<BoneMaskWeight>& out) noexcept;
Result<void> CreateBlendMaskWeights(const SkeletonBoneTable& table, Span<const Span<const BlendMaskEntry>> masks, Array<BoneMaskWeight>& out) noexcept;
```

- `SkeletonBoneTable`: UE `USkeleton`의 최종 본 표(`FReferenceSkeleton` — 가상 본 포함)다. 스켈레톤 원본 본 다음에 가상 본을 `virtualBones` 순서대로 잇는다. 가상 본은 원본·대상 이름을 지금까지의 표(원본 본 + 앞 가상 본)에서 찾고, 둘 다 있을 때만 들어가며 부모는 원본이다(3.3절 3과 같은 규칙, UE `RebuildRefSkeleton`). 원본 본 번호는 스켈레톤 본 번호와 같다. 스켈레톤마다 한 번 만들어 두고 마스크 함수가 읽는다(마스크 함수가 매번 표를 만들며 할당하지 않게). `FindBone`은 앞에서부터 첫 같은 이름(Name 비교)이고 없으면 −1이다. 할당 실패면 그 오류이고 out은 그대로다.
- 마스크 가중 out 길이가 표 길이다. 처음에 모두 {0, 0}으로 채운다.
- `CreateBranchMaskWeights`(UE `CreateMaskWeights(FInputBlendPose)` — `AnimationRuntime.cpp:2421–2466`): pose 번호 p 순서, 그 안의 필터 순서로 다음을 한다.
  - 마스크 본 m = 이름으로 찾은 표 번호다(없으면 그 필터를 건너뛴다).
  - 깊이당 증가 = blendDepth ≠ 0이면 1 / blendDepth, 아니면 1이다.
  - m부터 끝까지 본 b마다 깊이 d = b에서 부모를 따라 m까지 간 단계 수다(m 자신은 0, m의 자손이 아니면 건너뛴다 — UE `GetDepthBetweenBones`).
  - 그 본은 sourceIndex = p, weight = clamp(weight + 증가 · (d + 1), 0, 1)이다.
  - 음수 blendDepth는 앞 필터가 준 가중을 깎는다(UE와 같다 — 가지 빼기).
- `CreateBlendMaskWeights`(UE `CreateMaskWeights(UBlendProfile)` — `:2468–2500`): 마스크 번호 k 순서, 항목 순서로 이름을 표에서 찾아 있으면 {k, scale}로 덮는다(clamp하지 않는다). UE의 스켈레톤 재대응(`FSkeletonRemapping`)과 방식 검사(`EBlendProfileMode::BlendMask`)는 부르는 쪽 몫이다(BlendProfile 에셋이 생길 때).
- 할당 실패면 그 오류이고 out 내용은 정하지 않는다.

### 7.9.3 pose 본으로 옮기기·가지 가중 곱하기

```cpp
void MapMaskWeightsToPose(const SkeletonBoneTable& table, const PoseSkeleton& poseSkeleton, Span<const BoneMaskWeight> skeletonWeights, Span<BoneMaskWeight> out) noexcept;
void UpdateDesiredBoneWeights(Span<const BoneMaskWeight> desired, Span<const float> poseWeights, Span<BoneMaskWeight> out) noexcept;
```

- `MapMaskWeightsToPose`(UE `UpdateCachedBoneData`의 `DesiredBoneBlendWeights` — `AnimNode_LayeredBoneBlend.cpp:72–96`): out[b](pose 본 수 길이)는 pose 본 b의 스켈레톤 본 표 번호 가중이다. 메시 본은 `MeshToSkeleton(b)`, 가상 본은 같은 이름의 표 가상 본이다. 대응이 없으면 {0, 0}이다(UE는 `ensure` 뒤 0). 계약(`ROCKS_ASSERT`): skeletonWeights 길이는 표 길이, out 길이는 pose 본 수, table과 poseSkeleton은 같은 스켈레톤에서 만들었다.
- `UpdateDesiredBoneWeights`(UE `UpdateDesiredBoneWeight` — `AnimationRuntime.cpp:1821–1841`): out을 {0, 0}으로 채우고, 본마다 w = poseWeights[desired.sourceIndex] · desired.weight가 의미 있으면(> 1e-5) out = {sourceIndex, w}다. 계약: 길이가 같고 sourceIndex < poseWeights 길이(`ROCKS_ASSERT`).

### 7.9.4 본별 pose 섞기

```cpp
Result<void> BlendPosesPerBoneFilter(const PoseSkeleton& skeleton, Span<const Transform3f> base, Span<const Span<const Transform3f>> blendPoses, Span<const BoneMaskWeight> weights, PerBoneBlendFlags flags, Span<const uint16> bones, Span<Transform3f> out, Span<float> maxPoseWeights, PerBoneBlendScratch& scratch) noexcept;
```

UE `BlendPosesPerBoneFilter`(`AnimationRuntime.cpp:1870–2400`)의 pose 부분이다. `bones` 오름차순(부모 먼저)으로 돈다.

- blendPoses가 비면 out = base(목록 본)이고 maxPoseWeights는 건드리지 않는다(UE 조기 반환).
- 본마다 p = weights[b].sourceIndex, w = clamp(weights[b].weight, 0, 1), maxPoseWeights[p] = max(maxPoseWeights[p], w)(처음에 0으로 채운다).
- local 결과 = w가 의미 없으면 base[b], 전체면 blendPoses[p][b], 아니면 `BlendWith`(UE `FTransform::BlendWith`: 이동·scale lerp, 회전 = 정규화(b · w + a · (내적 ≥ 0 ? 1 : −1) · (1 − w)) — UE `VectorLerpQuat`, 정규화는 길이² < 1e-8이면 항등).
- 회전 방식: `RootSpaceRotation`이 있으면 root 공간(`MeshSpaceRotation`은 무시), 아니면 `MeshSpaceRotation`이면 mesh 공간, 아니면 local이다. scale은 `MeshSpaceScale`이면 mesh 공간이다(UE 분기 순서와 같은 결과).
  - mesh 공간 회전: 원본[b] = 원본[부모] × base[b].회전, 대상[b] = 대상[부모] × blendPoses[p][b].회전(부모 없으면 항등 × — root 공간이면 부모 없는 본의 원본·대상이 항등). 섞인[b] = 의미 없으면 원본, 전체면 대상, 아니면 정규화(FastLerp(원본, 대상, w))(UE `FQuat::FastLerp`: b · w + a · (내적 ≥ 0 ? 1 : −1) · (1 − w)). 부모가 있으면 결과 회전 = 정규화(섞인[부모]⁻¹ × 섞인[b])(UE `FQuat::Normalize` — 길이² < 1e-8이면 항등).
  - mesh 공간 scale: 원본[b] = 원본[부모] · base[b].scale(부모 없으면 1 ·), 대상도 같다. 섞인[b] = 의미 없으면 원본, 전체면 대상, 아니면 lerp. 부모가 있으면 결과 scale = SafeReciprocal(섞인[부모], 1e-8) · 섞인[b](UE `GetSafeScaleReciprocal`).
- `scratch`(`PerBoneBlendScratch`)는 원본·대상·섞인 회전·scale 배열(본 수 길이)이다. 처음 쓸 때(쓰기 전에) 크기를 잡으므로 할당 실패면 그 오류이고 out·maxPoseWeights는 그대로다. mesh·root 공간이 아니면 할당하지 않는다.
- 계약(`ROCKS_ASSERT`): base·out·각 blendPoses·weights 길이는 본 수, maxPoseWeights 길이는 blendPoses 수, sourceIndex < blendPoses 수, out은 base·blendPoses와 다른 버퍼다(UE도 따로다).

### 7.9.5 커브

```cpp
Result<void> BlendCurvesWithOption(Span<const CurveSet* const> sources, Span<const float> weights, CurveBlendOption option, CurveSet& out) noexcept;
Result<void> BlendCurvesPerBoneFilter(const CurveSet& base, Span<const CurveSet* const> blendCurves, Span<const float> maxPoseWeights, CurveBlendOption option, CurveSet& out) noexcept;
```

- `BlendCurvesWithOption`(UE `BlendCurves(…, ECurveBlendOption)` — `AnimationRuntime.cpp:276–345`): 비면 out을 바꾸지 않는다. `BlendByWeight`면 `BlendCurves`, `NormalizeByWeight`면 가중 합이 의미 있을 때(> 1e-5) 가중 / 합으로 `BlendCurves`(아니면 그대로 `BlendCurves`), 나머지는 out = Override(sources[0], weights[0]) 뒤 sources[1…]마다 `UseMaxValue`→`MaxCurves`, `UseMinValue`→`MinCurves`, `DoNotOverride`→`CombinePreservedCurves`, `Override`→`CombineCurves`, `UseBasePose`→없음이다(뒤 묶음의 가중은 쓰지 않는다 — UE와 같다). 정규화 가중은 따로 배열을 만들지 않고 곱하면서 쓴다.
- `BlendCurvesPerBoneFilter`(UE `BlendPosesPerBoneFilter`의 커브 부분): sources = [base, blendCurves…], weights = [1, maxPoseWeights…]로 `BlendCurvesWithOption`이다. blendCurves가 비면 out을 바꾸지 않는다(UE 조기 반환에서 커브를 쓰지 않는다). 계약: blendCurves와 maxPoseWeights 길이가 같다. [base, …] 목록은 만들지 않고 번호로 읽는다(할당·상한 없음 — UE도 상한이 없다).

### 7.9.6 그래프 단계 몫(노드 `LayeredBoneBlend` 때)

- 뼈에 붙은 커브(`CurvePoseSourceIndices`). 그래프가 없는 컴포넌트의 슬롯 레이어는 AnimationComposition 7.2절이 처리한다.
- `RootSpaceRotation`은 노드에서 mesh 공간 회전이 켜졌을 때만 넘긴다(UE `AnimNode_LayeredBoneBlend.cpp:300–311` — 함수 수준에서는 단독도 유효하다).
- 가중이 의미 없는 자식은 평가하지 않고 기준 pose·빈 커브를 쓴다. 의미 있는 자식이 없으면(`bHasRelevantPoses` 거짓) base만 쓴다.

### 7.9.7 시험(AR4e)

- 표: 가상 본 부모·없는 원본 제외, 할당 실패(out 그대로).
- 가지 가중: blendDepth 0(가지 전체 1), 2(자식 0.5·손자 1), 음수(앞 필터 가중 깎기), 없는 이름 건너뜀, 자손 아닌 본 0, 여러 pose(뒤 pose가 sourceIndex를 덮음), 가상 본(부모 = 원본 깊이 + 1), 원본·대상 없는 가상 본은 표에 없음.
- 마스크 가중: 덮기·clamp 안 함·없는 이름.
- pose 옮기기: 메시 본·가상 본(이름)·스켈레톤에 없는 메시 본 0·표에 없는 pose 가상 본(메시에만 있는 본이 원본) 0. (메시가 스켈레톤 중간 본을 빼면 호환 판정이 부모 사슬 불일치로 거부하므로 깊이 차이는 생기지 않는다.)
- 가지 가중 곱: 의미 없는 곱은 {0, 0}.
- pose 섞기: local(0·부분·1), mesh 회전(부모가 돌아도 자식 mesh 회전 유지 — 손 계산), root 공간(root 회전 제외), mesh scale(부모 scale 상쇄·부분 가중), 조합(root 공간 + mesh scale, mesh 회전 + mesh scale), root 본 부분 가중(mesh·root 모드), 부분 본 목록(목록 밖 out 그대로·maxPoseWeights는 목록 본만), 빈 blendPoses, 할당 실패(out 그대로).
- 커브: 방식 일곱(손 계산), 정규화 합이 의미 없을 때(누적 건너뛴 이름 없음), per-bone(최대 가중), 빈 입력.
