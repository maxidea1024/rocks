#pragma once

#include <Core/Math/Vector3.h>
#include <Serialization/StickyArchiveReader.h>
#include <Serialization/StickyArchiveWriter.h>

// 굽기 결과 파일(.rigu·.rigr)이 함께 쓰는 쓰기·읽기다.
namespace rocks::ignis {

class BakeFileWriter final : public StickyArchiveWriter {
public:
    using StickyArchiveWriter::StickyArchiveWriter;

    void U16(uint16 value) noexcept {
        // 낮은 byte가 먼저다.
        constexpr uint32 ByteBits = 8;
        U8(static_cast<uint8>(value));
        U8(static_cast<uint8>(value >> ByteBits));
    }

    void Vector(const Vec3& value) noexcept {
        F32(value.x);
        F32(value.y);
        F32(value.z);
    }
};

class BakeFileReader final : public StickyArchiveReader {
public:
    using StickyArchiveReader::StickyArchiveReader;

    uint16 U16() noexcept {
        constexpr uint32 ByteBits = 8;
        const uint8 low = U8();
        const uint8 high = U8();
        return Failed() ? uint16{0} : static_cast<uint16>(low | (high << ByteBits));
    }

    Vec3 Vector() noexcept {
        const float x = F32();
        const float y = F32();
        const float z = F32();
        return Vec3(x, y, z);
    }
};

} // namespace rocks::ignis
