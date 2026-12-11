#include "compat_internal.h"

#include <emscripten.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

using wyd_compat::ComRefBase;
using wyd_compat::TrackAssetFileOpen;
using wyd_compat::WydGuidEquals;

EM_JS(void, WydWebAudioUpload, (int id, const void* data, int byte_length, int channels,
                                int sample_rate, int bits_per_sample), {
  try {
    if (!globalThis.AudioContext && !globalThis.webkitAudioContext) return;
    const state = Module.wydAudio || (Module.wydAudio = {
      context: null,
      buffers: new Map(),
      unlockInstalled: false,
      muted: false
    });
    if (!state.context) {
      const Context = globalThis.AudioContext || globalThis.webkitAudioContext;
      state.context = new Context();
    }
    if (!state.unlockInstalled && typeof document !== 'undefined') {
      const unlock = () => {
        if (state.context && state.context.state === 'suspended') {
          state.context.resume().catch(() => {});
        }
      };
      document.addEventListener('pointerdown', unlock, {capture: true, passive: true});
      document.addEventListener('keydown', unlock, {capture: true, passive: true});
      state.unlockInstalled = true;
    }

    const channelCount = Math.max(1, channels | 0);
    const bytesPerSample = Math.max(1, (bits_per_sample | 0) >> 3);
    const frameCount = Math.floor((byte_length | 0) / (channelCount * bytesPerSample));
    if (frameCount <= 0 || sample_rate <= 0) return;

    const audioBuffer = state.context.createBuffer(channelCount, frameCount, sample_rate | 0);
    const sourceBytes = HEAPU8.subarray(data, data + byte_length);
    for (let channel = 0; channel < channelCount; ++channel) {
      const output = audioBuffer.getChannelData(channel);
      for (let frame = 0; frame < frameCount; ++frame) {
        const sampleOffset = (frame * channelCount + channel) * bytesPerSample;
        if (bits_per_sample === 8) {
          output[frame] = (sourceBytes[sampleOffset] - 128) / 128;
        } else if (bits_per_sample === 16) {
          const lo = sourceBytes[sampleOffset];
          const hi = sourceBytes[sampleOffset + 1];
          let sample = lo | (hi << 8);
          if (sample & 0x8000) sample -= 0x10000;
          output[frame] = sample / 32768;
        }
      }
    }

    const previous = state.buffers.get(id);
    if (previous && previous.source) {
      try { previous.source.stop(); } catch (_) {}
    }
    state.buffers.set(id, {
      buffer: audioBuffer,
      source: null,
      gain: null,
      volume: previous ? previous.volume : 0,
      startedAt: 0,
      offset: 0,
      loop: false,
      playing: false
    });
  } catch (_) {}
});

EM_JS(void, WydWebAudioPlay, (int id, int looping), {
  try {
    const state = Module.wydAudio;
    if (!state || !state.context) return;
    const item = state.buffers.get(id);
    if (!item || !item.buffer) return;
    if (item.source) {
      try { item.source.stop(); } catch (_) {}
    }
    const source = state.context.createBufferSource();
    const gain = state.context.createGain();
    source.buffer = item.buffer;
    source.loop = !!looping;
    gain.gain.value = state.muted
      ? 0
      : (item.volume <= -10000 ? 0 : Math.pow(10, item.volume / 2000));
    source.connect(gain);
    gain.connect(state.context.destination);
    source.onended = () => {
      if (item.source === source && !source.loop) {
        item.source = null;
        item.gain = null;
        item.playing = false;
        item.offset = 0;
      }
    };
    item.source = source;
    item.gain = gain;
    item.loop = !!looping;
    item.playing = true;
    item.startedAt = state.context.currentTime;
    const duration = Math.max(0, item.buffer.duration);
    const offset = duration > 0 ? Math.min(Math.max(0, item.offset), duration) : 0;
    source.start(0, offset);
    if (state.context.state === 'suspended') state.context.resume().catch(() => {});
  } catch (_) {}
});

EM_JS(void, WydWebAudioStop, (int id), {
  const state = Module.wydAudio;
  if (!state) return;
  const item = state.buffers.get(id);
  if (!item) return;
  if (item.source) {
    try { item.source.stop(); } catch (_) {}
  }
  item.source = null;
  item.gain = null;
  item.playing = false;
  item.offset = 0;
});

EM_JS(void, WydWebAudioSetVolume, (int id, int volume), {
  try {
    const state = Module.wydAudio;
    if (!state) return;
    const item = state.buffers.get(id);
    if (!item) return;
    item.volume = volume | 0;
    if (item.gain) {
      item.gain.gain.value = state.muted
        ? 0
        : (item.volume <= -10000 ? 0 : Math.pow(10, item.volume / 2000));
    }
  } catch (_) {}
});

EM_JS(void, WydWebAudioSetPosition, (int id, double seconds), {
  const state = Module.wydAudio;
  if (!state) return;
  const item = state.buffers.get(id);
  if (!item) return;
  if (item.source) {
    try { item.source.stop(); } catch (_) {}
  }
  item.source = null;
  item.gain = null;
  item.playing = false;
  item.offset = Math.max(0, seconds);
});

EM_JS(int, WydWebAudioIsPlaying, (int id), {
  const state = Module.wydAudio;
  if (!state) return 0;
  const item = state.buffers.get(id);
  return item && item.playing ? 1 : 0;
});

EM_JS(double, WydWebAudioPosition, (int id), {
  const state = Module.wydAudio;
  if (!state || !state.context) return 0;
  const item = state.buffers.get(id);
  if (!item) return 0;
  if (!item.playing) return item.offset || 0;
  const elapsed = Math.max(0, state.context.currentTime - item.startedAt);
  if (item.loop && item.buffer.duration > 0) return elapsed % item.buffer.duration;
  return Math.min(elapsed, item.buffer.duration);
});

EM_JS(void, WydWebAudioDelete, (int id), {
  const state = Module.wydAudio;
  if (!state) return;
  const item = state.buffers.get(id);
  if (item && item.source) {
    try { item.source.stop(); } catch (_) {}
  }
  state.buffers.delete(id);
});

EM_JS(int, WydWebAudioResume, (), {
  try {
    const Context = globalThis.AudioContext || globalThis.webkitAudioContext;
    if (!Context) return 0;
    const state = Module.wydAudio || (Module.wydAudio = {
      context: null,
      buffers: new Map(),
      unlockInstalled: false,
      muted: false
    });
    if (!state.context) {
      state.context = new Context();
    }
    if (state.context.state === 'suspended') {
      state.context.resume().catch(() => {});
    }
    return state.context.state === 'running' ? 1 : 2;
  } catch (_) {
    return 0;
  }
});

EM_JS(int, WydWebAudioContextState, (), {
  try {
    const state = Module.wydAudio;
    if (!state || !state.context) return 0;
    if (state.context.state === 'running') return 1;
    if (state.context.state === 'suspended') return 2;
    return 0;
  } catch (_) {
    return 0;
  }
});

EM_JS(void, WydWebAudioSetMuted, (int muted), {
  try {
    const isMuted = !!muted;
    const state = Module.wydAudio || (Module.wydAudio = {
      context: null,
      buffers: new Map(),
      unlockInstalled: false,
      muted: false
    });
    state.muted = isMuted;
    state.buffers.forEach((item) => {
      if (item && item.gain && item.gain.gain) {
        item.gain.gain.value = isMuted
          ? 0
          : (item.volume <= -10000 ? 0 : Math.pow(10, item.volume / 2000));
      }
    });
    if (Module.wydMusic && Module.wydMusic.audio) {
      Module.wydMusic.audio.muted = isMuted;
    }
  } catch (_) {}
});

EM_JS(int, WydWebMusicPlayPath, (const char* path, int volume), {
  if (!path || typeof Audio === 'undefined' || typeof location === 'undefined') return 0;
  let relativePath = UTF8ToString(path).split(String.fromCharCode(92)).join('/');
  while (relativePath.startsWith('./')) relativePath = relativePath.slice(2);
  while (relativePath.startsWith('/')) relativePath = relativePath.slice(1);
  if (!relativePath || relativePath.includes('..')) return 0;

  const previous = Module.wydMusic || null;
  if (previous?.audio) {
    previous.audio.pause();
    previous.audio.removeAttribute('src');
  }
  if (previous?.objectUrl && previous.url) URL.revokeObjectURL(previous.url);

  // The deploy image serves streamed music beside the harness.  The raw
  // developer link directory intentionally keeps MP3s out of the 500+ MiB
  // preload package, so resolve them directly from the source tree when that
  // exact local harness path is being served.
  const localLinkedHarness = location.pathname.toLowerCase().includes(
      '/webclient/client-wasm/build/link/');
  const defaultBase = localLinkedHarness
    ? new URL('../../../../v769ClientRelease/', location.href).href
    : location.href;
  const url = new URL(relativePath, Module.wydMusicBaseUrl || defaultBase).href;
  const audio = new Audio(url);
  audio.loop = true;
  audio.preload = 'auto';
  audio.volume = volume <= -10000 ? 0 : Math.min(1, Math.max(0, Math.pow(10, volume / 2000)));
  audio.muted = Boolean(Module.wydAudio && Module.wydAudio.muted);
  if (previous?.cleanup) previous.cleanup();
  const start = () => audio.play().catch(() => {});
  const cleanup = () => {
    if (typeof document !== 'undefined') {
      document.removeEventListener('pointerdown', start, {capture: true});
      document.removeEventListener('keydown', start, {capture: true});
    }
  };
  Module.wydMusic = {audio, url, objectUrl: false, volume: volume | 0, cleanup};
  audio.addEventListener('error', () => {
    console.warn(`[openwyd-audio] could not stream ${relativePath}`);
  }, {once: true});
  start();
  if (typeof document !== 'undefined') {
    document.addEventListener('pointerdown', start, {once: true, capture: true, passive: true});
    document.addEventListener('keydown', start, {once: true, capture: true, passive: true});
  }
  return 1;
});

EM_JS(void, WydWebMusicStop, (), {
  const music = Module.wydMusic;
  if (!music?.audio) return;
  if (music.cleanup) music.cleanup();
  music.audio.pause();
  music.audio.currentTime = 0;
});

EM_JS(void, WydWebMusicSetVolume, (int volume), {
  const music = Module.wydMusic;
  if (!music) return;
  music.volume = volume | 0;
  if (music.audio) {
    music.audio.volume =
        volume <= -10000 ? 0 : Math.min(1, Math.max(0, Math.pow(10, volume / 2000)));
  }
});

EM_JS(int, WydWebMusicState, (), {
  const music = Module.wydMusic;
  if (!music?.audio) return 0;
  if (!music.audio.paused && !music.audio.ended) return 2;
  return 1;
});

std::atomic<int> g_wydAudioBufferSeed{1};
std::atomic<unsigned int> g_wydAudioBuffersCreated{0};
std::atomic<unsigned int> g_wydAudioUploads{0};
std::atomic<unsigned int> g_wydAudioPlayCalls{0};
std::atomic<unsigned int> g_wydAudioStopCalls{0};
std::atomic<unsigned int> g_wydMusicPlayCalls{0};
std::atomic<unsigned int> g_wydMusicStopCalls{0};
std::atomic<int> g_wydMusicVolume{0};
std::atomic<int> g_wydAudioMuted{0};

class DummyDirectSoundListener final : public IDirectSound3DListener, private ComRefBase {
 public:
  DummyDirectSoundListener() {
    std::memset(&parameters_, 0, sizeof(parameters_));
    parameters_.dwSize = sizeof(parameters_);
    parameters_.vOrientFront.z = 1.0f;
    parameters_.vOrientTop.y = 1.0f;
    parameters_.flDistanceFactor = 1.0f;
    parameters_.flRolloffFactor = 1.0f;
    parameters_.flDopplerFactor = 1.0f;
  }

  HRESULT QueryInterface(REFIID, void** ppvObject) override {
    if (!ppvObject) return E_POINTER;
    *ppvObject = static_cast<IDirectSound3DListener*>(this);
    AddRefImpl();
    return S_OK;
  }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }
  HRESULT GetAllParameters(DS3DLISTENER* parameters) override {
    if (!parameters) return E_POINTER;
    *parameters = parameters_;
    return S_OK;
  }
  HRESULT SetAllParameters(const DS3DLISTENER* parameters, DWORD) override {
    if (!parameters) return E_POINTER;
    parameters_ = *parameters;
    return S_OK;
  }

 private:
  DS3DLISTENER parameters_{};
};

class DummyDirectSoundBuffer final
    : public IDirectSoundBuffer,
      public IDirectSound3DBuffer,
      private ComRefBase {
 public:
  explicit DummyDirectSoundBuffer(const DSBUFFERDESC* description)
      : audio_id_(g_wydAudioBufferSeed.fetch_add(1)) {
    std::memset(&format_, 0, sizeof(format_));
    std::memset(&parameters3d_, 0, sizeof(parameters3d_));
    parameters3d_.dwSize = sizeof(parameters3d_);
    parameters3d_.flMinDistance = 1.0f;
    parameters3d_.flMaxDistance = 1000000000.0f;
    if (description) {
      flags_ = description->dwFlags;
      bytes_.resize(description->dwBufferBytes);
      if (description->lpwfxFormat) format_ = *description->lpwfxFormat;
    }
    ++g_wydAudioBuffersCreated;
  }

  DummyDirectSoundBuffer(const DummyDirectSoundBuffer& other)
      : audio_id_(g_wydAudioBufferSeed.fetch_add(1)),
        flags_(other.flags_),
        format_(other.format_),
        bytes_(other.bytes_),
        volume_(other.volume_),
        parameters3d_(other.parameters3d_) {
    ++g_wydAudioBuffersCreated;
    Upload();
  }

  ~DummyDirectSoundBuffer() override {
    WydWebAudioDelete(audio_id_);
  }

  HRESULT QueryInterface(REFIID iid, void** ppvObject) override {
    if (!ppvObject) return E_POINTER;
    if (WydGuidEquals(iid, IID_IDirectSound3DBuffer)) {
      *ppvObject = static_cast<IDirectSound3DBuffer*>(this);
    } else if (WydGuidEquals(iid, IID_IDirectSound3DListener) &&
               (flags_ & DSBCAPS_PRIMARYBUFFER)) {
      *ppvObject = new DummyDirectSoundListener();
      return S_OK;
    } else {
      *ppvObject = static_cast<IDirectSoundBuffer*>(this);
    }
    AddRefImpl();
    return S_OK;
  }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }

  HRESULT GetStatus(DWORD* status) override {
    if (!status) return E_POINTER;
    *status = WydWebAudioIsPlaying(audio_id_) ? DSBSTATUS_PLAYING : 0;
    return S_OK;
  }
  HRESULT Restore() override { return S_OK; }
  HRESULT SetFormat(const WAVEFORMATEX* format) override {
    if (!format) return E_POINTER;
    format_ = *format;
    Upload();
    return S_OK;
  }
  HRESULT SetVolume(LONG volume) override {
    volume_ = std::max<LONG>(-10000, std::min<LONG>(0, volume));
    WydWebAudioSetVolume(audio_id_, volume_);
    return S_OK;
  }
  HRESULT SetCurrentPosition(DWORD position) override {
    const double seconds =
        format_.nAvgBytesPerSec ? static_cast<double>(position) / format_.nAvgBytesPerSec : 0.0;
    WydWebAudioSetPosition(audio_id_, seconds);
    return S_OK;
  }
  HRESULT GetCurrentPosition(DWORD* playCursor, DWORD* writeCursor) override {
    const DWORD position = format_.nAvgBytesPerSec
        ? static_cast<DWORD>(WydWebAudioPosition(audio_id_) * format_.nAvgBytesPerSec)
        : 0;
    if (playCursor) *playCursor = std::min<DWORD>(position, bytes_.size());
    if (writeCursor) *writeCursor = std::min<DWORD>(position, bytes_.size());
    return S_OK;
  }
  HRESULT Lock(
      DWORD offset,
      DWORD bytes,
      void** audioPtr1,
      DWORD* audioBytes1,
      void** audioPtr2,
      DWORD* audioBytes2,
      DWORD) override {
    if (!audioPtr1 || !audioBytes1 || offset > bytes_.size()) return E_INVALIDARG;
    if (bytes == 0) bytes = static_cast<DWORD>(bytes_.size());
    const DWORD firstBytes =
        std::min<DWORD>(bytes, static_cast<DWORD>(bytes_.size() - offset));
    *audioPtr1 = bytes_.empty() ? nullptr : bytes_.data() + offset;
    *audioBytes1 = firstBytes;
    if (audioPtr2) *audioPtr2 = bytes > firstBytes && !bytes_.empty() ? bytes_.data() : nullptr;
    if (audioBytes2) *audioBytes2 = bytes > firstBytes ? bytes - firstBytes : 0;
    return S_OK;
  }
  HRESULT Unlock(void*, DWORD, void*, DWORD) override {
    Upload();
    return S_OK;
  }
  HRESULT Play(DWORD, DWORD, DWORD flags) override {
    ++g_wydAudioPlayCalls;
    WydWebAudioPlay(audio_id_, (flags & DSBPLAY_LOOPING) != 0);
    return S_OK;
  }
  HRESULT Stop() override {
    ++g_wydAudioStopCalls;
    WydWebAudioStop(audio_id_);
    return S_OK;
  }

  HRESULT GetAllParameters(DS3DBUFFER* parameters) override {
    if (!parameters) return E_POINTER;
    *parameters = parameters3d_;
    return S_OK;
  }
  HRESULT SetAllParameters(const DS3DBUFFER* parameters, DWORD) override {
    if (!parameters) return E_POINTER;
    parameters3d_ = *parameters;
    return S_OK;
  }

 private:
  void Upload() {
    if (bytes_.empty() || format_.nChannels == 0 || format_.nSamplesPerSec == 0 ||
        (format_.wBitsPerSample != 8 && format_.wBitsPerSample != 16)) {
      return;
    }
    WydWebAudioUpload(
        audio_id_,
        bytes_.data(),
        static_cast<int>(bytes_.size()),
        format_.nChannels,
        format_.nSamplesPerSec,
        format_.wBitsPerSample);
    WydWebAudioSetVolume(audio_id_, volume_);
    ++g_wydAudioUploads;
  }

  int audio_id_ = 0;
  DWORD flags_ = 0;
  WAVEFORMATEX format_{};
  std::vector<unsigned char> bytes_;
  LONG volume_ = 0;
  DS3DBUFFER parameters3d_{};
};

class DummyDirectSound8 final : public IDirectSound8, private ComRefBase {
 public:
  HRESULT QueryInterface(REFIID, void** ppvObject) override { return QueryInterfaceImpl(ppvObject); }
  ULONG AddRef() override { return AddRefImpl(); }
  ULONG Release() override { return ReleaseImpl(); }
  HRESULT SetCooperativeLevel(HWND, DWORD) override { return S_OK; }
  HRESULT CreateSoundBuffer(
      const DSBUFFERDESC* description,
      IDirectSoundBuffer** buffer,
      IUnknown*) override {
    if (!description || !buffer) return E_INVALIDARG;
    *buffer = new DummyDirectSoundBuffer(description);
    return S_OK;
  }
  HRESULT DuplicateSoundBuffer(
      IDirectSoundBuffer* original,
      IDirectSoundBuffer** duplicate) override {
    if (!original || !duplicate) return E_INVALIDARG;
    auto* source = static_cast<DummyDirectSoundBuffer*>(original);
    *duplicate = new DummyDirectSoundBuffer(*source);
    return S_OK;
  }
};


}  // namespace

extern "C" {

HRESULT DirectSoundCreate8(const GUID*, LPDIRECTSOUND8* ppDS8, IUnknown*) {
  if (!ppDS8) return E_POINTER;
  *ppDS8 = new DummyDirectSound8();
  return S_OK;
}

extern "C" int wyd_audio_resume() {
  return WydWebAudioResume();
}

extern "C" uint32_t wyd_audio_buffers_created() {
  return g_wydAudioBuffersCreated.load();
}

extern "C" uint32_t wyd_audio_uploads() {
  return g_wydAudioUploads.load();
}

extern "C" uint32_t wyd_audio_play_calls() {
  return g_wydAudioPlayCalls.load();
}

extern "C" uint32_t wyd_audio_stop_calls() {
  return g_wydAudioStopCalls.load();
}

extern "C" int wyd_audio_play_music_file(const char* path, int volume) {
  if (!path || !*path) return 0;
  g_wydMusicVolume = volume;
  ++g_wydMusicPlayCalls;
  const int started = WydWebMusicPlayPath(path, volume);
  TrackAssetFileOpen(path, started != 0);
  return started;
}

extern "C" int wyd_audio_stop_music() {
  ++g_wydMusicStopCalls;
  WydWebMusicStop();
  return 1;
}

extern "C" int wyd_audio_set_music_volume(int volume) {
  g_wydMusicVolume = volume;
  WydWebMusicSetVolume(volume);
  return 1;
}

extern "C" int wyd_audio_get_music_volume() {
  return g_wydMusicVolume.load();
}

extern "C" uint32_t wyd_audio_music_play_calls() {
  return g_wydMusicPlayCalls.load();
}

extern "C" uint32_t wyd_audio_music_stop_calls() {
  return g_wydMusicStopCalls.load();
}

extern "C" int wyd_audio_music_state() {
  return WydWebMusicState();
}

extern "C" int wyd_audio_context_state() {
  return WydWebAudioContextState();
}

extern "C" int wyd_audio_set_muted(int muted) {
  const int val = muted ? 1 : 0;
  g_wydAudioMuted.store(val);
  WydWebAudioSetMuted(val);
  return val;
}

extern "C" int wyd_audio_muted() {
  return g_wydAudioMuted.load();
}


}  // extern "C"
