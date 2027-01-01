#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

// 플러그인 모듈의 타입 번호 파일(`Source/<모듈>/<모듈>.rocksids.json`)을 읽는다
// (Docs/Design/BuildTargets 3.15절 BD63·BD66).
namespace rocks::asset_database_detail {

// 번호 파일에 적힌 타입 하나다.
struct PluginTypeRow {
    TypeId id{};
    // 띄어 쓴 이름이다("Texture Graph").
    String name;
    bool retired = false;
};

// folder(플러그인 폴더) 안 module의 번호 파일 경로를 path에 쓴다. 오류: 할당 실패.
Result<void> MakePluginTypeFilePath(StringView folder, StringView module, String& path) noexcept;

// path의 타입을 rows에 채운다(앞 내용은 비운다). 파일이 없으면(리플렉션이 없는 모듈) 비어 있다.
// 번호를 읽을 수 없는 타입은 rows에서 빼고 그 수를 damaged에 준다(null이면 알리지 않는다).
// 오류: 읽기 실패는 그 코드, 깨진 파일 CorruptData, 할당 실패 OutOfMemory. 실패하면 rows는 비어
// 있다.
Result<void> ReadPluginTypeFile(Allocator& allocator, StringView path, Array<PluginTypeRow>& rows,
                                usize* damaged = nullptr) noexcept;

} // namespace rocks::asset_database_detail
