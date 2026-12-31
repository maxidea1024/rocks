#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/File.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <string.h>

// 글꼴 backend 시험의 공용 도우미다. ICU 데이터(IcuData 부분집합)를 한 번 읽어
// InitializeTextLibraries를 부른다. ICU·HarfBuzz를 쓰는 시험은 모두 먼저 이것을 부른다(할당 hook이
// 첫 사용보다 먼저 걸려야 한다 — Docs/Design/Font 6.8절).
namespace rocks::textlayouttest {

inline constexpr const char* IcuDataPath =
    "Engine/Source/ThirdParty/IcuData/icudata-79.1-rocks/icudt79l.dat";

inline bool ReadTestFile(const char* path, Array<uint8>& out) noexcept {
    platform::File file;
    if (!file.Open(path, platform::FileOpenMode::ReadExisting)) {
        return false;
    }

    uint64 size = 0;
    bool ok = static_cast<bool>(file.Size(size)) &&
              static_cast<bool>(out.TryResize(static_cast<usize>(size)));
    if (ok && size != 0) {
        ok = static_cast<bool>(file.ReadExact(out.Data(), static_cast<usize>(size)).status);
    }

    const bool closed = static_cast<bool>(file.Close());
    return ok && closed;
}

// 처음 부를 때 데이터를 읽어 초기화하고 결과를 기억한다. 초기화한 뒤 읽은 버퍼를 덮어쓰고 푼다 —
// 라이브러리가 자기 복사본을 쓰지 않으면 ICU를 쓰는 시험이 모두 실패한다.
inline bool EnsureTextLibraries() noexcept {
    static const bool ready = [] {
        SystemAllocator allocator;
        Array<uint8> data(allocator);
        if (!ReadTestFile(IcuDataPath, data) || data.Size() == 0) {
            return false;
        }

        const bool initialized = static_cast<bool>(text::InitializeTextLibraries(data.View()));
        memset(data.Data(), 0xCD, data.Size());
        return initialized;
    }();
    return ready;
}

} // namespace rocks::textlayouttest
