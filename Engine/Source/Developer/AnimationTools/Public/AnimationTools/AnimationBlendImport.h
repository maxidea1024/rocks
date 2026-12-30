#pragma once

#include <Animation/Blend/AnimationBlendValidation.h>
#include <AnimationTools/AnimationBlendImportSpec.h>
#include <AssetDatabase/AssetImporter.h>

// 애니메이션 블렌드 임포트 서비스다(Docs/Design/UnrealExchange 23.5절). 파일 형식을 읽는 임포터가
// AssetImporter::Import 안에서 AnimationBlendImportSpec을 만들어 부르면, 서비스가 Output()으로
// 받은 AnimationBlend를 채운다.
namespace rocks {

// spec으로 output(context.Output이 준 AnimationBlend)을 채운다. 같은 클립은 clips에 한 번만
// 넣고(처음 나온 순서) 표본이 번호로 가리킨다. 표본의 순서는 바꾸지 않는다.
//
// 재임포트(전부터 있던 출력 — context.IsExistingOutput): 스켈레톤·클립·표본·축은 명세 값으로
// 바꾼다. 재생 설정과 편집기 전용 값은 보존하고, replaceSettingsOnReimport면 명세 값으로 바꾼다.
// 보존할 때 축의 완화 설정(smoothing, smoothingTime, dampingRatio, maxSpeed)은 축 수가 그대로일
// 때만 남는다. 보존한 rateAxis가 없어진 축을 가리키면 None으로 바꾸고, 없어진 축의 분석 설정은
// 지운다.
//
// 경고: 채운 뒤 ValidateAnimationBlend가 처음 찾은 위반은 AnimationBlendNotPlayable(detail = 진단
// 번호, 없으면 0)이다. 덜 만든 블렌드도 저장할 수 있어야 하므로 실패로 두지 않는다 — 쿠킹과 로드가
// 거부한다. 어긴 규칙의 이름은 로그에 남고, issue가 null이 아니면 진단을 그대로 받는다(위반이
// 없으면 기본값).
//
// 오류(진단은 context.Fail): Registry Name pool 없음 InvalidArgument(진단 None), output이
// AnimationBlend가 아님 TypeMismatch(detail 0), 스켈레톤 id 없음·축 수가 범위 밖·분석 설정이 축보다
// 많음 InvalidSetting(detail 0), 표본의 클립 id 없음 InvalidSetting(detail = 표본 번호), 이름
// intern 실패 InvalidSetting(detail = 축, 본별 속도, 분석 설정의 번호, boneProfile은 0), 참조
// 타입이 다름 TypeMismatch(detail: 스켈레톤 0, 클립 1 + 표본 번호), 참조 열기 실패는 문맥의 오류,
// 할당 실패. 실패하면 output은 부분적으로 바뀔 수 있다(서비스가 출력을 버린다 — AssetImporter
// 계약).
ROCKS_ANIMATIONTOOLS_API Result<void>
ImportAnimationBlend(AssetImportContext& context, ObjectHandle output,
                     const AnimationBlendImportSpec& spec,
                     AnimationBlendDiagnostic* issue = nullptr) noexcept;

} // namespace rocks
