#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

struct TerrainSettings;

namespace editor {

class EditorAssetSession;

} // namespace editor

// 편집기의 layer info 에셋을 만들고 찾는다(Docs/Design/Terrain 8.10.4절 — UE
// UE::Landscape::CreateTargetLayerInfo, FindOrCreateTargetLayerInfo). 에셋을 만든 일은 에셋 기록에
// 남고 레벨의 Transaction에는 들지 않는다. 이름은 에셋 태그(TerrainLayerInfoNameTag)로 본다.
// 태그가 없는 에셋만 열어서 읽는다(태그가 생기기 전에 저장한 것, 이름이 없는 것). 이름의 비교는
// ASCII 대소문자를 가리지 않는다.
//
// 사용 예:
//   const TerrainLayerInfoAssets assets(session, preferences.ProjectSettings());
//   auto found = assets.Find("Grass", folder);
//   if (found && found.Value().IsNull()) {
//       found = assets.Create("Grass", folder);
//   }
//
// 수명: 세션과 설정을 빌린다. 부르는 동안만 만들어 쓴다. 소유 스레드(편집기 UI 스레드) 전용이다.
class TerrainLayerInfoAssets final {
public:
    // session은 열려 있어야 한다. settings는 null일 수 있다(타입의 기본값을 쓴다).
    TerrainLayerInfoAssets(editor::EditorAssetSession& session,
                           const TerrainSettings* settings) noexcept
        : session_(session), settings_(settings) {
    }

    // folder에 layerName의 layer info를 만들고 저장한다. 이름은 TerrainLayerInfoNames의 첫 빈
    // 이름이다. 프로젝트 설정 defaultLayerInfoObject가 있으면 그 사본이고, 그 에셋이 없거나 layer
    // info가 아니면 Warning을 남기고 새 에셋을 만든다. 오류(Error 로그): 쓸 수 없는 폴더나 이름,
    // 빈 이름이 없으면 AlreadyExists, 만들기와 저장의 오류.
    Result<AssetId> Create(StringView layerName, StringView folder) const noexcept;

    // path에 layerName의 layer info를 만들고 저장한다. 내용과 오류는 Create와 같다. 이미 있는
    // 경로는 AlreadyExists다.
    Result<AssetId> CreateAt(StringView layerName, StringView path) const noexcept;

    // folder와 그 아래 폴더에서 layerName의 layer info를 찾는다. 여럿이면 folder에 가장 가까운(폴더
    // 경로가 가장 짧은) 것이고, 그것도 같으면 경로 순서로 앞의 것이다. 구멍 layer의 layer info는
    // 세지 않는다. 없으면 null이다. 오류: folder가 폴더 경로가 아니면 InvalidArgument, 할당 실패.
    Result<AssetId> Find(StringView layerName, StringView folder) const noexcept;

    // Find로 찾고, 없고 createsMissing이면 Create로 만든다. 만들지 않았으면 null일 수 있다.
    // 오류(Error 로그)는 둘의 것이다.
    Result<AssetId> FindOrCreate(StringView layerName, StringView folder,
                                 bool createsMissing) const noexcept;

    // asset이 프로젝트에 있는지다. 지운 에셋을 가리키는 layer는 layer info가 없는 것으로 본다(UE).
    bool Exists(const AssetId& asset) const noexcept;

    // asset이 layerName의 layer info인지다. 오류: 색인에 없으면 NotFound, layer info가 아니면
    // InvalidArgument, 태그 없는 에셋을 열거나 읽지 못한 오류.
    Result<bool> IsNamed(const AssetId& asset, StringView layerName) const noexcept;

    // asset의 layer 이름을 out에 담는다. 태그가 없으면 에셋의 이름이다. 오류: 색인에 없으면
    // NotFound, layer info가 아니면 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> ReadName(const AssetId& asset, String& out) const noexcept;

private:
    // 열어서 읽은 이름이 layerName인지다. 태그가 없을 때 쓴다.
    Result<bool> ReadIsNamed(const AssetId& asset, StringView layerName) const noexcept;
    // 새 에셋을 만들 첫 빈 경로다.
    Result<void> FindFreePath(StringView layerName, StringView folder, String& out) const noexcept;
    // 사본의 원본으로 쓸 수 있는 프로젝트 설정의 경로다. 없으면 비어 있다.
    StringView DefaultSource() const noexcept;

    editor::EditorAssetSession& session_;
    const TerrainSettings* settings_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
