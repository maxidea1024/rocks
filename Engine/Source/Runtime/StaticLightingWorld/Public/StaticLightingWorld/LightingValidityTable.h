#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>

namespace rocks {

class LevelLightingData;

#if ROCKS_WITH_EDITOR_DATA

// 레벨 조명 자료 하나의 판정 재료다(Docs/Design/Ignis 14.9.10절 "판정 테이블"). 항목 지문과 관련
// Static 광원은 에디터 패키지에만 있고 등록부가 올린 자료에는 없으므로, 판정하는 쪽이 에디터
// 패키지의 LevelLightingData를 Assign으로 옮겨 두고 LightingValidityProvider::FindTable로 준다.
//
// 사용 예:
//   LightingValidityTable table(allocator);
//   if (auto assigned = table.Assign(data); !assigned) { return assigned; }
//   const LightmapInstanceEntry* entry = table.FindInstance(key, 0);
//
// 찾기 결과는 다음 Assign·파괴까지 유효하다. 스레드 안전하지 않다.
class ROCKS_STATICLIGHTINGWORLD_API LightingValidityTable {
public:
    explicit LightingValidityTable(Allocator& allocator) noexcept
        : bakedLevels_(allocator), bakedLevelInstances_(allocator), instances_(allocator),
          lights_(allocator), volumes_(allocator) {
    }

    // data의 판정 재료를 깊이 복사한다(담고 있던 것은 버린다). data를 바꾸지 않는다. 오류: 형식
    // 판이 다르거나 테이블 규칙 위반이면 CorruptData(LevelLightingData::Validate), 할당 실패.
    // 실패하면 빈 테이블이다.
    Result<void> Assign(const LevelLightingData& data) noexcept;

    // 항목 지문의 정의 버전이다(LevelLightingData::fingerprintVersion).
    uint32 FingerprintVersion() const noexcept {
        return fingerprintVersion_;
    }

    // 자료를 게시한 번호다(LevelLightingData::publishId). 등록부가 올린 자료와 다르면 그 자료는
    // 지난 자료다(14.16.3절). 이 칸이 생기기 전에 구운 자료면 비어 있다.
    const Guid& PublishId() const noexcept {
        return publishId_;
    }

    // 굽기 때 World에 있던 Level의 에셋 id다(오름차순).
    Span<const Guid> BakedLevels() const noexcept {
        return bakedLevels_.View();
    }

    // 굽기 때 World에 있던 Level 인스턴스의 Guid다(GuidLess 순).
    Span<const Guid> BakedLevelInstances() const noexcept {
        return bakedLevelInstances_.View();
    }

    Span<const LightmapInstanceEntry> Instances() const noexcept {
        return instances_.View();
    }

    Span<const VolumeLightmapEntry> Volumes() const noexcept {
        return volumes_.View();
    }

    // (key, lod) 인스턴스 항목이다. 없으면 null이다.
    const LightmapInstanceEntry* FindInstance(const LightBakeKey& key, uint32 lod) const noexcept;

    // key 광원 항목이다. 없으면 null이다.
    const LightBakeLightEntry* FindLight(const LightBakeKey& key) const noexcept;

    // levelInstance 몫 볼륨 항목이다(빈 Guid는 자료를 가진 Level 자신). 없으면 null이다.
    const VolumeLightmapEntry* FindVolume(const Guid& levelInstance) const noexcept;

private:
    void Clear() noexcept;
    Result<void> Copy(const LevelLightingData& data) noexcept;

    uint32 fingerprintVersion_ = 0;
    Guid publishId_;
    Array<Guid> bakedLevels_;
    Array<Guid> bakedLevelInstances_;
    Array<LightmapInstanceEntry> instances_;
    Array<LightBakeLightEntry> lights_;
    Array<VolumeLightmapEntry> volumes_;
};

#endif

} // namespace rocks
