#pragma once

#include <Core/CancelToken.h>
#include <Core/Containers/Span.h>
#include <Ignis/LightBakeSettingOverrides.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BakeExtractCache;
class EditorPackageSet;
class NuggetCache;
class SavedInstanceSourceRegistry;
struct TargetProfile;
class WorkerScheduler;

namespace shader {

struct ShaderFormatFacts;

} // namespace shader

// 표면 평가 작업 자료의 기본 상한이다(14.9.4·14.9.9절).
inline constexpr uint64 BakeTextureWorkingBytes = 2ull << 30;
inline constexpr uint64 BakeSurfaceWorkingBytes = 512ull << 20;

// 굽기 장면 추출 인자다(Docs/Design/Ignis 14.8.4절).
// - buildLevels: 라이트맵을 굽는 Level이다(굽기 집합). 비면 영구 Level을 뺀 전부다. 그 밖
//   Level의 메시는 가림·반사만 한다(OccluderOnly). 영구 Level은 패키지가 없어 넣을 수 없다.
//   광원·하늘·볼륨은 늘 모든 Level에서 모은다. Level 인스턴스의 결과는 주 Level 자료에 넣으므로 주
//   Level을 구울 때 함께 굽는다. 인스턴스를 직접 넣으면 InvalidArgument다.
// - packages: 메시·텍스처 원본을 여는 에디터 패키지 집합이다(필수 — Strata·commandlet의 열린
//   집합). 추출이 새로 연 패키지는 끝에 닫는다.
// - profile: 하늘 cube·IES 텍스처 빌드 규칙(LOD 그룹·형식 대상)의 프로필이다(필수 — Strata와
//   commandlet 모두 호스트 에디터 프로필, 결정 IGD41). 대상 플랫폼 프로필은 주지 않는다(형식 대체가
//   굽기 값을 바꾼다).
// - formats: 셰이더 형식 정의 사실 표다(쿠킹 처리기와 같은 LoadMaterialCookFormats 표 — 호스트가
//   한 번 읽어 넘긴다). 머티리얼 굽기 번역 대상은 profile의 첫 backend 첫 형식 사실이다(14.9.1절,
//   결정 IGD42). 그 형식이 표에 없으면 Error IGN033(detail 1)이다.
// - scheduler: UV 검사·LOD 대조, 텍스처 빌드, 표면 평가를 나눌 worker다. null이면 차례로 한다
//   (결과는 같다).
// - textureWorkingBytes·surfaceWorkingBytes: 머티리얼 표면을 평가하는 동안 함께 두는 텍스처와
// 격자의
//   예상 byte 상한이다. 작으면 여러 번에 나눠 할 뿐 결과는 같다. 하나가 상한을 넘으면 그것 혼자
//   처리한다.
// - nuggets: 머티리얼 표면을 두고 다시 쓰는 에셋 너겟 캐시다(호스트가 연 것 — 결정 IGD60). null이면
//   모두 평가한다(결과는 같다). 캐시 실패는 필수 설정(IsRequired)일 때만 추출 오류다.
// - cache: 추출이 만든 것(메시 빌드, 머티리얼 번역 등)을 간직했다가 다음 추출에서 다시 쓴다.
// null이면
//   모두 새로 만든다(결과는 같다). 추출하는 사이에 에셋이 바뀌어 앞뒤가 다른 판을 읽었으면
//   NotReady다. 그대로 다시 추출하면 된다. 한 cache로 두 추출을 함께 돌리지 않는다.
// - savedInstances: 저장한 자료로 만드는 인스턴스(식생)를 내는 소스의 표다(14.8.11절). 호스트
// 서비스에서
//   꺼내 넘긴다. null이면 그런 인스턴스가 굽기에서 빠진다. 추출하는 동안 바뀌지 않는다.
// - evaluateSurfaces: 거짓이면 머티리얼 표면을 평가하지 않는다. 지문만 필요할 때(구운 결과가
//   최신인지 확인) 쓴다. 지문은 같고, scene.materialSurfaces·instanceSurfaces의 채널이 비어
//   굽기에 넘길 수 없다.
// - supportLowQualityLightmaps: 라이트맵 LQ를 만드는지다(프로젝트 설정 StaticLightingSettings —
//   호스트가 설정 문맥에서 읽어 넘긴다, 14.15.3절).
// - overrides: WorldSettings의 값 대신 쓰는 이번 굽기의 설정이다(14.16.4절).
// - cancel: 단계 사이와, 메시·텍스처·표면·하늘의 작업 하나마다 본다. 취소하면 추출은 Cancelled
// 오류이고 결과는
//   빈다.
//
// 예:
//   BakeExtractOptions options;
//   options.packages = &editorPackages;
//   options.profile = &hostEditorProfile;
//   options.formats = processors.formats.View();
//   options.scheduler = &engine.Workers();
//   options.nuggets = &nuggetCache;
struct BakeExtractOptions {
    Span<const ObjectHandle> buildLevels;
    EditorPackageSet* packages = nullptr;
    const TargetProfile* profile = nullptr;
    Span<const shader::ShaderFormatFacts> formats;
    WorkerScheduler* scheduler = nullptr;
    uint64 textureWorkingBytes = BakeTextureWorkingBytes;
    uint64 surfaceWorkingBytes = BakeSurfaceWorkingBytes;
    NuggetCache* nuggets = nullptr;
    BakeExtractCache* cache = nullptr;
    const SavedInstanceSourceRegistry* savedInstances = nullptr;
    bool evaluateSurfaces = true;
    bool supportLowQualityLightmaps = true;
    LightBakeSettingOverrides overrides;
    CancelToken cancel;
};

} // namespace rocks
