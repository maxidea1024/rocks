#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <StaticLighting/LightingPart.h>
#include <StaticLightingTypes/LevelLightingPayload.h>

namespace rocks {

// 쿠킹한 스트리밍 레벨에서 읽은 조명 몫이다(Docs/Design/Ignis 14.17.6절). 레벨 로더가 만들어
// Level과 함께 World에 넘기고, 조명 등록부가 표를 복사하지 않고 찾는다. 다 만든 뒤에는 바꾸지
// 않는다.
//
// 사용 예(로더):
//   auto made = SharedPtr<LightingPartPayload>::TryMake(allocator, allocator);
//   // worker에서 불러도 된다.
//   auto read = made.Value()->Read(bytes, level.lightingBulk.View());
//   // 아래는 게임 스레드다.
//   made.Value()->SetPackage(Move(levelLease));
//   options.lightingPayload = made.Value();
class ROCKS_STATICLIGHTING_API LightingPartPayload final : public LevelLightingPayload {
public:
    explicit LightingPartPayload(Allocator& allocator) noexcept;
    ~LightingPartPayload() override;

    // payload가 이 타입이면 내려 본 것, 아니면(null 포함) null이다.
    static const LightingPartPayload* From(const LevelLightingPayload* payload) noexcept;

    const void* PayloadType() const noexcept override;

    // 몫의 byte를 풀고 항목을 찾기에 쓰는 값으로 고친다(NormalizeLightmapScaleAdd). 아무
    // 스레드에서나 부른다. 오류: ReadLightingPart와 같다. 실패하면 몫은 빈다.
    Result<void> Read(Span<const uint8> bytes, Span<const BulkDataRef> bulk) noexcept;

    // 인스턴스와 atlas를 버리고 나머지(볼륨)만 남긴다. World에 넘기기 전에만 부른다.
    void DropLightmaps() noexcept;

    // 몫이 든 레벨 패키지의 lease를 맡긴다. 깊이 맵과 볼륨 byte를 이것으로 읽는다. lease를 가지면
    // 게임 스레드에서 소멸시킨다.
    void SetPackage(AssetLease package) noexcept;

    const LightingPart& Part() const noexcept {
        return part_;
    }

    const AssetLease& Package() const noexcept {
        return package_;
    }

private:
    LightingPart part_;
    AssetLease package_;
};

} // namespace rocks

// 레벨 로더가 만든 것을 조명 등록부가 알아보므로 모듈 사이에 같은 키를 export한다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::LightingPartPayload, ROCKS_STATICLIGHTING_API)
