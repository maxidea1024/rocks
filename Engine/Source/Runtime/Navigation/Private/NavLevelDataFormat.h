#pragma once

// 레벨 navigation 데이터의 byte 쓰기다(Docs/Design/Navigation 5.3·8.3절 — 통째로 쓰기와 셀 나누기가
// 같은 칸 순서를 쓴다).
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <Navigation/NavLevelDataKind.h>
#include <Navigation/NavTileCoord.h>
#include <string.h>

namespace rocks::navigation {

// 결정적 byte 쓰기다(little endian). 거짓이면 할당 실패다.
class NavByteWriter {
public:
    explicit NavByteWriter(Array<uint8>& out) noexcept : out_(out) {
    }

    bool Bytes(const void* data, usize size) noexcept {
        return out_.TryAppend(Span<const uint8>(static_cast<const uint8*>(data), size)).IsOk();
    }

    bool U32(uint32 value) noexcept {
        uint8 bytes[4];
        for (int i = 0; i < 4; ++i) {
            bytes[i] = static_cast<uint8>(value >> (8 * i));
        }

        return Bytes(bytes, sizeof(bytes));
    }

    bool I32(int32 value) noexcept {
        return U32(static_cast<uint32>(value));
    }

    bool U64(uint64 value) noexcept {
        return U32(static_cast<uint32>(value)) && U32(static_cast<uint32>(value >> 32));
    }

    bool F32(float value) noexcept {
        uint32 bits = 0;
        memcpy(&bits, &value, sizeof(bits));
        return U32(bits);
    }

    bool F64(double value) noexcept {
        uint64 bits = 0;
        memcpy(&bits, &value, sizeof(bits));
        return U64(bits);
    }

private:
    Array<uint8>& out_;
};

// agent 항목에서 tile 앞까지의 값이다. 모두 빌린 값이다.
struct NavLevelAgentHead {
    StringView name;
    ContentHash fingerprint{};
    Vec3d origin{};
    float tileWidth = 0.0f;
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
    bool hasSurfaces = false;
    // (min, max) 사전순이고 중복이 없다.
    Span<const Box<double>> boxes;
    // (y, x) 순이고 중복이 없다(Main 데이터만).
    Span<const NavTileCoord> streamed;
};

// 머리말(magic·판·종류·agent 수)을 쓴다. 거짓이면 할당 실패다.
bool WriteLevelDataHeader(NavByteWriter& writer, NavLevelDataKind kind, uint32 agentCount) noexcept;

// agent 항목의 앞부분과 tile 수를 쓴다. 부르는 쪽이 바로 뒤에 tile을 tileCount개 쓴다. 거짓이면
// 할당 실패다.
bool WriteLevelDataAgent(NavByteWriter& writer, const NavLevelAgentHead& head,
                         uint32 tileCount) noexcept;

// tile 하나의 앞부분(좌표와 길이)을 쓴다. 부르는 쪽이 tile byte를 byteCount개 쓰고
// WriteLevelDataSurface를 부른다. 거짓이면 할당 실패다.
bool WriteLevelDataTile(NavByteWriter& writer, NavTileCoord coord, uint32 byteCount) noexcept;

// tile 뒤에 누른 표면을 쓴다. 표면이 없으면 길이 0이다. 거짓이면 할당 실패다.
bool WriteLevelDataSurface(NavByteWriter& writer, Span<const uint8> surface) noexcept;

} // namespace rocks::navigation
