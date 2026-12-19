#pragma once

#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
struct TargetProfile;
class WorkerScheduler;

namespace shader {

struct ShaderFormatFacts;

} // namespace shader

// 굽기 장면 추출 인자다(Docs/Design/Ignis 14.8.4절).
// - buildLevels: 라이트맵을 굽는 Level이다(굽기 집합). 비면 World에 편입된 Level 전부다. 그 밖
//   Level의 메시는 가림·반사만 한다(OccluderOnly). 광원·하늘·볼륨은 늘 모든 Level에서 모은다.
// - packages: 메시·텍스처 원본을 여는 에디터 패키지 집합이다(필수 — Strata·commandlet의 열린
//   집합). 추출이 새로 연 패키지는 끝에 닫는다.
// - profile: 하늘 cube·IES 텍스처 빌드 규칙(LOD 그룹·형식 대상)의 프로필이다(필수 — Strata와
//   commandlet 모두 호스트 에디터 프로필, 결정 IGD41). 대상 플랫폼 프로필은 주지 않는다(형식 대체가
//   굽기 값을 바꾼다).
// - formats: 셰이더 형식 정의 사실 표다(쿠킹 처리기와 같은 LoadMaterialCookFormats 표 — 호스트가
//   한 번 읽어 넘긴다). 머티리얼 굽기 번역 대상은 profile의 첫 backend 첫 형식 사실이다(14.9.1절,
//   결정 IGD42). 그 형식이 표에 없으면 Error IGN033(detail 1)이다.
// - scheduler: UV 검사·LOD 대조를 나눌 worker다. null이면 차례로 한다(결과는 같다).
//
// 예:
//   BakeExtractOptions options;
//   options.packages = &editorPackages;
//   options.profile = &hostEditorProfile;
//   options.formats = processors.formats.View();
//   options.scheduler = &engine.Workers();
struct BakeExtractOptions {
    Span<const ObjectHandle> buildLevels;
    EditorPackageSet* packages = nullptr;
    const TargetProfile* profile = nullptr;
    Span<const shader::ShaderFormatFacts> formats;
    WorkerScheduler* scheduler = nullptr;
};

} // namespace rocks
