// Vitox 0.2.0.74: launcher UI sounds (see launcher_sound.h). One XAudio2 engine of its own (the game audio adapter in the
// core creates a separate one per session), one source voice per sound, PCM straight from launcher_sound_data.cpp.
#include "launcher_sound.h"
#include "common.h"
#include "library_install.h" // 0.3.0.0: Settings > Library > Launcher Sounds

#include <xaudio2.h>

#include <mutex>

using vitox::Log;
using vitox::log_line;

namespace lsnd {
namespace {
std::mutex g_m;
bool g_tried = false;
IXAudio2 *g_engine = nullptr;
IXAudio2MasteringVoice *g_master = nullptr;
IXAudio2SourceVoice *g_voice[3] = {};

bool init_locked() {
    if (g_tried)
        return g_engine != nullptr;
    g_tried = true;
    HRESULT hr = XAudio2Create(&g_engine, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (SUCCEEDED(hr))
        hr = g_engine->CreateMasteringVoice(&g_master);
    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = 48000;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = 48000 * 4;
    for (int i = 0; SUCCEEDED(hr) && i < 3; i++)
        hr = g_engine->CreateSourceVoice(&g_voice[i], &wf);
    if (FAILED(hr)) {
        log_line(Log::Lifecycle, "launcher sound: init failed hr=0x%08X - UI sounds are off", static_cast<unsigned>(hr));
        if (g_engine)
            g_engine->Release();
        g_engine = nullptr;
        return false;
    }
    log_line(Log::Lifecycle, "launcher sound: XAudio2 ready (3 voices, 48 kHz stereo)");
    return true;
}
} // namespace

void play(Sound s) {
    if (!vitox::library_ui_sounds())
        return;
    std::lock_guard<std::mutex> lock(g_m);
    if (s < 0 || s > 2 || !init_locked())
        return;
    IXAudio2SourceVoice *v = g_voice[s];
    v->Stop();
    v->FlushSourceBuffers();
    XAUDIO2_BUFFER b{};
    b.Flags = XAUDIO2_END_OF_STREAM;
    b.AudioBytes = static_cast<UINT32>(k_clips[s].bytes);
    b.pAudioData = reinterpret_cast<const BYTE *>(k_clips[s].pcm);
    if (SUCCEEDED(v->SubmitSourceBuffer(&b)))
        v->Start();
}
} // namespace lsnd
