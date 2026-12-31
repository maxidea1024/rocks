#pragma once

#include <Base/Types.h>
#include <Platform/Atomics.h>

namespace rocks::render {

// 렌더러가 한 장면에서 Polyte를 어디까지 쓰는가다. view의 렌더 경로는 게임 lane이
// 안다(Docs/Design/Polyte 8.1.1절).
struct RenderPolyteUse {
    // 스킨 메시를 그린다. 장치, 설정, 셰이더가 모두 허락한다.
    bool drawsSkinned = true;
    // Masked 머티리얼도 그린다.
    bool allowsMasked = true;
    // 대체 머티리얼을 쓴다(12.4절). 거짓이면 게임 lane이 대체 머티리얼을 로드하지 않는다.
    bool usesOverrides = true;

    bool operator==(const RenderPolyteUse&) const noexcept = default;
};

// 렌더러가 장면마다 RenderPolyteUse를 적고 게임 lane이 읽는 자리다. RendererFramePacket이 가리킨다.
// 장면 번호를 함께 적으므로, 자리를 다른 장면이 이어 써도 앞 장면의 답을 읽지 않는다.
//
// 사용 예:
//   report.Write(packet.scene.index, use);                      // 렌더 lane, packet마다
//   const RenderPolyteUse use = report.Read(scene.index);       // 게임 lane, 다음 프레임
//
// 스레드: Write와 Read는 어느 스레드에서나 부른다. 다른 자료의 순서를 보장하지 않는다.
// 수명: 이 자리를 실은 packet이 렌더 lane에서 끝날 때까지 살아 있어야 한다.
class RenderPolyteReport {
public:
    void Write(uint32 sceneIndex, RenderPolyteUse use) noexcept {
        value_.Store<platform::MemoryOrder::Relaxed>(
            uint64{sceneIndex} << SceneShift | WrittenBit | (use.drawsSkinned ? SkinnedBit : 0) |
            (use.allowsMasked ? MaskedBit : 0) | (use.usesOverrides ? OverridesBit : 0));
    }

    // 이 장면의 답이 아직 없으면 기본값(모두 그린다)이다.
    RenderPolyteUse Read(uint32 sceneIndex) const noexcept {
        const uint64 value = value_.Load<platform::MemoryOrder::Relaxed>();
        if ((value & WrittenBit) == 0 || static_cast<uint32>(value >> SceneShift) != sceneIndex) {
            return RenderPolyteUse{};
        }

        return RenderPolyteUse{(value & SkinnedBit) != 0, (value & MaskedBit) != 0,
                               (value & OverridesBit) != 0};
    }

private:
    static constexpr uint32 SceneShift = 32;
    static constexpr uint64 WrittenBit = 1u << 0;
    static constexpr uint64 SkinnedBit = 1u << 1;
    static constexpr uint64 MaskedBit = 1u << 2;
    static constexpr uint64 OverridesBit = 1u << 3;

    platform::Atomic<uint64> value_{0};
};

} // namespace rocks::render
