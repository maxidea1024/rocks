## 22. 물리 에셋(개정 80)

UE `UPhysicsAsset`(뼈 body와 constraint)을 Rocks `PhysicsAsset`([물리 모듈](../PhysicsModule/09-Ragdoll/09.03-PhysicsAsset.ko.md) 9.3절)으로 옮기고, 스킨 메시와 천의 참조를 잇는다. 20.3절에 남겼던 것이고, 교환 범위에 넣는 것은 사용자가 확정했다(2026-12-24). 받는 쪽 필드와 값의 뜻은 물리 모듈 9.3절이 정한다. 이 장은 묶음에 실리는 모양과 옮기는 규칙만 정한다. 단계는 UX12a(추출)·UX12b(임포트)·UX12c(참조)다(14장).

### 22.1 추출(UX12a)

1. **범위.** 교환 클래스 `PhysicsAsset`을 2장 범위에 더한다. 설정한 스킨 메시·천의 참조가 Hard 의존이라 닫힘(`-Closure`)이 따라 내보낸다. `PreviewSkeletalMesh`는 soft라 순환이 생기지 않는다.
2. **본문.** `settings`는 UPROPERTY 덤프(11.5절)다. `SkeletalBodySetups`와 `ConstraintSetup`의 원소는 하위 객체라 `{subobject, class, properties}`로 펼쳐진다. `private` UPROPERTY도 이름 그대로 실린다.
3. **`data.collisionDisabledPairs`.** `CollisionDisableTable`은 UPROPERTY가 아니다(`UPhysicsAsset::Serialize`가 따로 쓴다). 키를 `[first, second]`(first < second)로, 사전 순으로 쓴다. body 범위 밖이거나 두 번호가 같은 항목은 UE에서도 뜻이 없으므로 빼고 warning `CollisionPairDropped`를 단다.
4. **`data.constraintDefaults`.** constraint마다 기본 프로필(`FConstraintProfileProperties`) 하나이고 순서는 `ConstraintSetup`과 같다. 템플릿이 null인 자리는 null이다.
   - UE 편집기는 고른 프로필을 `DefaultInstance.ProfileInstance`에 풀어 두고 저장할 때만 기본 값으로 되돌린다(`UPhysicsConstraintTemplate::Serialize`). 기본 값 자체(`DefaultProfile`)는 transient라 덤프에 나오지 않는다.
   - 그래서 `GetConstraintProfilePropertiesOrDefault(NAME_None)`의 값을 따로 쓰고, 덤프에서는 `ProfileInstance`를 뺀다. 편집기에서 어떤 프로필을 고른 채 내보내도 결과가 같다.
5. **golden.** `GoldenCloth.rxbundle`에 `SK_GoldenCloth_PhysicsAsset`을 더한다(12.3절). 값은 생성 스크립트가 넣는다: 종류·응답·감쇠·반복 수·physical animation 프로필, constraint 한계·끊김·프로필, 충돌 끔 쌍. `Golden.rxbundle`에서는 `SK_Column_PhysicsAsset.json`만 새 출력으로 바꾼다. 그 에셋은 blob이 없고 다른 파일이 그 내용을 가리키지 않아, 묶음 전체를 다시 만들 때처럼 GUID가 흔들리지 않는다.
6. **자기 시험.** `RocksExport.PhysicsAssetExtraction`: 엔진 튜토리얼 물리 에셋의 임시 사본에서 body·constraint 수와 이름, 기본 프로필, 고른 프로필과 무관한 결과, 쌍 정렬과 `CollisionPairDropped`, 추출 전후 덤프가 같은지를 본다.

### 22.2 임포트(UX12b)

1. **임포터.** A2f 임포터 `unreal_physics_asset`(id `d80af908-ecfc-4191-b040-1081f9c6eabc`, 버전 1, 출력 `PhysicsAsset`, 옵션 `UnrealExchangeImportOptions`)과 종류별 임포터 표 항목이다. 순서는 다음과 같다: 10.6절 6번 검사 → 값 변환(출력을 만들기 전에 끝낸다) → 경고 → 출력 → 물리 재질 열기 → 볼록 형상 bulk → 필드 쓰기 → 검증(5번) → 태그.
2. **읽기와 경고.** 하위 객체의 값은 `ExchangePhysicsAsset`(Private)이 읽는다. 설정 표(`ExchangePhysicsAssetSettings.h`)는 두 가지에 쓴다: `BodySettings`로 옮기는 이름 대응, 그리고 옮기지 않는 칸의 경고다.
   - `UnsupportedSetting`은 Rocks 필드가 없는 칸이 UE 기본값이 아닐 때만 낸다. body·constraint 안 칸의 경고는 detail이 그 배열(`SkeletalBodySetups`·`ConstraintSetup`)의 행 번호이고, 같은 칸은 에셋에 하나만 낸다(body가 수십 개라 같은 경고가 반복되지 않게).
   - 형상 경고 `UnsupportedCollisionShape`도 종류마다 하나다.
   - 물리 모듈 9.3절 "버리는 UE 값"(에디터 값·solver 설정 등)은 경고하지 않는다. 다만 PMD26 값(투영·소성·질량 조건 등)은 기본값이 아니면 알린다.
3. **body.**
   - 형상은 정적 메시와 같은 코드다(`ExchangeCollision.h` — 5.5절 9번에서 꺼냈다).
   - `DefaultInstance`는 `BodySettings` 전부다. `ObjectType`·`CollisionEnabled`·`CollisionResponses`·`PhysMaterialOverride`는 코드가 읽는다.
   - body setup의 `WalkableSlopeOverride`는 자리가 없어 경고한다. `DefaultInstance` 안의 같은 이름 칸은 옮긴다.
   - `CollisionProfileName`·`PhysicsBlendWeight`는 버린다. 뼈 body에서는 컴포넌트 값이 정한다.
   - `PhysMaterial`이 `references`에 없으면 비운다. 누락은 계획이 이미 알렸다(19.1절 5번).
4. **constraint.**
   - 자식 뼈는 `ConstraintBone1`, 부모 뼈는 `ConstraintBone2`다.
   - frame은 UE `GetRefFrame`과 같다: X = 주축, Y = 부축, Z = 둘의 외적. 저장된 축은 반올림으로 단위·직교에서 조금 벗어날 수 있어 다시 맞춘다. 길이가 0이거나 두 축이 나란하면 `CorruptData`다.
   - 기본 값은 `data.constraintDefaults`, 이름 붙은 값은 `ProfileHandles`에서 온다. 단위는 바꾸지 않는다(각속도 목표도 둘 다 초당 회전 수다).
5. **검증.** 필드를 쓴 뒤 저장하기 전에 `ValidatePhysicsAsset`을 부른다. 위반은 `InvalidSource` / `CorruptData`이고 detail은 body·constraint·쌍 번호다. 겹치는 뼈·joint 이름, 범위 밖 한계 값, 순서가 틀린 쌍, 망가진 볼록 형상이 여기서 걸린다.
6. **오류.** 덤프 모양 위반(값 종류, 모르는 enum 이름, `data` 키 없음, `constraintDefaults` 수가 다름, 정할 수 없는 frame, null인 body·constraint 원소)은 `CorruptBundle` / `CorruptData`다. detail은 body·constraint·쌍 번호이고, 최상위 값이면 행 번호다. null 원소를 건너뛰지 않는 까닭은 번호다: 충돌 끔 쌍과 기본 프로필이 배열 번호를 가리키므로 하나를 빼면 뒤가 모두 어긋난다. 할당 실패는 검증 안에서 나도 `OutOfMemory` 그대로다(덤프가 틀렸다고 알리지 않는다).
7. **재임포트.** 모든 필드를 값으로 다시 쓴다. 편집한 값은 원본 값으로 돌아가고, 줄어든 덤프의 옛 body·constraint·쌍은 남지 않는다.

### 22.3 참조(UX12c)

1. **스킨 메시.** 설정 행 `PhysicsAsset`(34번)이 `Unsupported`에서 참조로 바뀌고 명세 `SkeletalMeshImportSpec::physicsAsset`([메시 에셋](../MeshAnimationAssets/06-SkeletonSkinned.ko.md) 6.7.3절 5, 개정 43)으로 간다. `ShadowPhysicsAsset`은 받는 쪽이 없어 `Unsupported`로 남는다.
2. **천.** 바뀌는 코드가 없다. 천은 이미 `references`에서 찾으므로 같은 실행에서 만든 물리 에셋이 걸린다. 경고 `ClothPhysicsAssetMissing`은 대상이 정말 없을 때만 나온다.
3. **누락.** 묶음과 기존 에셋에 없는 물리 에셋은 비워 둘 수 있는 대상이다. `MissingUnrealDependency` 경고만 내고 메시는 임포트한다(UE도 물리 에셋이 없는 메시를 허용한다).

### 22.4 시험

- 변환(`ExchangePhysicsAssetTests`): 모든 칸의 값, 없는 칸의 기본값, 축 되맞춤, 경고(기본값은 조용함·같은 칸 한 번·행 번호), 형식 거부마다 코드와 detail, 할당 실패.
- 명령(`ExchangePhysicsAssetImportTests`): 물리 재질을 참조하는 작은 묶음의 계획(dry run)과 새 임포트, body·constraint 값과 참조를 고친 뒤 재임포트, 줄어든 덤프의 재임포트, 없는 물리 재질의 경고, 검증 위반마다 그 에셋만 실패.
- 임포터(`ExchangePhysicsAssetImporterTests`): 메모리 문맥에서 할당이 몇 번째에 실패해도 `OutOfMemory`이고 진단이 없음, 타입이 다른 물리 재질의 거부.
- golden: `GoldenCloth`의 물리 에셋 값과 경고 없음, 메시와 천이 그 에셋을 가리킴, 재임포트·쿠킹·로드. `SK_Column` 임포트가 물리 에셋도 만든다.
- 서비스(`SkeletalMeshImport_PhysicsAsset`): 새 임포트·보존·교체·타입이 다름.
