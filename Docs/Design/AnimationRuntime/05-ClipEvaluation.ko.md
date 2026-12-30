# 5. AR2 — 클립 평가

쿠킹 클립(`ClipPlayback`)을 시간 t의 local pose로 만든다. UE `UAnimSequence::GetBonePose`(`E/Private/Animation/AnimSequence.cpp:1752`)의 non-additive 경로와 `UE::Anim::Decompression::DecompressPose`(`E/Private/Animation/AnimationDecompression.cpp:42`)에 대응한다. additive 클립(baked additive — 항등 시작·리타깃 일부 생략·mesh 공간 회전 보정)은 AR4다.

## 5.1 클립 연결 `ClipBinding`

클립 하나를 연결(`PoseSkeleton`) 하나에 묶은 값이다. 만들 때 한 번 할당하고(UE `FRetargetSourceCachedData`·트랙 쌍 목록에 대응), 프레임 평가는 읽기만 한다. 만든 뒤 바꾸지 않는다.

```cpp
Result<void> BuildClipBinding(const PoseSkeleton& bones, const Skeleton& skeleton,
                              const ClipPlayback& playback, Name retargetSource,
                              ClipBinding& out, ClipBindingReport& report) noexcept;
```

- 전제: `bones`는 `skeleton`으로 만든 연결이고, `playback`은 `skeleton`의 클립이다(쿠킹 로드 검증 통과). `retargetSource`는 클립의 `AnimationClip::retargetSource`다.
- 검사: `skeleton.bones.bones.Size() != bones.SkeletonBoneCount()`이면 InvalidArgument다. `trackToBone[k]`가 스켈레톤 본 수 이상이면 InvalidArgument다. `trackToBone`과 `tracks` 길이가 다르면 InvalidArgument다. 실패하면 out은 그대로다.
- `report.warnings`는 시작할 때 비운다.
- **리타깃 원본 pose**(UE `UAnimSequence::GetRetargetTransforms` → `USkeleton::GetRefLocalPoses(RetargetSource)` — `E/Private/Animation/Skeleton.cpp:1138`). 이름이 None이면 스켈레톤 기준 pose(`skeleton.bones.referencePose`)다. 이름이 있으면 `skeleton.retargetSources`에서 같은 이름의 pose다. 없으면 스켈레톤 기준 pose를 쓰고 경고 `RetargetSourceMissing`(index 0)을 더한다(UE는 말없이 기준 pose를 쓴다). 원본 pose는 보존 필드라 길이가 스켈레톤 본 수보다 짧을 수 있다. 원본 pose가 필요한 방식(AnimationScaled·AnimationRelative·OrientAndScale)의 트랙 본이 범위 밖이면 UE처럼 리타깃을 건너뛰고(`IsValidIndex` 검사 — `AnimationDecompression.cpp:290·312`, `BoneContainer.cpp:460`) 경고 `RetargetPoseMissingBone`(index = 스켈레톤 본)을 트랙 순서로 더한다. 원본 pose 값은 `RoundToTransform3f`로 쓴다.
- **트랙 표.** 트랙 k마다 `ClipTrackBinding`을 하나 둔다.
  - `bone`: `bones.SkeletonToMesh(trackToBone[k])`. 메시에 없는 본이면 −1이고 평가가 건너뛴다(UE: compact 번호 없음 → 쌍을 만들지 않는다).
  - `mode`: `bones.RetargetMode(bone)`(대상 스켈레톤 방식 — 재매핑이 없으므로 UE `GetBoneTranslationRetargetingMode`의 원본·대상이 같다).
  - 방식별 미리 계산(원본 = 리타깃 원본 pose[스켈레톤 본], 대상 = `bones.ReferenceLocal()[bone]`, 계산은 double, 저장은 float):
    - `AnimationScaled`: |원본 이동| > 1e-4(UE `KINDA_SMALL_NUMBER`)면 `translationScale` = |대상 이동| / |원본 이동|, 아니면 리타깃 없음(`AnimationDecompression.cpp:293–299`).
    - `AnimationRelative`: `rotationDelta` = 원본 회전⁻¹ × 대상 회전, `translationDelta` = 대상 이동 − 원본 이동, `scaleFactor` = 대상 scale · SafeReciprocal(원본 scale)(SafeReciprocal은 |s| ≤ 1e-8이면 0 — `:325–328`).
    - `OrientAndScale`(`BoneContainer.cpp:458–490`): 원본·대상 이동이 성분마다 0.001(UE `BONE_TRANS_RT_ORIENT_AND_SCALE_PRECISION`) 안에서 같으면 리타깃 없음. 아니면 |원본| · |대상|이 1e-8 이하이면(UE `IsNearlyZero`) 리타깃 없음. 아니면 `orientRotation` = FindBetweenNormals(원본 방향, 대상 방향)(Core `math::FindBetweenNormals`), `translationScale` = |대상| / |원본|, `sourceTranslation`·`targetTranslation`을 둔다.
    - `Animation`·`Skeleton`: 미리 계산 없음.
  - 리타깃 없음은 `retarget = false`로 표시한다(그 본은 방식 계산을 건너뛴다).
- **root 트랙.** `trackToBone[k] == 0`인 트랙 번호(없으면 −1)다. UE는 트랙 0이 root라고 본다(`AnimationDecompression.cpp:76` — UE 압축 데이터는 스켈레톤 번호 순). Rocks 쿠킹 트랙은 본 이름 순이라 찾아 둔다. 메시 본 0은 스켈레톤 본 0이다(`MergeBoneHierarchy`가 root 일치를 요구한다).
- **넣지 않는 UE 기능.** UE `GetRetargetTransforms`는 이름이 None이고 클립 자체 리타깃 원본 pose(`RetargetSourceAssetReferencePose` — 원본 메시 기준 pose 사본)가 있으면 그것을 쓴다(`AnimSequence.cpp:2375–2379`). Rocks 클립에는 그 필드가 없다(EditorMetadata 5.16절·UnrealExchange 7장). 리타깃 끄기(`bDisableRetargeting` — 모든 본을 Animation 방식으로, 원본 pose로 시작)와 호환 스켈레톤 원본 방식(`GetUseRetargetModesFromCompatibleSkeleton`)도 넣지 않는다(재매핑이 범위 밖 — 1.1절).
- 질의: `TrackCount()`, `Track(k)`(`const ClipTrackBinding&`), `RootTrack()`, `BoneCount()`(연결 본 수 — 평가가 버퍼 길이를 대조한다), `RootReference()`·`RootToComponent()`(스켈레톤 기준 root와 그 역 — root motion, 6.1절), `ScaledTranslationRatio(b)`(본마다 AnimationScaled 길이 비 — 대응 없는 본·다른 방식·원본 길이 ≤ 1e-4는 1, additive 재생, 7.6.3절 6).

## 5.2 pose 평가 `EvaluateClipPose`

```cpp
struct ClipPoseContext {
    double seconds = 0.0;                  // 클립 시간(반복 접기는 호출자 — AR3)
    ClipInterpolation interpolation = ClipInterpolation::Linear;  // 클립 값 또는 덮어쓰기
    RootMotionSettings rootMotion;         // 클립 값
    bool extractRootMotion = false;        // root motion을 뽑는 재생인가(UE bExtractRootMotion)
};

void EvaluateClipPose(const PoseSkeleton& bones, const ClipBinding& binding,
                      const ClipPlayback& playback, const RequiredBones& required,
                      const ClipPoseContext& context, Span<Transform3f> local,
                      Span<Transform3f> component) noexcept;
```

차례(UE `DecompressPose` 순서):

1. **기준 pose.** 평가 목록(`required.Evaluate()`)의 칸을 기준 local로 둔다(`ResetToReferencePose`). 목록 밖 칸은 칸 계약(3.5절)대로 이미 기준 local이다.
2. **트랙 표본.** 트랙마다 `bone ≥ 0`이고 `required.Contains(bone)`이면 `SampleClipPlayback(playback, k, seconds, interpolation)`(MA 7.5절 8 — UE 키 선택·보간)으로 회전·scale을 쓴다. 이동은 방식이 `Skeleton`이 아니면 쓴다(UE는 `Skeleton` 방식의 이동을 뽑지 않는다 — 기준 이동이 남는다, `:113–115`).
3. **리타깃**(트랙이 있는 본만 — 트랙 없는 본은 기준 pose 그대로, UE와 같다). `retarget`이 참인 본에:
   - `AnimationScaled`: 이동 × `translationScale`.
   - `AnimationRelative`: 회전 = 정규화(회전 × `rotationDelta`), 이동 += `translationDelta`, scale ×= `scaleFactor`(UE `:322–326` — 회전 정규화는 길이 제곱 < 1e-8이면 항등, UE `VectorNormalizeSafe`).
   - `OrientAndScale`: (이동 − `sourceTranslation`)이 성분마다 0.001 이하면 이동 = `targetTranslation`, 아니면 이동 = `orientRotation`.RotateVector(이동) × `translationScale`(`:352–356`).
4. **root 고정.** `(context.extractRootMotion && rootMotion.enable) || rootMotion.forceRootLock`이고 본 0이 평가 목록에 있으면 local[0]을 바꾼다(UE `FRootMotionReset::ResetRootBoneForRootMotion` — `E/Public/Animation/AnimCompressionTypes.h:878`): `RefPose` → 기준 local[0], `FirstFrame` → root 트랙의 시간 0 값(리타깃 없이 표본 그대로 — UE `ExtractRootTrackTransform`, root 트랙이 없으면 기준 local[0]), `Zero` → 항등. UE는 root만 리타깃한 뒤·다른 본 리타깃 전에 고정하지만 root 고정은 본 0만 바꾸므로 순서가 결과를 바꾸지 않는다.
5. **애니메이션된 가상 본.** 가상 본 v(`bones.VirtualBones()` 순서)가 평가 목록에 있으면 local[v.bone] = component[v.target].RelativeToDiscardShear(component[v.source])다. component는 이 함수가 채운다: 먼저 평가 목록의 원본 본(번호 < `RawBoneCount()`)을 `FillComponentSpace` 규칙으로, 이어서 가상 본을 순서대로(local을 정한 뒤 component[v.bone] = MultiplyDiscardShear(local[v.bone], component[v.source]) — 가상 본 사슬이 앞 가상 본의 결과를 쓴다). 원본은 가상 본의 부모라 늘 평가 목록에 있다(부모 채움). 대상이 숨김 제거(`excludedBones`)로 빠졌으면 local[v.bone]은 기준 local 그대로이고 component[v.bone]만 위 식으로 채운다(3.4절 — UE raw 평가도 가상 본·원본·대상이 모두 compact에 있을 때만 계산한다, `BoneContainer.cpp:247–256`). 가상 본이 평가 목록에 없으면 component를 건드리지 않는다.
   - UE와 다른 점: UE는 쿠킹 때 원본 데이터로 가상 본 트랙을 bake하고 런타임에 그 트랙을 보간·리타깃한다(`UAnimSequence` 압축 — 가상 본 GUID). Rocks 쿠킹 클립에는 가상 본 트랙이 없으므로(MA 7.5절 9) 평가된 원본·대상에서 계산한다. 키 위에서는 같은 값이고, 키 사이(보간된 부모에서 계산 대 bake 값 보간)와 리타깃된 메시(리타깃된 원본·대상 기준 대 원본 스켈레톤 기준)에서 조금 다르다. root 고정 뒤에 계산하므로 원본이나 대상이 root일 때도 고정된 root 기준이다.
6. **component 버퍼.** `component`는 작업 버퍼다. 가상 본이 평가 목록에 있으면 원본 본 평가 칸과 가상 본 칸에 이 pose의 component 변환이 남고, 나머지 칸은 정하지 않는다. 섞기(AR4) 뒤 출력(AR6)은 component를 다시 채운다.

- 버퍼: `local`·`component` 길이는 연결 본 수이고 `binding.BoneCount()`와 같아야 한다(호출마다 한 번 `ROCKS_ASSERT` — 1.2절 6). 할당하지 않는다. 스레드: 입력은 읽기만 한다.
- 시간: `seconds` ≤ 0이면 첫 키, 길이 이상이면 마지막 키다(`SampleClipPlayback` 규칙 — NaN은 첫 키). 반복·역재생 접기는 호출자다.
- 정밀도: UE는 double 변환, Rocks는 float이다(1.2절 — 시험 허용 오차 1e-3 cm·1e-4 회전).

## 5.3 커브 평가 `EvaluateClipCurves`

```cpp
void EvaluateClipCurves(const ClipPlayback& playback, double seconds, Span<float> values) noexcept;
```

- `values[i]` = `playback.curves[i].curve.Evaluate(static_cast<float>(seconds))`(UE `FRawCurveTracks::EvaluateCurveData`·압축 커브 — 시간은 float, 외삽은 커브 규칙). 이름은 `playback.curves[i].name`이 짝이다(이름 → 값 결합과 섞기는 AR4).
- 표시(`editable`·`metadata`·`disabled`)와 상관없이 모두 평가한다(UE float 커브 평가는 표시를 보지 않는다 — `disabled`를 건너뛰는 것은 변환 커브뿐, `AnimCurveTypes.cpp:460`).
- 버퍼 길이는 커브 수다(`ROCKS_ASSERT`). 할당하지 않는다.

## 5.4 공개 형식

- `ClipTrackBinding`(한 파일): `int32 bone`, `BoneTranslationRetarget mode`, `bool retarget`, `float translationScale`, `Quat rotationDelta`, `Vec3 translationDelta`, `Vec3 scaleFactor`, `Quat orientRotation`, `Vec3 sourceTranslation`, `Vec3 targetTranslation`.
- `ClipBindingWarningKind { RetargetSourceMissing = 0, RetargetPoseMissingBone = 1 }`, `ClipBindingWarning { kind, index }`, `ClipBindingReport { warnings }`, `ClipBindingWarningName(kind)`.
- `ClipBinding`(클래스 — 할당기를 받는다, 친구 함수 `BuildClipBinding`), `ClipPoseContext`.

## 5.5 시험

- 연결: 트랙 → 메시 본(메시에 없는 스켈레톤 본 −1), root 트랙 찾기(이름 순 트랙에서), 방식별 미리 계산 값(손 계산), OrientAndScale 같은 이동·0 길이 → 리타깃 없음, 리타깃 원본 이름(있음·없음 경고·짧은 pose 경고), 검사 실패(스켈레톤 본 수·트랙 번호 범위·길이 불일치)와 out 그대로, 할당 실패.
- pose: 트랙 없는 본은 기준 pose, 평가 목록 밖 트랙은 쓰지 않음(칸 계약 유지), `Skeleton` 방식은 기준 이동, 방식 넷의 결과(손 계산 — UE 식), 보간(Linear·Step), root 고정 셋 × (extract·force·둘 다 아님), root 트랙 없는 FirstFrame, 가상 본(원본·대상 회전 애니메이션 → 가상 본 component = 대상 component, 사슬 가상 본), 시간 경계(음수·길이 넘음).
- 커브: 시간별 값, 표시 셋과 무관, 빈 커브 목록.
