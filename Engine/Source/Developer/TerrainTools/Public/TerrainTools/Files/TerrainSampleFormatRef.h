#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <TerrainTools/Files/TerrainSampleFormat.h>

namespace rocks {

// 등록한 파일 형식 하나와 그 코드가 든 모듈의 lease다(Docs/Design/Terrain 7.9.5절). 쥐고 있는
// 동안 모듈이 내려가지 않으므로, 쓰고 나면 바로 놓는다. 다른 스레드로 옮기거나 복사해도 된다.
//
// 사용 예:
//   TerrainHeightFormatRef format = formats.FindHeight("Peak.png");
//   if (format) { report = format->ReadSizes(files, path, sizes); }
template <class TSample>
struct TerrainSampleFormatRef {
    using Format = TerrainSampleFormat<TSample>;

    TerrainSampleFormatRef() noexcept = default;
    // lease가 비어 있으면 내려가지 않는 코드의 형식이다.
    TerrainSampleFormatRef(SharedPtr<const Format> sampleFormat,
                           ModuleLease moduleLease = {}) noexcept
        : lease(Move(moduleLease)), format(Move(sampleFormat)) {
    }

    TerrainSampleFormatRef(const TerrainSampleFormatRef&) noexcept = default;
    TerrainSampleFormatRef(TerrainSampleFormatRef&&) noexcept = default;

    TerrainSampleFormatRef& operator=(TerrainSampleFormatRef other) noexcept {
        // 앞 형식이 부서진 뒤에 앞 lease를 놓는다(지역 변수는 거꾸로 부서진다).
        const ModuleLease previousLease = Move(lease);
        const SharedPtr<const Format> previous = Move(format);
        lease = Move(other.lease);
        format = Move(other.format);
        return *this;
    }

    ~TerrainSampleFormatRef() = default;

    explicit operator bool() const noexcept {
        return static_cast<bool>(format);
    }

    const Format* operator->() const noexcept {
        return format.Get();
    }

    // format보다 먼저 두어 나중에 부서진다.
    ModuleLease lease;
    SharedPtr<const Format> format;
};

using TerrainHeightFormatRef = TerrainSampleFormatRef<uint16>;
using TerrainWeightFormatRef = TerrainSampleFormatRef<uint8>;

} // namespace rocks
