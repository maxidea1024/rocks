#pragma once

#include "CoreMinimal.h"

// 플러그인 자기 시험이다(UnrealExchange 12.2절). commandlet -SelfTest와 UE Automation 시험
// (RocksExport.*)이 같은 함수를 부른다. 각 함수는 실패 설명을 Errors에 더한다(비어 있으면 통과).
namespace RocksExportSelfTest
{
	// BLAKE3 참조 벡터(빈 입력·"abc"·백만 'a')와 조각 경계 무관성(11.3절 — Rocks ContentHasher와 같은 함수).
	void RunBlake3(TArray<FString>& Errors);

	// 11.4절 숫자 서식: 표준 표기, 왕복(같은 비트), 비유한값, 로캘 무관.
	void RunNumberFormat(TArray<FString>& Errors);

	// JSON writer: escape·UTF-8·surrogate, 들여쓰기, 정렬 비교.
	void RunJsonWriter(TArray<FString>& Errors);

	// UPROPERTY 덤프: 시험 구조체의 기대 JSON과 참조 수집, 엔진 에셋 덤프의 결정성.
	void RunPropertyDump(TArray<FString>& Errors);

	// 묶음 writer: blob 경로·중복 건너뜀·크기 검사, 원자적 교체, 묶음 아닌 디렉터리 보호.
	void RunBundleWriter(TArray<FString>& Errors);

	// 엔진 콘텐츠 내보내기: 형식 확인(UE JSON 파서로 다시 읽음)과 두 번 내보낸 bytes 일치(createdUtc 제외).
	void RunExportDeterminism(TArray<FString>& Errors);

	// 텍스처 추출(4.5절): 엔진 텍스처 여러 형식·차원을 내보내 blob마다 FTextureSource 원본 mip(LockMip 경로)과
	// 콘텐츠 해시·bytes·blob 파일 내용을 대조하고, data.source 표와 settings(Source 제외), 손실 원본 표시를 확인한다.
	void RunTextureExtraction(TArray<FString>& Errors);

	// 정적 메시 추출(5.4절): 엔진 메시를 내보내 LOD 수·원본 수·위치 blob·엔진 속성·prepared를 확인하고, 추출 전후의
	// 에셋 덤프·원본 메시 digest·빌드 설정 lightmap 번호가 같은지(12.2절 — prepared가 원본 설정을 바꾸지 않음) 본다.
	void RunStaticMeshExtraction(TArray<FString>& Errors);

	// 스켈레톤·스킨 메시 추출(6.3절): 튜토리얼 스킨 메시와 스켈레톤을 내보내 본 계층(수·이름·부모·리타깃 방식), LOD 수,
	// LOD 0 스킨 가중치 영향 수를 원본과 대조하고 추출 전후 덤프가 같은지 본다.
	void RunSkeletalExtraction(TArray<FString>& Errors);

	// 천 추출(20.1절): 튜토리얼 스킨 메시의 임시 사본에 도우미(URocksExportGoldenLibrary)로 천을 만들어 추출하고
	// 천 수·설정 둘·시뮬레이션 메시 정점 수·칠한 map·GUID와 clothBindings의 순서·천·섹션(묶음의 삼각형 수)을 원본과
	// 대조한다. 추출 전후 덤프가 같은지, 없는 천 바인딩(ClothBindingDropped)과 묶음이 없는 섹션(ClothSectionUnmapped)도 본다.
	void RunClothingExtraction(TArray<FString>& Errors);

	// 애니메이션 추출(7.1절): 튜토리얼 걷기 클립을 내보내 비율·프레임·키 수, 본 트랙 이름·순서, 회전 blob을 데이터
	// 모델 값과 대조하고, settings에 데이터 모델이 없고 추출 전후 덤프가 같은지 본다.
	void RunAnimationExtraction(TArray<FString>& Errors);

	// 본의 속성(7.1절 10번): 여섯 타입과 사용자 struct를 써서 순서, 타입 이름, 키의 수와 값을 본다.
	void RunAttributeExtraction(TArray<FString>& Errors);

	// montage와 커브 추출(21.3–21.4절): golden과 같은 내용의 montage를 만들어 트랙·세그먼트(반복, 역재생, 배율 0),
	// 섹션 연결, 즉시 이벤트, 커브, 클립 참조, 빼는 설정 키를 보고 두 번 추출한 bytes가 같은지 본다.
	void RunMontageExtraction(TArray<FString>& Errors);

	// Blend Space 추출(23.3절): golden과 같은 내용의 1차원·2차원과 빈 조준 블렌드를 내보내 축 수·축 설정·표본(한 장의 시간,
	// 클립 없는 표본, 쓰지 않는 축)·의존·빼는 설정 키를 보고 두 번 추출한 bytes가 같은지, 네 클래스가 범위 안인지 본다.
	void RunBlendSpaceExtraction(TArray<FString>& Errors);

	// IK rig 추출(25.3절): golden과 같은 내용의 rig를 튜토리얼 메시로 만들어 목표, 여섯 솔버의 구조와 값, 뺀 본, 사슬, 빼는
	// 설정 키, 약한 의존 하나(미리 보기 메시)를 보고, 두 번 추출한 bytes가 같은지와 빈 rig를 본다.
	void RunIkRigExtraction(TArray<FString>& Errors);
	void RunIkRetargeterExtraction(TArray<FString>& Errors);

	// Control Rig 추출(28.3절): 작은 rig 둘을 만들어 계층, 변수, 그래프, 올라간 낡은 노드(접은 그래프 안의 것까지), 다른 rig의 함수를
	// 보고, 조립 rig와 UE가 내놓는 모듈을 추출한다. 두 번 추출한 bytes가 같은지, 원본의 그래프와 패키지가 그대로인지도 본다.
	void RunControlRigExtraction(TArray<FString>& Errors);

	// rig 노드의 목록(28.3절): 두 번 만든 bytes가 같은지, 낡은 노드와 그 새 노드, 노드와 dispatch의 핀을 본다.
	void RunRigNodeList(TArray<FString>& Errors);

	// 물리 재질 추출(19.1절): 엔진 기본 물리 재질을 내보내 클래스·1:1 설정 키·SurfaceType 이름·빈 data, 추출 전후 덤프가
	// 같은지, UPhysicalMaterial 범위 안 분류를 본다.
	void RunPhysicalMaterialExtraction(TArray<FString>& Errors);

	// 물리 재질 마스크 추출(19.4절): 임시 마스크에 여덟 색 그림을 넣어 추출하고 설정 값, 그림의 형식·크기·픽셀 blob,
	// MaskTexture가 덤프와 참조에 없음, 두 번 추출한 bytes가 같은지, 추출 전후 덤프가 같은지, 그림이 없는 마스크의 null,
	// 원본이 없는 그림의 진단, 범위 안 분류를 본다.
	void RunPhysicalMaterialMaskExtraction(TArray<FString>& Errors);

	// 물리 에셋 추출(22.1절): 튜토리얼 물리 에셋의 임시 사본에 충돌 끔 쌍·constraint 프로필·편집 중인 프로필 값을 넣어
	// 추출하고, body·constraint 수와 이름, 번호 순 쌍, 프로필 정본(DefaultProfile), 뺀 ProfileInstance, 쓸 수 없는 쌍의
	// CollisionPairDropped, 추출 전후 덤프가 같은지, UPhysicsAsset 범위 안 분류를 본다.
	void RunPhysicsAssetExtraction(TArray<FString>& Errors);

	// 스킨 메시 LOD 설정 에셋 추출(27.1절): 임시 에셋에 LOD 둘을 넣어 추출하고 값, 본 이름, 굽는 클립의 참조, 범위 안
	// 분류, 두 번 추출한 bytes가 같은지, 추출 전후 덤프가 같은지 본다.
	void RunSkeletalMeshLodSettingsExtraction(TArray<FString>& Errors);

	// 지형 grass 종류 추출(23.1절): 임시 grass 종류에 variety 둘(품질 수준 값, 재질 덮어쓰기의 빈 칸, LockXY)을 넣어
	// 추출하고 이름과 값, 엔진 설정을 따르는 usesQualityLevels, 메시와 재질의 Hard 참조, 뺀 옛 필드, 추출 전후 덤프가
	// 같은지, ULandscapeGrassType 범위 안 분류를 본다.
	void RunGrassTypeExtraction(TArray<FString>& Errors);

	// 머티리얼 추출(8.6절): 엔진 머티리얼(함수 호출·이름 있는 reroute·파라미터)·인스턴스 사슬·컬렉션 참조 머티리얼을
	// 내보내 노드 수·이름·연결(입력과 출력 핀)을 UE 그래프와 대조하고, settings에 노드·핀이 펼쳐지지 않았는지, 함수·
	// 컬렉션·부모 참조가 dependencies에 있는지, resolved가 GetAllParametersOfType 결과와 같은지, 추출 전후 덤프가
	// 같은지 본다.
	void RunMaterialExtraction(TArray<FString>& Errors);

	// Substrate 추출(8.8절 6번): Substrate 프로젝트(r.Substrate=True)의 golden 콘텐츠를 내보내 projectSettings.substrate,
	// FrontMaterial 연결 대상, 속성 집합 머티리얼의 MaterialAttributes·FrontMaterial 두 핀, Slab 입력 이름(GetInputName),
	// FrontMaterial 없는 머티리얼이 로드 뒤에도 비었음(숨은 그래프 재작성 없음)을 본다. Substrate가 꺼졌으면 돌지 않고
	// MarkNotRun으로 "not run"을 남긴다.
	void RunSubstrateExtraction(TArray<FString>& Errors);

	// 머티리얼 굽기(8.9절 1·2·8번): golden M_Golden·MI_Golden과 LightFunction 엔진 머티리얼을 작은 크기로 구워 속성 9개
	// 순서·색 공간·크기(상수 1×1, HDR emissive 요청 크기), BaseColor(sRGB)·Roughness(선형) 값, 인스턴스 override 반영,
	// environment, 굽지 않는 영역의 BakeSkipped, 굽기 뒤 모듈 상태 복원을 본다. 렌더링이 안 되면 MarkNotRun으로 남긴다.
	void RunMaterialBaking(TArray<FString>& Errors);

	// 메시 기록 writer의 경계 사례(5.4절 9·11번, 6.3절 11번): 퇴화 다각형(자기 변을 빼고 변 속성을 같이 옮김, 둘레
	// 복원), 정점 영향 12개 초과(상위 12개·재정규화·TooManyInfluences), 정점 0개 메시, 다채널 Name 속성.
	void RunMeshWriterEdgeCases(TArray<FString>& Errors);

	// 환경이 조건을 갖추지 못해 돌지 않은 시험을 기록한다(통과로 세지 않는다). Reason은 "<시험>: not run: <이유>" 꼴이다.
	void MarkNotRun(const FString& Reason);

	// 지금까지 기록한 "not run" 목록을 꺼내고 비운다.
	TArray<FString> TakeNotRun();

	// 위 전부를 돌린다. 실패가 없으면 true다(돌지 않은 시험은 TakeNotRun으로 따로 꺼낸다).
	bool RunAll(TArray<FString>& Errors);
}
