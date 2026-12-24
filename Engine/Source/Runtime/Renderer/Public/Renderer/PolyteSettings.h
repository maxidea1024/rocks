#pragma once

#include <Base/Types.h>

namespace rocks::render {

// Polyte의 렌더러 설정이다(Docs/Design/Polyte — CVar render.polyte.*).
struct PolyteSettings {
    // 거짓이면 Polyte가 있는 메시도 대체 메시로 그린다(UE r.Nanite).
    bool enabled = true;
    // 거짓이면 Masked 머티리얼을 쓰는 인스턴스는 대체 메시로 그린다(UE
    // r.Nanite.AllowMaskedMaterials).
    bool allowMasked = true;
    // 스트리밍 page가 쓰는 GPU 메모리(MiB)다. 루트 page는 여기에 넣지 않는다(UE
    // r.Nanite.Streaming.StreamingPoolSize).
    uint32 streamingPoolMb = 512;
};

// 장치가 Polyte를 그릴 수 있는가와, page 버퍼 하나의 최대 byte다(PolyteCapsOf).
struct PolyteCaps {
    bool supported = false;
    uint64 maxBufferBytes = 0;
};

} // namespace rocks::render
