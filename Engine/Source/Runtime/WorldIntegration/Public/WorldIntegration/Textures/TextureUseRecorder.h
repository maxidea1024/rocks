#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Textures/TextureStreamerTypes.h>

namespace rocks {

// 누가 어느 텍스처를 얼마나 크게 쓰는지 적는 곳이다(Docs/Design/TextureStreaming 5.7.4절). 장면이
// 프리미티브마다 사용자를 하나 두고, TextureStreamer가 이 기록과 관찰 지점으로 상주 mip을 정한다.
//
// 자리를 아는 사용자(AddUser)와 모르는 사용자(AddUnmeasuredUser)가 있다. 모르는 사용자가 하나라도
// 있는 텍스처는 늘 보이는 것으로 치고 모든 mip을 요구한다. 텍스처의 수명과는 상관없다: 기록은
// 텍스처를 읽기 전에 넣어도 되고, 텍스처를 놓은 뒤에도 남는다.
//
// 텍스처를 그리는 쪽은 빠짐없이 적는다. 적힌 쓰임이 하나도 없는 텍스처는 가장 작은 mip만 남는다.
//
// 사용 예(게임 lane):
//   auto user = recorder.AddUser(world, {.bounds = bounds, .margin = reach}, uses.View());
//   ...
//   (void)recorder.MoveUser(user.Value(), {.bounds = moved, .margin = reach});  // 움직였다
//   recorder.RemoveUser(user.Value());                                          // 장면에서 뺐다
//
// 스레드: 게임 lane 전용이다. 수명: 기록하는 쪽보다 오래 산다.
class TextureUseRecorder {
public:
    // 사용자를 하나 더한다. world는 그 사용자가 있는 World의 번호이고, 같은 번호의 관찰 지점하고만
    // 견준다(streaming::StreamingViewpoint::world). 같은 텍스처가 여러 번 있으면 가장 큰 요구가
    // 듣는다. 오류: place나 texelFactor가 틀리거나 texture가 null이면 InvalidArgument, 끝낸 뒤
    // ShuttingDown, 할당 실패 OutOfMemory.
    virtual Result<TextureUserId> AddUser(uint32 world, const TextureUserPlace& place,
                                          Span<const TextureUse> uses) noexcept = 0;
    // 쓰는 텍스처의 목록을 바꾼다. 실패하면 전의 목록이 남는다. 오류는 AddUser와 같고, 죽은 id는
    // StaleHandle이다.
    virtual Result<void> SetUses(TextureUserId user, Span<const TextureUse> uses) noexcept = 0;
    // 자리만 바꾼다. 오류: 틀린 place InvalidArgument, 죽은 id StaleHandle.
    virtual Result<void> MoveUser(TextureUserId user, const TextureUserPlace& place) noexcept = 0;
    // 죽은 id는 무시한다.
    virtual void RemoveUser(TextureUserId user) noexcept = 0;

    // user가 쓰는 텍스처가 지금 필요한 만큼 올라왔는가다. 그리던 모습을 새 모습으로 바꾸기 전에
    // 기다릴 때 쓴다. replaced는 지금 그리고 있는 옛 모습의 사용자다(없으면 null). 옛 모습도 쓰는
    // 텍스처는 화면에 이미 있으므로 기다리지 않는다.
    //
    //   auto next = recorder.AddUser(world, place, newUses.View());
    //   ...프레임마다, 바꿀 때까지:
    //   if (recorder.IsUserSettled(next.Value(), current)) { 새 모습으로 바꾼다. }
    //
    // 한 번 참이 된 텍스처는 카메라가 더 다가와도 다시 기다리지 않는다. 읽지 못하거나 메모리가
    // 모자란 텍스처, 끝낸 뒤, 죽은 id도 참이다. 필요한 크기는 상주 계산이 정하므로 더한 직후에는
    // 거짓일 수 있다. 물체가 오래 바뀌지 않는 일을 막으려면 부르는 쪽이 기다리는 프레임 수에
    // 상한을 둔다.
    // FixedSize 쓰임이 있는 사용자는 다르다: 자기 크기만큼만 기다리고, 그 크기 안에서 mip 수가 바뀔
    // 때마다 다시 기다린다.
    virtual bool IsUserSettled(TextureUserId user, TextureUserId replaced) noexcept = 0;

    // user가 FixedSize로 쓰는 텍스처를 다시 그려야 하는가다. 한 번 그려 두고 오래 쓰는 그림(가상
    // 텍스처의 페이지)이 묻는다. 사용자를 더할 때와 참을 받을 때 그린 것으로 친다.
    // 참인 때는 둘이다.
    // - 그린 뒤로 mip이 늘었다.
    // - 그린 뒤로 mip이 줄었다가 그만큼 또는 그 위로 돌아왔다. 줄어 있던 동안 그린 곳이 흐리다.
    // 둘 다 자기 크기까지만 본다. 사용자의 텍스처가 모두 자리 잡은 뒤에 한 번만 참이고, 참을 주면
    // 그렸다고 적는다. 줄기만 했거나 덜 돌아왔으면 거짓이다. 죽은 id도 거짓이다.
    //
    //   if (recorder.SharperRevision() != seen) {
    //       seen = recorder.SharperRevision();
    //       ...그림마다: if (recorder.TakeSharperTextures(user)) { 다시 그린다. }
    //   }
    virtual bool TakeSharperTextures(TextureUserId user) noexcept = 0;
    // TakeSharperTextures가 참이 될 사용자가 생길 때마다 바뀐다. 같으면 묻지 않아도 된다.
    virtual uint64 SharperRevision() const noexcept = 0;

    // 자리를 모르는 사용자(데칼, 후처리, UI 머티리얼 등)를 하나 더하고 뺀다. 오류: null
    // InvalidArgument, 끝낸 뒤 ShuttingDown, 할당 실패 OutOfMemory. 없는 것을 빼면 무시한다.
    virtual Result<void> AddUnmeasuredUser(AssetId texture) noexcept = 0;
    virtual void RemoveUnmeasuredUser(AssetId texture) noexcept = 0;

protected:
    ~TextureUseRecorder() = default;
};

} // namespace rocks
