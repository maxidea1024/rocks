#pragma once

#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AnimationTools/AnimationCompositionImportSpec.h>
#include <AssetDatabase/AssetImporter.h>

// 애니메이션 컴포지션 임포트 서비스다(Docs/Design/UnrealExchange 21.5절). 파일 형식을 읽는
// 임포터가 AssetImporter::Import 안에서 AnimationCompositionImportSpec을 만들어 부르면, 서비스가
// Output()으로 받은 AnimationComposition을 채운다.
namespace rocks {

// spec으로 output(context.Output이 준 AnimationComposition)을 채운다. 같은 클립은 clips에 한 번만
// 넣고(처음 나온 순서) 세그먼트가 번호로 가리킨다.
//
// 재임포트(전부터 있던 출력 — context.IsExistingOutput): 스켈레톤·클립·트랙·섹션·커브는 명세 값으로
// 바꾼다. 이벤트·이벤트 트랙·재생 설정은 보존하고, replaceSettingsOnReimport면 명세 값으로 바꾼다.
// 보존하면 명세의 그 값은 만들지도 열지도 않는다.
//
// 파생 컴포지션(spec.parent): 스켈레톤·부모·바꿀 클립만 쓰고, 부모에서 오는 필드는 모두 비운다.
// 부모와 바꿀 클립은 재임포트에서도 늘 명세 값이다. 파생이던 출력을 독립 컴포지션으로 다시
// 임포트하면 지킬 설정이 없으므로 이벤트와 재생 설정도 명세 값으로 채운다.
//
// 경고: 버린 이벤트 속성 EventPropertiesDropped(detail = 합). 채운 뒤
// ValidateAnimationComposition이 처음 찾은 위반은 그 진단 코드(detail = 그 번호, 없으면 0)의
// 경고다. 파생이면 부모와 합치면서 찾은 문제가 먼저고, 그다음 합친 내용을 검증한다. 덜 만든
// 컴포지션도 저장할 수 있어야 하므로 실패로 두지 않는다 — 쿠킹과 로드가 거부한다. 어긴 규칙의
// 이름은 로그에 남고, issue가 null이 아니면 진단을 그대로 받는다(위반이 없으면 기본값).
//
// 오류(진단은 context.Fail): Registry Name pool 없음 InvalidArgument(진단 None), output이
// AnimationComposition이 아님 TypeMismatch(detail 0), 스켈레톤 id·트랙·섹션 없음
// InvalidSetting(detail 0), 클립 id 없음 InvalidSetting(detail = 모든 트랙을 이어 센 세그먼트
// 번호), 이름 intern 실패·커브 null InvalidSetting(detail = 그 목록 안 위치, 블렌드
// 프로필 이름은 blendIn 1, blendOut 2), 파생의 클립 id 없음 InvalidSetting(detail = 바꾸기 번호),
// 부모가 출력 자신임 InvalidSetting(detail 0), 참조 타입이 다름
// TypeMismatch(detail: 스켈레톤 0, blendIn 커브 1, blendOut 커브 2, 클립 3 + 세그먼트 번호,
// 파생이면 부모 1, 대신 쓸 클립 2 + 바꾸기 번호), 편집기 데이터가 없는 빌드의 파생
// Unsupported(진단 None), 참조
// 열기 실패는 문맥의 오류, 할당 실패. 실패하면 output은 부분적으로 바뀔 수 있다(서비스가 출력을
// 버린다 — AssetImporter 계약).
ROCKS_ANIMATIONTOOLS_API Result<void>
ImportAnimationComposition(AssetImportContext& context, ObjectHandle output,
                           const AnimationCompositionImportSpec& spec,
                           AnimationCompositionDiagnostic* issue = nullptr) noexcept;

} // namespace rocks
