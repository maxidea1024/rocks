#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/Files/TerrainHeightFileFormat.h>
#include <TerrainTools/Files/TerrainHeightFormatRef.h>

namespace rocks {

// 지형 파일 형식들이다(Docs/Design/Terrain 7.9.5절 — UE ILandscapeEditorModule의
// RegisterHeightmapFileFormat). 만들면 PNG와 R16·RAW가 들어 있다. 다른 모듈이 형식을 더하면
// 파일 고르기 창과 가져오기가 함께 쓴다.
//
// 사용 예:
//   TerrainFileFormatRegistry formats;
//   if (auto ready = formats.AddDefaults(); !ready) { return ready; }
//   const TerrainHeightFormatRef format = formats.FindHeight("Peak.png");
//
// 찾은 형식은 등록부에서 빠져도 쓸 수 있고, 쥔 동안 그 모듈이 내려가지 않는다. 등록부는 소유
// 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainFileFormatRegistry final {
public:
    TerrainFileFormatRegistry() noexcept;

    TerrainFileFormatRegistry(const TerrainFileFormatRegistry&) = delete;
    TerrainFileFormatRegistry& operator=(const TerrainFileFormatRegistry&) = delete;

    // 이 모듈의 형식(PNG, R16·RAW)을 더한다. 오류: AddHeight의 것.
    Result<void> AddDefaults() noexcept;

    // 형식을 더한다. 내려갈 수 있는 모듈은 자기 lease를 주고 Shutdown에서 RemoveHeight를
    // 부른다. lease가 비어 있으면 내려가지 않는 코드로 본다. 오류: 빈 포인터나 확장자 없음
    // InvalidArgument, 이미 있는 확장자 AlreadyExists, 할당 실패 OutOfMemory.
    Result<void> AddHeight(SharedPtr<const TerrainHeightFileFormat> format,
                           ModuleLease lease = {}) noexcept;
    // 더한 형식을 뺀다. 없으면 아무 일도 없다.
    void RemoveHeight(const TerrainHeightFileFormat& format) noexcept;

    // 더한 순서의 형식들이다.
    Span<const TerrainHeightFormatRef> HeightFormats() const noexcept {
        return heights_.View();
    }

    // path의 확장자(대소문자 무시)를 읽는 형식이다. 없으면 비어 있다.
    TerrainHeightFormatRef FindHeight(StringView path) const noexcept;

private:
    Array<TerrainHeightFormatRef> heights_;
};

} // namespace rocks
