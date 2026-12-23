#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <World/World.h>

namespace rocks::editor {

// 셸 장면 프레임마다 갱신을 받는 미리보기다(48.4절 2). 셸은 그리기 바로 앞에 부른다(편집 World
// 갱신과 같은 자리 — 같은 프레임의 변경이 그 그림에 실린다). 미리보기 장면이 구현한다.
class PreviewWorldFrameClient {
public:
    // seconds는 앞 프레임부터 흐른 실제 시간이다(첫 프레임은 0).
    virtual void UpdateFrame(double seconds) noexcept = 0;

protected:
    ~PreviewWorldFrameClient() = default;
};

// 에셋 미리보기 World를 만드는 셸 서비스다(Docs/Design/RocksStrata 48.4절 2 STD303 — UE
// FPreviewScene이 GEngine·GWorld에서 얻는 재료의 자리). 에셋 편집기는 형 등록부·이름 pool·태그
// 사전·바깥 subsystem을 몰라도 된다. 셸이 구현하고 AssetEditorArgs::preview로 준다.
//
// 만든 World는 WorldKind::Preview이고 Initialize가 끝난 상태다. 렌더 장면과 에셋 로드만 바깥에서
// 받는다(스크립트·프로젝트 WorldSettings는 넣지 않는다). BeginPlay하지 않는다. 받은 쪽은
// AddFrameClient로 프레임 갱신을 받아 World::UpdateEditorFrame을 부른다(EditorPreviewScene이
// 한다).
//
// 사용 예(에셋 편집기 공장):
//   if (args.preview.worlds == nullptr || !args.preview.worlds->IsReady()) { ...안내 글... }
//   auto world = args.preview.worlds->MakeWorld("StaticMeshPreview");
//
// 수명: 만든 World를 모두 부순 뒤에 서비스를 부순다(셸은 에셋 편집기 창을 먼저 닫는다). 스레드: 셸
// UI 스레드 전용이다.
class PreviewWorldHost {
public:
    // 장면을 그릴 재료(셸 렌더 장면 연결)가 서 있는가다. 거짓이면 MakeWorld가 NotReady다.
    virtual bool IsReady() const noexcept = 0;

    // 빈 미리보기 World를 만든다. name은 진단 이름이다(World가 복사한다). 오류: 재료가 서지 않음
    // NotReady, World 만들기·Initialize의 오류(할당 실패 OutOfMemory 등 — World는 남지 않는다).
    virtual Result<UniquePtr<World>> MakeWorld(StringView name) noexcept = 0;

    // 프레임 갱신을 받기 시작한다. client는 RemoveFrameClient까지 산다. 갱신 도중에 더하거나 빼도
    // 된다(더한 것은 다음 프레임부터). 오류: 이미 있음 AlreadyExists, 할당 실패 OutOfMemory.
    virtual Result<void> AddFrameClient(PreviewWorldFrameClient& client) noexcept = 0;
    // 프레임 갱신을 그만 받는다. 없는 client는 무시한다.
    virtual void RemoveFrameClient(PreviewWorldFrameClient& client) noexcept = 0;

protected:
    ~PreviewWorldHost() = default;
};

} // namespace rocks::editor
