#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <TerrainTools/Files/TerrainHeightFileFormat.h>

namespace rocks {

// 등록한 높이 파일 형식 하나와 그 코드가 든 모듈의 lease다(Docs/Design/Terrain 7.9.5절). 쥐고 있는
// 동안 모듈이 내려가지 않으므로, 쓰고 나면 바로 놓는다. 다른 스레드로 옮기거나 복사해도 된다.
//
// 사용 예:
//   TerrainHeightFormatRef format = formats.FindHeight("Peak.png");
//   if (format) { report = format->ReadSizes(files, path, sizes); }
struct TerrainHeightFormatRef {
    TerrainHeightFormatRef() noexcept = default;
    // lease가 비어 있으면 내려가지 않는 코드의 형식이다.
    TerrainHeightFormatRef(SharedPtr<const TerrainHeightFileFormat> heightFormat,
                           ModuleLease moduleLease = {}) noexcept
        : lease(Move(moduleLease)), format(Move(heightFormat)) {
    }

    TerrainHeightFormatRef(const TerrainHeightFormatRef&) noexcept = default;
    TerrainHeightFormatRef(TerrainHeightFormatRef&&) noexcept = default;

    TerrainHeightFormatRef& operator=(TerrainHeightFormatRef other) noexcept {
        // 앞 형식이 부서진 뒤에 앞 lease를 놓는다(지역 변수는 거꾸로 부서진다).
        const ModuleLease previousLease = Move(lease);
        const SharedPtr<const TerrainHeightFileFormat> previous = Move(format);
        lease = Move(other.lease);
        format = Move(other.format);
        return *this;
    }

    ~TerrainHeightFormatRef() = default;

    explicit operator bool() const noexcept {
        return static_cast<bool>(format);
    }

    const TerrainHeightFileFormat* operator->() const noexcept {
        return format.Get();
    }

    // format보다 먼저 두어 나중에 부서진다.
    ModuleLease lease;
    SharedPtr<const TerrainHeightFileFormat> format;
};

} // namespace rocks
