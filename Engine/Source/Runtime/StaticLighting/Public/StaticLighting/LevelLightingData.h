#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/StructRefArray.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lightmap/LightmapAtlas.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>
#include <StaticLightingTypes/LightBakeBackend.h>
#include <StaticLightingTypes/LightBakeQuality.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>

namespace rocks {

// LevelLightingData 형식 판이다(필드 뜻을 바꾸면 올린다 — Docs/Design/Ignis 14.6.4절). 판 2는
// 굽기 설정 snapshot 칸(bakedBackend·bakedQuality·bakedSettings)을 더했다(14.8.1절). 판 3은
// fingerprintVersion·bakedLevels·bakedLevelInstances를 더했다(14.9.10절). 판 4는 인스턴스 항목의
// owner·ownerIsPlacement를 더했다(14.17.3절).
inline constexpr uint32 LevelLightingDataFormatVersion = 4;

// 레벨 하나의 굽기 결과 에셋이다(Docs/Design/Ignis 9.6·14.6.4절 — UE UMapBuildDataRegistry,
// `<레벨>_BuiltData`). 레벨 패키지와 따로 저장되고 LevelAsset.lightingData가 Soft로 가리킨다(결정
// IGD25). atlas 텍스처는 별도 Texture2D 패키지이고 이 에셋이 Hard로 참조한다(결정 IGD24). 레벨
// 인스턴스의 결과도 주 Level의 자료에 든다.
//
// 테이블 규칙(Validate가 확인한다):
// - instances: (key, lod) 오름차순, 중복 없음, key는 0이 아니다. atlas는 NoLightmapAtlas 또는
//   atlases 번호, shadowChannelMask는 bit 0–3만.
// - lights: key 오름차순, 중복 없음, key는 0이 아니다. shadowMapChannel −1–3, 깊이 맵은 비었거나
//   depthSamples byte = sizeX × sizeY × 2.
// - volumes: levelInstance 오름차순(GuidLess), 중복 없음. 층 형식과 byte 수가 차원에 맞고(빈 층
//   허용), brickSize가 0이면 벽돌 층이 모두 빈다.
//
// 에디터 데이터 빌드만 가진 헤더(bakeSceneRevision·checksum·seed·backendVersion·
// levelFingerprint·bakeFingerprint·bakedBackend·bakedQuality·bakedSettings·fingerprintVersion·bakedLevels·bakedLevelInstances)는
// 굽기 재현과 최신성 판단(3.5·12.3·12.5·14.9.10절)에 쓰고 쿠킹 패키지에는 없다. bakedBackend는
// 실제로 쓴 Cpu·Gpu다(Auto는 Validate가 CorruptData로 거부한다).
//
// 사용 예(등록부가 올리기 전):
//   if (auto valid = data.Validate(); !valid) { /* CorruptData — 그 Level은 미구움으로 그린다 */ }
//   const LightmapInstanceEntry* entry = data.FindInstance(key, 0);
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
ROCKS_CLASS()
class ROCKS_STATICLIGHTING_API LevelLightingData final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit LevelLightingData(Allocator& allocator) noexcept
        :
#if ROCKS_WITH_EDITOR_DATA
          backendVersion(allocator), bakedLevels(allocator), bakedLevelInstances(allocator),
#endif
          atlases(allocator), instances(allocator), lights(allocator), volumes(allocator) {
    }

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lighting Data")
    uint32 formatVersion = LevelLightingDataFormatVersion;

    // 게시할 때마다 새로 만드는 번호다(Docs/Design/Ignis 14.16.1절). 같은 id의 자료가 어느 게시의
    // 것인지 가린다. 에디터 화면도 쿠킹한 자료를 읽으므로 쿠킹한 자료에도 남긴다. 이 칸이 생기기
    // 전에 구운 자료면 비어 있다.
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lighting Data") Guid publishId;

#if ROCKS_WITH_EDITOR_DATA
    // 굽기 장면 판(4장 — 입력 장면의 내용 해시)이다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    ContentHash bakeSceneRevision;

    // 결과 checksum(3.5절)이다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    ContentHash checksum;

    // 표본 seed다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data") uint64 seed = 0;

    // 굽기 백엔드 판 문자열이다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    String backendVersion;

    // 레벨 입력 지문(12.5절)이다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    uint64 levelFingerprint = 0;

    // 굽기 전체의 입력 지문이다: World에 있던 모든 Level의 지문과 저품질 라이트맵 여부(14.16.4절).
    // 이 Level의 빛은 다른 Level에도 달렸으므로 최신인지는 이것으로 본다. 0은 모름이다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    uint64 bakeFingerprint = 0;

    // 실제로 쓴 굽기 백엔드다(Cpu·Gpu — 14.8.1절).
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    LightBakeBackend bakedBackend = LightBakeBackend::Cpu;

    // 굽기 품질 등급이다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    LightBakeQuality bakedQuality = LightBakeQuality::Medium;

    // 굽기 때 WorldSettings 굽기 설정 snapshot이다(다시 굽기 판정·재개 manifest 대조 — 12.3절).
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    LightBakeWorldSettings bakedSettings;

    // 항목 지문(instances·lights의 inputFingerprint)의 정의 버전이다(14.9.10절). 지금 정의와 다르면
    // 비교하지 않고 유효로 본다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    uint32 fingerprintVersion = 0;

    // 굽기 때 World에 있던 Level의 에셋 id다(오름차순, Level 인스턴스 제외 — 14.9.10절). 참조가
    // 아니라 id라 Level을 읽게 만들지 않는다. 지금 없는 Level이 있으면 찾지 못한 관련 광원을
    // 지워진 것으로 보지 않는다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    Array<Guid> bakedLevels;

    // 굽기 때 World에 있던 Level 인스턴스의 Guid다(GuidLess 순 — 14.9.10절). 인스턴스 안 광원의
    // 항목도 주 Level 자료에 있으므로, 지금 없는 인스턴스가 있으면 찾지 못한 광원을 지워진 것으로
    // 보지 않는다.
    ROCKS_PROPERTY(EditorOnly, ReadOnly, DisplayOnly, Category = "Lighting Data")
    Array<Guid> bakedLevelInstances;
#endif

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lighting Data")
    StructRefArray<LightmapAtlas> atlases;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lighting Data")
    Array<LightmapInstanceEntry> instances;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lighting Data")
    Array<LightBakeLightEntry> lights;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lighting Data")
    Array<VolumeLightmapEntry> volumes;

    // 테이블 규칙(헤더 주석)과 형식 판을 확인한다. 객체를 바꾸지 않는다. 오류: 형식 판이 다르거나
    // 규칙 위반이면 CorruptData다(읽은 자료의 손상 — 13.8절). 등록부(StaticLightingWorld)는 올리기
    // 전에, 쿠킹 처리기는 쓰기 전에 부른다.
    Result<void> Validate() const noexcept;

    // (key, lod) 인스턴스 결과다(이분 탐색 — LevelLightingSearch.h의 같은 검색). 없으면 null이다.
    // 테이블이 정렬되어 있어야 맞다(Validate 뒤).
    const LightmapInstanceEntry* FindInstance(const LightBakeKey& key, uint32 lod) const noexcept;

    // key 광원 결과다(이분 탐색). 없으면 null이다.
    const LightBakeLightEntry* FindLight(const LightBakeKey& key) const noexcept;

    // levelInstance 몫의 볼륨 라이트맵이다(이분 탐색, 빈 Guid는 이 Level 자신). 없으면 null이다.
    const VolumeLightmapEntry* FindVolume(const Guid& levelInstance) const noexcept;
};

} // namespace rocks
