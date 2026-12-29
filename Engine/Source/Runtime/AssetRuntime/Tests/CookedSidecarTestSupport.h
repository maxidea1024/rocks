#pragma once

#include "GateStreamedIoTestSupport.h"
#include "LoaderTestSupport.h"

#include <AssetRuntime/PackageWriter.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>

// 쿠킹 패키지의 sidecar를 시험 장면에 두는 도구다. 패키지를 쓸 때 sink를 넘기고, 쓴 뒤 매니페스트
// 항목과 파일을 만든다.
//
// 사용 예:
//   CookedSidecar sidecar(allocator);
//   options.sidecar = &sidecar.sink;
//   Array<uint8> file = Write(allocator, registry, package, options);
//   sidecar.Fill(root, id, manifestEntry);
//   sidecar.AddTo(io, streamedIo);        // sidecar가 없으면 아무것도 하지 않는다
namespace rocks::asset_test {

struct CookedSidecar {
    explicit CookedSidecar(Allocator& allocator) noexcept
        : sink(allocator), bytes(allocator), path(allocator) {
    }

    // 쓴 byte의 크기와 해시를 entry의 kind 칸에 적고 파일 경로를 만든다.
    bool Fill(StringView root, uint64 id, CookedManifestEntry& entry,
              SidecarKind kind = SidecarKind::Streaming) noexcept {
        bytes = sink.Take();
        if (bytes.IsEmpty()) {
            return true;
        }

        const bool optional = kind == SidecarKind::Optional;
        const ContentHash hash = ContentHasher::Hash(bytes.View());
        (optional ? entry.optionalSidecarBytes : entry.sidecarBytes) = bytes.Size();
        (optional ? entry.optionalSidecarHash : entry.sidecarHash) = hash;
        StringBuilder<128> built(bytes.GetAllocator());
        return built.TryAppend(root) && built.TryAppendAscii('/') &&
               AppendCookedSidecarPath(built, FixedId(id), hash, kind) &&
               path.TryAssign(built.View());
    }

    // 파일을 두 IO에 더한다. byte는 빌리므로 이 객체가 io보다 오래 산다.
    bool AddTo(TestPackageIo& io, GateStreamedIo& streamed) const noexcept {
        return bytes.IsEmpty() ||
               (io.Add(path.View(), bytes.View()) && streamed.Add(path.View(), bytes.View()));
    }

    MemoryPackageSink sink;
    Array<uint8> bytes;
    String path;
};

} // namespace rocks::asset_test
