#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderMeshPolyte.h>
#include <Renderer/MemoryRenderStreamSource.h>

#if SANDBOX_POLYTE_BUILD
#include <PolyteBuild/PolyteEncode.h>

namespace sandbox {

// 그 자리에서 Polyte로 빌드한 반지름 100 cm 구다(섹션 하나).
//
// 사용 예:
//   PolyteTestMesh mesh(allocator);
//   ok = mesh.Build(96, 192) && polyte.TrackMesh(0, mesh.Desc()).IsOk();
class PolyteTestMesh {
public:
    explicit PolyteTestMesh(rocks::Allocator& allocator) noexcept
        : allocator_(&allocator), encoded_(allocator), tables_(allocator), pageBytes_(allocator),
          rootPages_(allocator), source_(allocator) {
    }

    // 위도 rings칸, 경도 slices칸이다.
    bool Build(rocks::uint32 rings, rocks::uint32 slices) noexcept;

    // 이 메시가 사는 동안만 쓴다.
    rocks::render::RenderMeshPolyteDesc Desc() noexcept;

    rocks::uint32 PageCount() const noexcept {
        return static_cast<rocks::uint32>(encoded_.pages.Size());
    }

    // 렌더러가 소스를 놓았는가다.
    bool IsReleased() const noexcept {
        return source_.IsReleased();
    }

private:
    rocks::Allocator* allocator_;
    rocks::PolyteEncodedMesh encoded_;
    rocks::Array<rocks::uint32> tables_;
    rocks::Array<rocks::uint32> pageBytes_;
    rocks::Array<rocks::uint8> rootPages_;
    rocks::render::MemoryRenderStreamSource source_;
};

} // namespace sandbox
#endif
