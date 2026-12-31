#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Foliage/Display/FoliageTypeSource.h>
#include <Object/AssetId.h>

namespace rocks {

namespace editor {

class EditorWorldServices;

} // namespace editor

// 편집기에서 열어 둔 식생 타입을 저장하지 않은 값으로 답한다(Docs/Design/Foliage 11.10절).
// 패키지를 새로 열지 않는다.
//
// 사용 예(편집 World가 열릴 때):
//   subsystem->SetTypeSource(&typeSource);
//
// 수명: services를 빌린다. 스레드: 게임 스레드 전용이다.
class FoliageEditorTypeSource final : public FoliageTypeSource {
public:
    explicit FoliageEditorTypeSource(editor::EditorWorldServices& services) noexcept
        : services_(services) {
    }

    Result<bool> Read(const AssetId& type, const Visitor& visit) noexcept override;

private:
    editor::EditorWorldServices& services_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
