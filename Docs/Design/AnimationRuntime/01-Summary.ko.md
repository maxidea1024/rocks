# 1. 범위와 결정

## 1.1 범위

CR19가 정한 범위(카탈로그 4절): pose 평가·blend·본 transform·소켓·root motion·LOD별 본 맵·skinning 데이터 전달. 여기에 클립 이벤트 뽑기를 더한다(클립 재생의 일부 — EIP 15절 "notify는 tick·sequence ID를 기록하여 게임 lane에서 정확히 한 번 전달").

넣지 않는 것(뒤 단계·다른 문서): UE Blend Space 대응([애니메이션 블렌드](../AnimationBlend/README.ko.md)), state machine·sync group 재생([애니메이션 그래프](../AnimationGraph/README.ko.md) — EIP 15절 순서상 뒤), UE montage 대응([애니메이션 컴포지션](../AnimationComposition/README.ko.md)), IK·retarget 자산(IK Rig·리타기터), 압축 코덱(ACL — 쿠킹 데이터 v2), 컴포넌트·tick·렌더 연결(CM7·RS12), ragdoll 합성(CM7·PhysicalAnimation), 호환 스켈레톤 사이 재매핑(UE `FSkeletonRemapping` — 호환 스켈레톤 필드는 보존 필드다).

## 1.2 결정

1. **모듈.** 새 Engine Runtime 모듈 `AnimationRuntime`(`Engine/Source/Runtime/AnimationRuntime`). 공개 의존은 `Animation`(스켈레톤·클립)과 `Mesh`(스킨 메시)다. `Mesh`가 `Animation`에 기대므로 메시를 읽는 코드는 `Animation`에 둘 수 없다. UE는 `Engine` 모듈 안(`AnimationRuntime.cpp`·`BonePose.h`·`BoneContainer.h`)이다.
2. **순수 함수와 호출자 버퍼.** 평가·섞기·root motion·이벤트·skinning은 상태 없는 함수다. 입력은 const이고 출력은 호출자가 준 버퍼(`Span`)다. 프레임 경로에서 할당하지 않는다. 같은 입력을 여러 worker가 동시에 읽어도 된다(EIP 15절 "worker는 immutable parameter snapshot과 자기 pose output만 처리"). 할당은 연결 만들기(`PoseSkeleton`)와 버퍼 준비 때만 한다.
3. **본 번호는 메시 본 번호.** pose 배열의 번호는 스킨 메시 본(+ 가상 본) 번호다(UE도 pose는 메시 ref skeleton 기준이다). 클립 트랙은 스켈레톤 본 번호이므로 연결이 스켈레톤 → 메시 대응을 갖는다(UE `FSkeletonToMeshLinkup`).
4. **pose는 전체 길이, 계산은 필요 본만.** pose 배열은 연결의 본 수 그대로이고, 함수는 필요 본 목록(오름차순 — 부모가 늘 앞)만 돈다. UE `FCompactPose`(필요 본만 모은 배열)는 두지 않는다. 번호 변환 표가 없어 메시 번호를 그대로 쓴다. 평가 목록 밖 칸은 늘 기준 local이다(3.5절 칸 계약 — UE `RecalcRequiredBones`와 같다).
5. **본 합성은 UE와 같은 성분별 곱.** 부모·자식 합성과 상대 변환은 UE `FTransform::Multiply`·`GetRelativeTransform`과 같은 성분별 계산이다(비균일 scale과 회전이 만드는 shear는 버린다 — UE와 같은 결과). Core `Transform3`에 `MultiplyDiscardShear`·`RelativeToDiscardShear`를 더한다(3.2절). 기존 `TryMultiply`(행렬 분해·shear 실패)는 씬 계층용으로 그대로 둔다. 본 계층은 squash·stretch로 비균일 scale을 흔히 쓰므로 실패하는 합성은 쓸 수 없다.
6. **잘못된 입력.** 연결 만들기는 메시·스켈레톤이 이미 검증됐다고 보고(로드 검증은 소비자가 부른다 — MA 6.5절), 호환성(부모 사슬)과 개수 상한만 본다. 버릴 수밖에 없는 항목(가상 본·소켓 본이 메시에 없음)은 조용히 넘기지 않고 보고서 경고로 돌려준다(UE는 말없이 건너뛴다). 프레임 함수는 버퍼 길이를 호출마다 한 번 `ROCKS_ASSERT`로 본다(호출자 계약 — 버퍼 길이는 연결의 본 수).
7. **이름 pool.** 메시·스켈레톤·클립의 `Name`은 같은 pool이 발급했다는 전제다(MA `MergeBoneHierarchy`와 같다).
8. **스레드.** 연결(`PoseSkeleton`)은 만든 뒤 바꾸지 않는 값이라 여러 스레드가 읽어도 된다. 에셋 객체는 만들 때만 읽는다(에셋 Registry 소유 스레드).
